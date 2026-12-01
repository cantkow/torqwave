#include "AdmComplianceTests.h"
#include "TestUtils.h"
#include "../Source/AdmBwf.h"
#include "../Source/AudioEdits.h"
#include "../Source/AudioEngine.h"
#include "../Source/AudioFileIO.h"
#include "../Source/Session.h"
#include "tq/AudioFormats.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

namespace
{
    using TestUtils::check;

    void writeLE16 (uint8_t* p, uint16_t v) noexcept
    {
        p[0] = (uint8_t) (v & 0xffu);
        p[1] = (uint8_t) ((v >> 8) & 0xffu);
    }

    void writeLE32 (uint8_t* p, uint32_t v) noexcept
    {
        p[0] = (uint8_t) (v & 0xffu);
        p[1] = (uint8_t) ((v >> 8) & 0xffu);
        p[2] = (uint8_t) ((v >> 16) & 0xffu);
        p[3] = (uint8_t) ((v >> 24) & 0xffu);
    }

    void writeLE64 (uint8_t* p, uint64_t v) noexcept
    {
        writeLE32 (p, (uint32_t) (v & 0xffffffffull));
        writeLE32 (p + 4, (uint32_t) ((v >> 32) & 0xffffffffull));
    }

    uint32_t readLE32 (const uint8_t* p) noexcept
    {
        return (uint32_t) p[0] | ((uint32_t) p[1] << 8) | ((uint32_t) p[2] << 16) | ((uint32_t) p[3] << 24);
    }

    uint64_t readLE64 (const uint8_t* p) noexcept
    {
        return (uint64_t) readLE32 (p) | ((uint64_t) readLE32 (p + 4) << 32);
    }

    std::vector<uint8_t> readAllBytes (const torq::File& f)
    {
        std::ifstream in (f.getFullPathName().toStdString(), std::ios::binary | std::ios::ate);
        if (! in) return {};
        const auto sz = (size_t) in.tellg();
        in.seekg (0);
        std::vector<uint8_t> out (sz);
        if (sz > 0)
            in.read (reinterpret_cast<char*> (out.data()), (std::streamsize) sz);
        return out;
    }

    void appendChunk (std::vector<uint8_t>& out, const char id[4], const void* body, size_t len)
    {
        out.insert (out.end(), id, id + 4);
        uint8_t sz[4];
        writeLE32 (sz, (uint32_t) len);
        out.insert (out.end(), sz, sz + 4);
        const auto* b = static_cast<const uint8_t*> (body);
        if (len > 0)
            out.insert (out.end(), b, b + len);
        if ((len & 1u) != 0)
            out.push_back (0);
    }

    // Build a minimal valid PCM RIFF/WAVE + axml + chna buffer for custom parser/validator tests
    std::vector<uint8_t> buildCustomAdmWav (const std::string& axml,
                                            int numChannels, int sampleRate, int bitsPerSample,
                                            int numFrames,
                                            const std::vector<AdmBwf::ChnaEntry>& chna,
                                            const std::vector<uint8_t>* extraChunkBody = nullptr,
                                            const char* extraChunkId = nullptr)
    {
        std::vector<uint8_t> out;
        out.insert (out.end(), { 'R', 'I', 'F', 'F', 0, 0, 0, 0, 'W', 'A', 'V', 'E' });

        uint8_t fmt[16] {};
        const uint16_t blockAlign = (uint16_t) (numChannels * ((bitsPerSample + 7) / 8));
        writeLE16 (fmt + 0, 1);
        writeLE16 (fmt + 2, (uint16_t) numChannels);
        writeLE32 (fmt + 4, (uint32_t) sampleRate);
        writeLE32 (fmt + 8, (uint32_t) sampleRate * blockAlign);
        writeLE16 (fmt + 12, blockAlign);
        writeLE16 (fmt + 14, (uint16_t) bitsPerSample);
        appendChunk (out, "fmt ", fmt, sizeof (fmt));

        std::vector<uint8_t> pcm ((size_t) numFrames * blockAlign, 0);
        appendChunk (out, "data", pcm.data(), pcm.size());

        appendChunk (out, "axml", axml.data(), axml.size());
        const auto chnaBuf = AdmBwf::serializeChna (numChannels, chna);
        appendChunk (out, "chna", chnaBuf.data(), chnaBuf.size());

        if (extraChunkBody != nullptr && extraChunkId != nullptr)
            appendChunk (out, extraChunkId, extraChunkBody->data(), extraChunkBody->size());

        writeLE32 (out.data() + 4, (uint32_t) (out.size() - 8));
        return out;
    }

    std::string extractAxmlFromBytes (const std::vector<uint8_t>& bytes)
    {
        if (bytes.size() < 12) return {};
        const bool is64 = std::memcmp (bytes.data(), "RF64", 4) == 0 || std::memcmp (bytes.data(), "BW64", 4) == 0;
        uint64_t ds64Data = 0;
        size_t pos = 12;
        while (pos + 8 <= bytes.size())
        {
            const char* id = reinterpret_cast<const char*> (bytes.data() + pos);
            const uint32_t sz32 = readLE32 (bytes.data() + pos + 4);
            pos += 8;
            uint64_t len = sz32;
            if (is64 && sz32 == 0xffffffffu && std::memcmp (id, "data", 4) == 0)
                len = ds64Data;
            if (len > bytes.size() - pos) len = bytes.size() - pos;
            if (std::memcmp (id, "ds64", 4) == 0 && len >= 28)
                ds64Data = readLE64 (bytes.data() + pos + 8);
            else if (std::memcmp (id, "axml", 4) == 0)
                return std::string (reinterpret_cast<const char*> (bytes.data() + pos), (size_t) len);
            const uint64_t adv = len + (len & 1ull);
            if (adv > bytes.size() - pos) break;
            pos += (size_t) adv;
        }
        return {};
    }

    torq::AudioBuffer<float> makeSine (int channels, int frames, double freq, double sr, float amp = 0.25f, double phase = 0.0)
    {
        torq::AudioBuffer<float> b (channels, frames);
        for (int i = 0; i < frames; ++i)
        {
            const float s = amp * (float) std::sin (2.0 * torq::MathConstants<double>::pi * freq * (double) i / sr + phase);
            for (int c = 0; c < channels; ++c)
                b.setSample (c, i, s);
        }
        return b;
    }
}

void runAdmComplianceTests (AudioEngine& engine)
{
    (void) engine;
    std::cout << "ADM / BW64 / Dolby Atmos v1.1 Compliance:" << std::endl;

    // 1. ADM-005: parseAdmTime fractional S-notation (long & short), standard, and plain decimal
    {
        const auto t1 = AdmBwf::parseAdmTime ("00:00:01.24000S48000");
        const auto t2 = AdmBwf::parseAdmTime ("72000S48000");
        const auto t3 = AdmBwf::parseAdmTime ("01:02:03.50000");
        const auto t4 = AdmBwf::parseAdmTime ("12.345");
        const auto t5 = AdmBwf::parseAdmTime ("00:00:00.005208");
        const auto bad1 = AdmBwf::parseAdmTime ("00:00:01.48000S48000"); // numer >= denom invalid in long form
        const auto bad2 = AdmBwf::parseAdmTime ("100S0");                // zero denom
        const auto bad3 = AdmBwf::parseAdmTime ("-1.0");                 // negative
        const auto bad4 = AdmBwf::parseAdmTime ("not_a_time");

        const bool ok = t1 && std::abs (*t1 - 1.5) < 1e-9
                     && t2 && std::abs (*t2 - 1.5) < 1e-9
                     && t3 && std::abs (*t3 - 3723.5) < 1e-9
                     && t4 && std::abs (*t4 - 12.345) < 1e-9
                     && t5 && std::abs (*t5 - 0.005208) < 1e-9
                     && ! bad1 && ! bad2 && ! bad3 && ! bad4;
        check (ok, "ADM-005: parseAdmTime handles long/short S-fractional, hh:mm:ss.zzzzz, plain decimal, and rejects malformed inputs");
    }

    // 2. DOLBY-001..018: Strict Dolby Atmos Profile v1.1 Export, Whitelist, Counters, RoomCentric Bed, Stereo Split, Negative Z
    {
        SessionState s = SessionState::newEmpty (48000.0);
        SessionEdits::setSpatial (s, true);

        auto& bed = s.addTrack();
        bed.name = "Bed Music";
        bed.spatialRole = SpatialRole::bed;
        SessionEdits::addClip (s, 0, {}, AudioEdits::fromBuffer (makeSine (2, 24000, 220.0, 48000.0, 0.05f)), 0);

        auto& monoObj = s.addTrack();
        monoObj.name = "Floor Orbit";
        monoObj.spatialRole = SpatialRole::object;
        monoObj.spatialObjectStereo = false;
        monoObj.surroundPan = { -0.5f, 0.5f, 0.0f, SurroundPan::lfeOff, -0.75f, 0.25f };
        SessionEdits::setEnvelope (s, monoObj.id, AutomationParameter::surroundX, { { { 0, -0.5f }, { 24000, 0.5f } } });
        SessionEdits::addClip (s, 1, {}, AudioEdits::fromBuffer (makeSine (1, 24000, 440.0, 48000.0, 0.05f)), 0);

        auto& stereoObj = s.addTrack();
        stereoObj.name = "Wide Synth With A Very Long Track Name That Must Be Cleanly Truncated Below Sixty Four Bytes";
        stereoObj.spatialRole = SpatialRole::object;
        stereoObj.spatialObjectStereo = true;
        stereoObj.surroundPan = { 0.0f, 0.25f, 0.7f, SurroundPan::lfeOff, 0.4f, 0.2f };
        SessionEdits::addClip (s, 2, {}, AudioEdits::fromBuffer (makeSine (2, 24000, 330.0, 48000.0, 0.04f)), 0);
        s.addMaster();

        const auto f1 = torq::File::getSpecialLocation (torq::File::tempDirectory).getNonexistentChildFile ("adm_dolby_a_", ".wav");
        const auto f2 = torq::File::getSpecialLocation (torq::File::tempDirectory).getNonexistentChildFile ("adm_dolby_b_", ".wav");

        AdmBwf::ExportOptions opts;
        opts.programmeName = "Dolby Compliance Master";
        opts.profile = AdmBwf::ExportProfile::dolbyAtmosV1_1;
        opts.targetSampleRate = 48000;
        opts.timeReferenceSamples = 172800000ull; // 01:00:00:00 at 48 kHz
        opts.originationDate = "2026-12-01";
        opts.originationTime = "12:00:00";

        const auto exp1 = AdmBwf::exportSession (s, { 0, 24000 }, f1, opts);
        const auto exp2 = AdmBwf::exportSession (s, { 0, 24000 }, f2, opts);
        const auto bytes1 = readAllBytes (f1);
        const auto bytes2 = readAllBytes (f2);
        const auto val = AdmBwf::validateFile (f1, AdmBwf::ValidationProfile::dolbyAtmosV1_1);
        const auto axml = extractAxmlFromBytes (bytes1);

        // Check deterministic byte identity (BASE-001)
        const bool deterministic = (bytes1 == bytes2 && ! bytes1.empty());

        // Check strict Dolby XML contents
        const bool bareAfe = axml.find ("<audioFormatExtended>\n") != std::string::npos
                          && axml.find ("version=\"ITU-R") == std::string::npos;
        const bool noForbidden = axml.find ("profileList") == std::string::npos
                              && axml.find ("loudnessMetadata") == std::string::npos
                              && axml.find ("audioObjectLabel") == std::string::npos
                              && axml.find ("interact=") == std::string::npos
                              && axml.find ("<frequency") == std::string::npos;
        const bool bedOk = axml.find ("AC_00011001") != std::string::npos
                        && axml.find ("AC_0001100a") != std::string::npos
                        && axml.find ("RoomCentricLeftTopSurround") != std::string::npos
                        && axml.find ("RoomCentricRightTopSurround") != std::string::npos
                        && axml.find ("TopMiddle") == std::string::npos
                        && axml.find ("<speakerLabel>RC_L</speakerLabel>") != std::string::npos
                        && axml.find ("<speakerLabel>RC_LFE</speakerLabel>") != std::string::npos
                        && axml.find ("<speakerLabel>RC_Rts</speakerLabel>") != std::string::npos
                        && axml.find ("<dialogue mixedContentKind=\"0\">2</dialogue>") != std::string::npos;
        const bool idsOk = axml.find ("audioObjectID=\"AO_1001\"") != std::string::npos
                        && axml.find ("audioObjectID=\"AO_1002\"") == std::string::npos
                        && axml.find ("audioObjectID=\"AO_100b\"") != std::string::npos
                        && axml.find ("audioObjectID=\"AO_100c\"") != std::string::npos
                        && axml.find ("audioObjectID=\"AO_100d\"") != std::string::npos
                        && axml.find ("AP_00031001") != std::string::npos
                        && axml.find ("AP_00031002") != std::string::npos
                        && axml.find ("AP_00031003") != std::string::npos;
        const bool jumpAndNegZ = axml.find ("interpolationLength=\"0.000000\">1</jumpPosition>") != std::string::npos
                              && axml.find ("interpolationLength=\"0.005208\">1</jumpPosition>") != std::string::npos
                              && axml.find ("<position coordinate=\"Z\">-0.7500</position>") != std::string::npos;

        // Check JUNK chunk <= 64 bytes at offset 12 (DOLBY-005)
        const bool junkOk = bytes1.size() >= 48
                         && std::memcmp (bytes1.data(), "RIFF", 4) == 0
                         && std::memcmp (bytes1.data() + 12, "JUNK", 4) == 0
                         && (readLE32 (bytes1.data() + 16) + 8u) <= 64u;

        // Check bext v2 loudness & timeReference round-trip
        const auto imp = AdmBwf::importFile (f1);
        const bool impOk = imp.error.isEmpty() && imp.metadata.timeReference == 172800000ull
                        && val.bextHasLoudness && val.container == "RIFF";

        f1.deleteFile();
        f2.deleteFile();

        check (exp1.error.isEmpty() && exp2.error.isEmpty() && deterministic && val.ok
               && bareAfe && noForbidden && bedOk && idsOk && jumpAndNegZ && junkOk && impOk,
               "DOLBY-001..018 / BASE-001: strict Dolby v1.1 export (bare AFE, custom RoomCentric bed, AO_100b start, split stereo objects, neg-Z, jumpPosition, <=64B JUNK, bext v2, deterministic)");
    }

    // 3. DOLBY-003 / DOLBY-015: Reject 0-element export, reject >118 objects, and AO_100b even without bed
    {
        SessionState emptySess = SessionState::newEmpty (48000.0);
        SessionEdits::setSpatial (emptySess, true);
        emptySess.addMaster();

        const auto fZero = torq::File::getSpecialLocation (torq::File::tempDirectory).getNonexistentChildFile ("adm_zero_", ".wav");
        AdmBwf::ExportOptions zeroOpts;
        zeroOpts.includeBed712 = false;
        const auto resZero = AdmBwf::exportSession (emptySess, { 0, 2400 }, fZero, zeroOpts);
        fZero.deleteFile();

        // 119 mono objects without bed -> exceeds 118 dynamic object cap (DOLBY-003)
        SessionState tooMany = SessionState::newEmpty (48000.0);
        SessionEdits::setSpatial (tooMany, true);
        auto tinyClip = AudioEdits::fromBuffer (makeSine (1, 1024, 440.0, 48000.0, 0.01f));
        for (int i = 0; i < 119; ++i)
        {
            auto& tr = tooMany.addTrack();
            tr.name = "O" + torq::String (i + 1);
            tr.spatialRole = SpatialRole::object;
            tr.spatialObjectStereo = false;
            SessionEdits::addClip (tooMany, i, {}, tinyClip, 0);
        }
        tooMany.addMaster();
        const auto f119 = torq::File::getSpecialLocation (torq::File::tempDirectory).getNonexistentChildFile ("adm_119_", ".wav");
        const auto res119 = AdmBwf::exportSession (tooMany, { 0, 1024 }, f119, zeroOpts);
        f119.deleteFile();

        // Single object without bed -> dynamic object STILL starts at AO_100b (DOLBY-015)
        SessionState oneObj = SessionState::newEmpty (48000.0);
        SessionEdits::setSpatial (oneObj, true);
        auto& o1 = oneObj.addTrack();
        o1.name = "Solo Object";
        o1.spatialRole = SpatialRole::object;
        SessionEdits::addClip (oneObj, 0, {}, tinyClip, 0);
        oneObj.addMaster();
        const auto fOne = torq::File::getSpecialLocation (torq::File::tempDirectory).getNonexistentChildFile ("adm_oneobj_", ".wav");
        const auto resOne = AdmBwf::exportSession (oneObj, { 0, 1024 }, fOne, zeroOpts);
        const auto valOne = AdmBwf::validateFile (fOne, AdmBwf::ValidationProfile::dolbyAtmosV1_1);
        const auto axmlOne = extractAxmlFromBytes (readAllBytes (fOne));
        fOne.deleteFile();

        check (resZero.error.isNotEmpty() && res119.error.isNotEmpty()
               && resOne.error.isEmpty() && valOne.ok
               && axmlOne.find ("audioObjectID=\"AO_100b\"") != std::string::npos
               && axmlOne.find ("audioObjectID=\"AO_1001\"") == std::string::npos,
               "DOLBY-003 / DOLBY-015: rejects 0-element and >118-object exports; bedless dynamic objects start at AO_100b");
    }

    // 4. ITU-R BS.2076-3 Export + BS.2094-2 Common Definitions + PCM Shortcut + BW64 ds64 dummyLow/High == 0
    {
        SessionState s = SessionState::newEmpty (48000.0);
        SessionEdits::setSpatial (s, true);
        auto& bed = s.addTrack();
        bed.spatialRole = SpatialRole::bed;
        SessionEdits::addClip (s, 0, {}, AudioEdits::fromBuffer (makeSine (2, 24000, 220.0, 48000.0, 0.05f)), 0);
        auto& obj = s.addTrack();
        obj.name = "ITU Bell";
        obj.spatialRole = SpatialRole::object;
        SessionEdits::addClip (s, 1, {}, AudioEdits::fromBuffer (makeSine (1, 24000, 880.0, 48000.0, 0.05f)), 0);
        s.addMaster();

        // First: < 4 GiB with useBw64Header=true and forceRf64=false MUST emit RIFF (BW64-001)
        const auto fRiff = torq::File::getSpecialLocation (torq::File::tempDirectory).getNonexistentChildFile ("adm_itu_riff_", ".wav");
        AdmBwf::ExportOptions ituOpts;
        ituOpts.profile = AdmBwf::ExportProfile::ituBs2076_3;
        ituOpts.useBw64Header = true;
        ituOpts.forceRf64 = false;
        const auto expRiff = AdmBwf::exportSession (s, { 0, 24000 }, fRiff, ituOpts);
        const auto valRiff = AdmBwf::validateFile (fRiff, AdmBwf::ValidationProfile::ituBs2076_3);
        const auto bytesRiff = readAllBytes (fRiff);
        const auto axmlItu = extractAxmlFromBytes (bytesRiff);
        fRiff.deleteFile();

        // Second: forceRf64=true in ITU mode emits BW64 with zeroed ds64 dummyLow/High & tableLength=0 (BW64-015)
        const auto fBw = torq::File::getSpecialLocation (torq::File::tempDirectory).getNonexistentChildFile ("adm_itu_bw64_", ".wav");
        ituOpts.forceRf64 = true;
        const auto expBw = AdmBwf::exportSession (s, { 0, 24000 }, fBw, ituOpts);
        const auto valBw = AdmBwf::validateFile (fBw, AdmBwf::ValidationProfile::ituBs2076_3);
        const auto valBwAsDolby = AdmBwf::validateFile (fBw, AdmBwf::ValidationProfile::dolbyAtmosV1_1);
        const auto bytesBw = readAllBytes (fBw);
        const bool ds64Clean = bytesBw.size() >= 48
                            && std::memcmp (bytesBw.data(), "BW64", 4) == 0
                            && std::memcmp (bytesBw.data() + 12, "ds64", 4) == 0
                            && readLE32 (bytesBw.data() + 16) == 28u
                            && readLE64 (bytesBw.data() + 36) == 0ull   // dummyLow/High == 0 (BW64-015)
                            && readLE32 (bytesBw.data() + 44) == 0u;    // tableLength == 0
        fBw.deleteFile();

        const bool ituXmlOk = axmlItu.find ("version=\"ITU-R_BS.2076-3\"") != std::string::npos
                           && axmlItu.find ("AP_00010816") != std::string::npos
                           && axmlItu.find ("AC_00010801") != std::string::npos
                           && axmlItu.find ("AC_00010813") != std::string::npos
                           && axmlItu.find ("AC_00010814") != std::string::npos
                           && axmlItu.find ("<loudnessMetadata>") != std::string::npos
                           && axmlItu.find ("<renderer>") != std::string::npos
                           && axmlItu.find ("audioTrackFormat") == std::string::npos
                           && axmlItu.find ("audioObjectLabel") == std::string::npos;

        check (expRiff.error.isEmpty() && valRiff.ok && valRiff.container == "RIFF" && valRiff.bedChannels == 10
               && expBw.error.isEmpty() && valBw.ok && valBw.container == "BW64" && ! valBwAsDolby.ok
               && ds64Clean && ituXmlOk,
               "ADM-001/007/015 / CD-001..006 / BW64-001/015: ITU BS.2076-3 uses RIFF <4GiB, BW64 >=4GiB with zero ds64 dummy, BS.2094-2 AP_00010816 bed, PCM shortcut, and loudnessMetadata/renderer");
    }

    // 5. CD-001..007 / ADM-004 / ADM-007 / ADM-008 / ADM-009 / ADM-012 / ADM-016 / DOLBY-017:
    //    External BS.2094-2 common-definition-only import + case-insensitive hex IDs + dB gain + polar degrees + lowest programme + ebuCore_2014 startTime
    {
        const std::string extAxml =
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
            "<ebuCoreMain xmlns=\"urn:ebu:metadata-schema:ebuCore_2014\">\n"
            "  <coreMetadata><format><audioFormatExtended>\n"
            "    <audioProgramme audioProgrammeID=\"APR_1002\" audioProgrammeName=\"Secondary\"/>\n"
            "    <audioProgramme audioProgrammeID=\"APR_1001\" audioProgrammeName=\"Primary\">\n"
            "      <audioContentIDRef>ACO_1001</audioContentIDRef>\n"
            "      <audioContentIDRef>ACO_1002</audioContentIDRef>\n"
            "    </audioProgramme>\n"
            "    <audioContent audioContentID=\"ACO_1001\" audioContentName=\"Bed51\">\n"
            "      <audioObjectIDRef>AO_1001</audioObjectIDRef>\n"
            "    </audioContent>\n"
            "    <audioContent audioContentID=\"ACO_1002\" audioContentName=\"PolarObj\">\n"
            "      <audioObjectIDRef>AO_100b</audioObjectIDRef>\n"
            "    </audioContent>\n"
            "    <audioObject audioObjectID=\"AO_1001\" audioObjectName=\"Common 5.1 Bed\" startTime=\"00:00:00.00000\" duration=\"00:00:00.10000\">\n"
            "      <audioPackFormatIDRef>AP_00010003</audioPackFormatIDRef>\n"
            "      <audioTrackUIDRef>ATU_00000001</audioTrackUIDRef>\n"
            "      <audioTrackUIDRef>ATU_00000002</audioTrackUIDRef>\n"
            "      <audioTrackUIDRef>ATU_00000003</audioTrackUIDRef>\n"
            "      <audioTrackUIDRef>ATU_00000004</audioTrackUIDRef>\n"
            "      <audioTrackUIDRef>ATU_00000005</audioTrackUIDRef>\n"
            "      <audioTrackUIDRef>ATU_00000006</audioTrackUIDRef>\n"
            "    </audioObject>\n"
            "    <audioObject audioObjectID=\"AO_100b\" audioObjectName=\"Polar Source\" startTime=\"00:00:00.00000\" duration=\"00:00:00.10000\">\n"
            "      <gain gainUnit=\"dB\">-6.0206</gain>\n"
            "      <audioPackFormatIDRef>AP_00031001</audioPackFormatIDRef>\n"
            "      <audioTrackUIDRef>ATU_0000000a</audioTrackUIDRef>\n"
            "    </audioObject>\n"
            "    <audioPackFormat audioPackFormatID=\"AP_00031001\" audioPackFormatName=\"Polar Source\" typeLabel=\"0003\" typeDefinition=\"Objects\">\n"
            "      <audioChannelFormatIDRef>AC_00031001</audioChannelFormatIDRef>\n"
            "    </audioPackFormat>\n"
            "    <audioChannelFormat audioChannelFormatID=\"AC_00031001\" audioChannelFormatName=\"Polar Source\" typeLabel=\"0003\" typeDefinition=\"Objects\">\n"
            "      <audioBlockFormat audioBlockFormatID=\"AB_00031001_00000001\" rtime=\"00:00:00.00000\" duration=\"00:00:00.10000\">\n"
            "        <cartesian>0</cartesian>\n"
            "        <position coordinate=\"azimuth\">90.0</position>\n"
            "        <position coordinate=\"azimuth\" bound=\"min\">80.0</position>\n"
            "        <position coordinate=\"azimuth\" bound=\"max\">100.0</position>\n"
            "        <position coordinate=\"elevation\">0.0</position>\n"
            "        <position coordinate=\"distance\">1.0</position>\n"
            "        <width>90.0</width>\n"
            "        <height>36.0</height>\n"
            "        <gain gainUnit=\"dB\">0.0</gain>\n"
            "      </audioBlockFormat>\n"
            "    </audioChannelFormat>\n"
            "    <audioTrackUID UID=\"ATU_00000001\" sampleRate=\"48000\" bitDepth=\"24\"><audioChannelFormatIDRef>AC_00010001</audioChannelFormatIDRef><audioPackFormatIDRef>AP_00010003</audioPackFormatIDRef></audioTrackUID>\n"
            "    <audioTrackUID UID=\"ATU_00000002\" sampleRate=\"48000\" bitDepth=\"24\"><audioChannelFormatIDRef>AC_00010002</audioChannelFormatIDRef><audioPackFormatIDRef>AP_00010003</audioPackFormatIDRef></audioTrackUID>\n"
            "    <audioTrackUID UID=\"ATU_00000003\" sampleRate=\"48000\" bitDepth=\"24\"><audioChannelFormatIDRef>AC_00010003</audioChannelFormatIDRef><audioPackFormatIDRef>AP_00010003</audioPackFormatIDRef></audioTrackUID>\n"
            "    <audioTrackUID UID=\"ATU_00000004\" sampleRate=\"48000\" bitDepth=\"24\"><audioChannelFormatIDRef>AC_00010004</audioChannelFormatIDRef><audioPackFormatIDRef>AP_00010003</audioPackFormatIDRef></audioTrackUID>\n"
            "    <audioTrackUID UID=\"ATU_00000005\" sampleRate=\"48000\" bitDepth=\"24\"><audioChannelFormatIDRef>AC_00010005</audioChannelFormatIDRef><audioPackFormatIDRef>AP_00010003</audioPackFormatIDRef></audioTrackUID>\n"
            "    <audioTrackUID UID=\"ATU_00000006\" sampleRate=\"48000\" bitDepth=\"24\"><audioChannelFormatIDRef>AC_00010006</audioChannelFormatIDRef><audioPackFormatIDRef>AP_00010003</audioPackFormatIDRef></audioTrackUID>\n"
            "    <audioTrackUID UID=\"ATU_0000000a\" sampleRate=\"48000\" bitDepth=\"24\"><audioChannelFormatIDRef>AC_00031001</audioChannelFormatIDRef><audioPackFormatIDRef>AP_00031001</audioPackFormatIDRef></audioTrackUID>\n"
            "  </audioFormatExtended></format></coreMetadata>\n"
            "</ebuCoreMain>\n";

        // Mix uppercase hex in chna ("ATU_0000000A") vs lowercase in axml ("ATU_0000000a") per ADM-004!
        std::vector<AdmBwf::ChnaEntry> chna = {
            { 1, "ATU_00000001", "AC_00010001_00", "AP_00010003" },
            { 2, "ATU_00000002", "AC_00010002_00", "AP_00010003" },
            { 3, "ATU_00000003", "AC_00010003_00", "AP_00010003" },
            { 4, "ATU_00000004", "AC_00010004_00", "AP_00010003" },
            { 5, "ATU_00000005", "AC_00010005_00", "AP_00010003" },
            { 6, "ATU_00000006", "AC_00010006_00", "AP_00010003" },
            { 7, "ATU_0000000A", "AC_00031001_00", "AP_00031001" }
        };

        const auto wavBytes = buildCustomAdmWav (extAxml, 7, 48000, 24, 4800, chna);
        const auto fExt = torq::File::getSpecialLocation (torq::File::tempDirectory).getNonexistentChildFile ("adm_commondef_", ".wav");
        {
            std::ofstream out (fExt.getFullPathName().toStdString(), std::ios::binary);
            out.write (reinterpret_cast<const char*> (wavBytes.data()), (std::streamsize) wavBytes.size());
        }

        const auto val = AdmBwf::validateFile (fExt, AdmBwf::ValidationProfile::permissive);
        const auto imp = AdmBwf::importFile (fExt);
        fExt.deleteFile();

        const SessionTrack* polarTr = nullptr;
        for (const auto& tr : imp.state.tracks)
            if (tr.name == "Polar Source")
                polarTr = &tr;

        // Polar azimuth +90 deg -> Cartesian (-1, 0, 0); polar width 90 deg -> 90/360 = 0.25 (NOT clamped to 1.0!); gain -6.02 dB
        const bool ok = val.ok && val.bedChannels == 6 && val.numObjectChannels == 1
                     && imp.error.isEmpty() && imp.metadata.programmeName == "Primary"
                     && polarTr != nullptr
                     && std::abs (polarTr->surroundPan.x - (-1.0f)) < 0.02f
                     && std::abs (polarTr->surroundPan.size - 0.25f) < 0.02f
                     && std::abs (polarTr->gainDb - (-6.0206f)) < 0.1f;

        check (ok, "CD-001..007 / ADM-004/007/008/009/012/016 / DOLBY-017: common-def 5.1 import, AC_..._00 shortcut, case-insensitive hex IDs, bound ignore, dB gain, polar width deg/360, lowest programme, startTime");
    }

    // 6. BW64-001..003 / BW64-006..010 / BW64-012 / BW64-013 / DOLBY-018:
    //    Container validation edge cases, dbmd framing/checksum, WavCodec BW64 & .bw64 & >= 4 GiB sparse file
    {
        // dbmd valid & invalid checks (DOLBY-018)
        std::vector<uint8_t> goodDbmd = { 0x06, 0x00, 0x00, 0x01 }; // version 1.0.0.6
        goodDbmd.push_back (8); // Audio Info segment
        goodDbmd.push_back (3); goodDbmd.push_back (0); // size = 3
        goodDbmd.push_back (0x10); goodDbmd.push_back (0x20); goodDbmd.push_back (0x30);
        const uint8_t csum = (uint8_t) (((~((3u + 0x10u + 0x20u + 0x30u) & 0xffu)) + 1u) & 0xffu);
        goodDbmd.push_back (csum);
        goodDbmd.push_back (0); // terminator

        auto badDbmd = goodDbmd;
        badDbmd[goodDbmd.size() - 2] ^= 0xffu; // corrupt checksum

        const bool dbmdOk = AdmBwf::validateDbmdChunk (goodDbmd.data(), goodDbmd.size())
                         && ! AdmBwf::validateDbmdChunk (badDbmd.data(), badDbmd.size());

        // Duplicate axml & axml+bxml conflict & short bext (<602) & bad blockAlign & uint64 overflow guard
        const std::string minAxml =
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?><ebuCoreMain><coreMetadata><format><audioFormatExtended>"
            "<audioProgramme audioProgrammeID=\"APR_1001\" audioProgrammeName=\"T\"><audioContentIDRef>ACO_1001</audioContentIDRef></audioProgramme>"
            "<audioContent audioContentID=\"ACO_1001\" audioContentName=\"C\"><audioObjectIDRef>AO_100b</audioObjectIDRef></audioContent>"
            "<audioObject audioObjectID=\"AO_100b\" audioObjectName=\"O\" start=\"00:00:00.00000\" duration=\"00:00:00.10000\">"
            "<audioPackFormatIDRef>AP_00031001</audioPackFormatIDRef><audioTrackUIDRef>ATU_00000001</audioTrackUIDRef></audioObject>"
            "<audioPackFormat audioPackFormatID=\"AP_00031001\" audioPackFormatName=\"O\" typeLabel=\"0003\" typeDefinition=\"Objects\">"
            "<audioChannelFormatIDRef>AC_00031001</audioChannelFormatIDRef></audioPackFormat>"
            "<audioChannelFormat audioChannelFormatID=\"AC_00031001\" audioChannelFormatName=\"O\" typeLabel=\"0003\" typeDefinition=\"Objects\">"
            "<audioBlockFormat audioBlockFormatID=\"AB_00031001_00000001\" rtime=\"00:00:00.00000\" duration=\"00:00:00.10000\">"
            "<cartesian>1</cartesian><position coordinate=\"X\">0</position><position coordinate=\"Y\">1</position><position coordinate=\"Z\">0</position></audioBlockFormat></audioChannelFormat>"
            "<audioTrackUID UID=\"ATU_00000001\" sampleRate=\"48000\" bitDepth=\"24\"><audioChannelFormatIDRef>AC_00031001</audioChannelFormatIDRef><audioPackFormatIDRef>AP_00031001</audioPackFormatIDRef></audioTrackUID>"
            "</audioFormatExtended></format></coreMetadata></ebuCoreMain>";
        std::vector<AdmBwf::ChnaEntry> oneChna = { { 1, "ATU_00000001", "AC_00031001_00", "AP_00031001" } };

        std::vector<uint8_t> shortBext (348, 0);
        const auto badBextWav = buildCustomAdmWav (minAxml, 1, 48000, 24, 64, oneChna, &shortBext, "bext");
        const auto dupAxmlWav = buildCustomAdmWav (minAxml, 1, 48000, 24, 64, oneChna,
                                                   reinterpret_cast<const std::vector<uint8_t>*> (&shortBext), "bxml");
        const auto withDbmdWav = buildCustomAdmWav (minAxml, 1, 48000, 24, 64, oneChna, &goodDbmd, "dbmd");

        const auto rShortBext = AdmBwf::validateBytes (badBextWav.data(), badBextWav.size());
        const auto rAxmlBxml  = AdmBwf::validateBytes (dupAxmlWav.data(), dupAxmlWav.size());
        const auto rWithDbmd  = AdmBwf::validateBytes (withDbmdWav.data(), withDbmdWav.size());

        // Crafted RF64 with UINT64_MAX - 8 dataSize must not overflow (BW64-003)
        std::vector<uint8_t> overflowRf64 = { 'R', 'F', '6', '4', 0xff, 0xff, 0xff, 0xff, 'W', 'A', 'V', 'E' };
        uint8_t ds64Overflow[28] {};
        writeLE64 (ds64Overflow + 0, 0xfffffffffffffff0ull);
        writeLE64 (ds64Overflow + 8, 0xfffffffffffffff0ull);
        appendChunk (overflowRf64, "ds64", ds64Overflow, 28);
        uint8_t hugeDataHdr[8] = { 'd', 'a', 't', 'a', 0xff, 0xff, 0xff, 0xff };
        overflowRf64.insert (overflowRf64.end(), hugeDataHdr, hugeDataHdr + 8);
        const auto rOverflow = AdmBwf::validateBytes (overflowRf64.data(), overflowRf64.size());

        // WavCodec extensions & AudioFileIO .bw64 recognition (BW64-013)
        auto wavCodec = tq::createWavCodec();
        const auto exts = wavCodec->getFileExtensions();
        const bool hasBw64Ext = std::find (exts.begin(), exts.end(), ".bw64") != exts.end();
        const torq::File dummyBw64 ("/tmp/test_file.bw64");
        const bool ioBw64 = AudioFileIO::canStoreInfo (dummyBw64)
                         && AudioFileIO::canStoreBroadcast (dummyBw64)
                         && AudioFileIO::canStoreMarkers (dummyBw64);

        // WavCodec openMemory accepts BW64 container (BW64-001, BW64-002)
        std::vector<uint8_t> bw64Mem = { 'B', 'W', '6', '4', 0xff, 0xff, 0xff, 0xff, 'W', 'A', 'V', 'E' };
        uint8_t ds64Body[28] {};
        writeLE64 (ds64Body + 0, 128);
        writeLE64 (ds64Body + 8, 24); // 4 stereo 24-bit frames = 24 bytes
        appendChunk (bw64Mem, "ds64", ds64Body, 28);
        uint8_t fmt2[16] {};
        writeLE16 (fmt2 + 0, 1); writeLE16 (fmt2 + 2, 2); writeLE32 (fmt2 + 4, 48000);
        writeLE32 (fmt2 + 8, 48000 * 6); writeLE16 (fmt2 + 12, 6); writeLE16 (fmt2 + 14, 24);
        appendChunk (bw64Mem, "fmt ", fmt2, 16);
        std::vector<uint8_t> pcm24 (24, 0);
        uint8_t dHdr[8] = { 'd', 'a', 't', 'a', 0xff, 0xff, 0xff, 0xff };
        bw64Mem.insert (bw64Mem.end(), dHdr, dHdr + 8);
        bw64Mem.insert (bw64Mem.end(), pcm24.begin(), pcm24.end());
        auto bwReader = wavCodec->openMemory (bw64Mem);
        const bool wavReadsBw64 = (bwReader != nullptr && bwReader->numChannels == 2 && bwReader->lengthInSamples == 4);

        // Sparse >= 4 GiB BW64 file test: proves AdmBwf::validateFile & WavCodec::openFile handle > 4 GiB data chunks!
        bool sparse4GbOk = false;
        {
            const auto bigFile = torq::File::getSpecialLocation (torq::File::tempDirectory).getNonexistentChildFile ("adm_sparse_4gb_", ".bw64");
            const uint64_t bigDataBytes = 4294967298ull; // > 4 GiB (even, divisible by 2*3=6? Wait: 4294967298 % 6 == 0!)
            const auto chnaBuf = AdmBwf::serializeChna (1, oneChna);
            // Make divisible by 3 (1 channel 24-bit) and even: 4294967298 % 6 == 0!
            {
                std::ofstream out (bigFile.getFullPathName().toStdString(), std::ios::binary | std::ios::trunc);
                uint8_t top[12] = { 'B', 'W', '6', '4', 0xff, 0xff, 0xff, 0xff, 'W', 'A', 'V', 'E' };
                out.write (reinterpret_cast<const char*> (top), 12);

                uint8_t ds[36] {};
                std::memcpy (ds, "ds64", 4);
                writeLE32 (ds + 4, 28);
                writeLE64 (ds + 16, bigDataBytes);
                out.write (reinterpret_cast<const char*> (ds), 36);

                uint8_t fmt1[24] {};
                std::memcpy (fmt1, "fmt ", 4);
                writeLE32 (fmt1 + 4, 16);
                writeLE16 (fmt1 + 8, 1);
                writeLE16 (fmt1 + 10, 1);
                writeLE32 (fmt1 + 12, 48000);
                writeLE32 (fmt1 + 16, 48000 * 3);
                writeLE16 (fmt1 + 20, 3);
                writeLE16 (fmt1 + 22, 24);
                out.write (reinterpret_cast<const char*> (fmt1), 24);

                uint8_t dataH[8] = { 'd', 'a', 't', 'a', 0xff, 0xff, 0xff, 0xff };
                out.write (reinterpret_cast<const char*> (dataH), 8);

                // Seek past 4 GiB sparse hole and write trailing axml + chna
                const uint64_t afterData = (uint64_t) out.tellp() + bigDataBytes;
                out.seekp ((std::streamoff) afterData, std::ios::beg);
                uint8_t axH[8] = { 'a', 'x', 'm', 'l', 0, 0, 0, 0 };
                writeLE32 (axH + 4, (uint32_t) minAxml.size());
                out.write (reinterpret_cast<const char*> (axH), 8);
                out.write (minAxml.data(), (std::streamsize) minAxml.size());
                if ((minAxml.size() & 1u) != 0) out.put ('\0');

                uint8_t chH[8] = { 'c', 'h', 'n', 'a', 0, 0, 0, 0 };
                writeLE32 (chH + 4, (uint32_t) chnaBuf.size());
                out.write (reinterpret_cast<const char*> (chH), 8);
                out.write (reinterpret_cast<const char*> (chnaBuf.data()), (std::streamsize) chnaBuf.size());

                const uint64_t endP = (uint64_t) out.tellp();
                out.seekp (20, std::ios::beg); // ds64 riffSize64 at offset 12 + 8
                uint8_t r64[8];
                writeLE64 (r64, endP - 8ull);
                out.write (reinterpret_cast<const char*> (r64), 8);
                out.flush();
            }

            const auto bigVal = AdmBwf::validateFile (bigFile, AdmBwf::ValidationProfile::permissive);
            auto bigWavReader = wavCodec->openFile (bigFile.getFullPathName().toStdString());
            float sampleOut[4] {};
            float* ptrs[1] = { sampleOut };
            const bool readOk = bigWavReader != nullptr
                             && bigWavReader->lengthInSamples == (int64_t) (bigDataBytes / 3ull)
                             && bigWavReader->readSamples (ptrs, 1, 0, (int64_t) (bigDataBytes / 3ull) - 4, 4);

            sparse4GbOk = bigVal.ok && bigVal.container == "BW64"
                       && bigVal.numFrames == (bigDataBytes / 3ull)
                       && bigVal.hasAxml && bigVal.hasChna && readOk;
            bigFile.deleteFile();
        }

        check (dbmdOk && ! rShortBext.ok && ! rAxmlBxml.ok && rWithDbmd.ok && rWithDbmd.hasDbmd && rWithDbmd.dbmdValid
               && ! rOverflow.ok && hasBw64Ext && ioBw64 && wavReadsBw64 && sparse4GbOk,
               "BW64-001..013 / DOLBY-018: dbmd checksums, <602B bext & axml+bxml rejection, uint64 overflow guard, .bw64 codec, and sparse >4GiB BW64 streaming validation & read");
    }

    // 7a. LOUD-001/002/005/006: 5.1 BS.1770-5 calibration (-3.01 LKFS for 0 dBFS 997 Hz Center tone)
    {
        SessionState calSess = SessionState::newEmpty (48000.0);
        SessionEdits::setSpatial (calSess, true);
        auto& toneTr = calSess.addTrack();
        toneTr.name = "997Hz Cal";
        toneTr.spatialRole = SpatialRole::object;
        toneTr.spatialObjectStereo = false;
        toneTr.surroundPan = { 0.0f, 1.0f, 0.0f, SurroundPan::lfeOff, 0.0f, 0.0f }; // exact front Center (M+000)
        // 2-channel identical clip gives unity gain (0 dBFS) through stereo pan law into mono object sum 0.5*(L+R)
        SessionEdits::addClip (calSess, 0, {}, AudioEdits::fromBuffer (makeSine (2, 48000, 997.0, 48000.0, 1.0f)), 0);
        calSess.addMaster();

        const auto fCal = torq::File::getSpecialLocation (torq::File::tempDirectory).getNonexistentChildFile ("adm_cal_997_", ".wav");
        AdmBwf::ExportOptions calOpts;
        calOpts.includeBed712 = false;
        const auto calRes = AdmBwf::exportSession (calSess, { 0, 48000 }, fCal, calOpts);
        fCal.deleteFile();
        const bool calOk = calRes.error.isEmpty()
                        && std::abs (calRes.integratedLoudness - (-3.01)) < 0.15
                        && calRes.loudnessLayout.contains ("5.1")
                        && ! calRes.meetsAtmosLoudnessSpec;
        check (calOk, "LOUD-001/002/005/006: 5.1 BS.1770-5 997 Hz 0 dBFS calibration = "
                      + torq::String (calRes.integratedLoudness, 2) + " LKFS (expected -3.01)");
    }

    // 7b. LOUD-004/006: 4x oversampled inter-sample True Peak (12 kHz +45 deg sine: -3.1 dBFS sample peak vs ~0.0 dBTP)
    {
        SessionState tpSess = SessionState::newEmpty (48000.0);
        SessionEdits::setSpatial (tpSess, true);
        auto& tpTr = tpSess.addTrack();
        tpTr.name = "ISP 12k";
        tpTr.spatialRole = SpatialRole::object;
        tpTr.spatialObjectStereo = false;
        tpTr.surroundPan = { 0.0f, 1.0f, 0.0f, SurroundPan::lfeOff, 0.0f, 0.0f };
        SessionEdits::addClip (tpSess, 0, {},
            AudioEdits::fromBuffer (makeSine (2, 24000, 12000.0, 48000.0, 0.99f, torq::MathConstants<double>::pi * 0.25)), 0);
        tpSess.addMaster();

        const auto fTp = torq::File::getSpecialLocation (torq::File::tempDirectory).getNonexistentChildFile ("adm_tp_12k_", ".wav");
        AdmBwf::ExportOptions tpOpts;
        tpOpts.includeBed712 = false;
        const auto tpRes = AdmBwf::exportSession (tpSess, { 0, 24000 }, fTp, tpOpts);
        fTp.deleteFile();
        const bool tpOk = tpRes.error.isEmpty() && tpRes.maxTruePeak > -0.6 && tpRes.maxTruePeak < 0.3;
        check (tpOk, "LOUD-004/006: 4x oversampled True Peak detects inter-sample peak = "
                     + torq::String (tpRes.maxTruePeak, 2) + " dBTP (sample peak is -3.10 dBFS)");
    }

    // 7c. DOLBY-019: Stateful 44.1 -> 48 kHz streaming resample continuity across 10+ chunk boundaries
    {
        SessionState s44 = SessionState::newEmpty (44100.0);
        SessionEdits::setSpatial (s44, true);
        auto& tr44 = s44.addTrack();
        tr44.name = "Sine44";
        tr44.spatialRole = SpatialRole::object;
        tr44.spatialObjectStereo = false;
        constexpr int kInFrames44 = 22050; // 0.5 s = 10+ chunk boundaries of 2048 frames -> exactly 24000 frames @ 48 kHz!
        SessionEdits::addClip (s44, 0, {}, AudioEdits::fromBuffer (makeSine (2, kInFrames44, 440.0, 44100.0, 0.5f)), 0);
        s44.addMaster();

        const auto fRes = torq::File::getSpecialLocation (torq::File::tempDirectory).getNonexistentChildFile ("adm_res44_", ".wav");
        AdmBwf::ExportOptions resOpts;
        resOpts.includeBed712 = false;
        const auto expRes = AdmBwf::exportSession (s44, { 0, kInFrames44 }, fRes, resOpts);
        const auto impRes = AdmBwf::importFile (fRes);
        fRes.deleteFile();

        float maxD2 = 999.0f;
        bool smoothOk = false;
        if (expRes.error.isEmpty() && expRes.numFrames == 24000 && impRes.error.isEmpty() && ! impRes.state.tracks.empty())
        {
            const auto& clip = impRes.state.tracks[0].clips[0];
            torq::AudioBuffer<float> decoded (1, (int) clip.audio->getNumFrames());
            clip.audio->read (decoded, 0, 0, decoded.getNumSamples());
            maxD2 = 0.0f;
            const float* p = decoded.getReadPointer (0);
            for (int i = 256; i < decoded.getNumSamples() - 256; ++i)
                maxD2 = torq::jmax (maxD2, std::abs (p[i + 1] - 2.0f * p[i] + p[i - 1]));
            smoothOk = (maxD2 < 0.005f);
        }

        check (smoothOk, "DOLBY-019: stateful 44.1->48 kHz resampling produces exact 24000 frames with zero chunk-boundary clicks (maxD2="
                         + torq::String (maxD2, 5) + ")");
    }

    // 8. ADM-011 / DOLBY-013: < 30 ms linear vs >= 30 ms hold-and-step automation reconstruction on import
    {
        const std::string stepAxml =
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
            "<ebuCoreMain xmlns=\"urn:ebu:metadata-schema:ebuCore_2016\">\n"
            "  <coreMetadata><format><audioFormatExtended>\n"
            "    <audioProgramme audioProgrammeID=\"APR_1001\" audioProgrammeName=\"StepTest\" start=\"00:00:00.00000\" end=\"00:00:01.00000\">\n"
            "      <audioContentIDRef>ACO_1001</audioContentIDRef>\n"
            "    </audioProgramme>\n"
            "    <audioContent audioContentID=\"ACO_1001\" audioContentName=\"C\">\n"
            "      <audioObjectIDRef>AO_100b</audioObjectIDRef>\n"
            "      <dialogue mixedContentKind=\"0\">2</dialogue>\n"
            "    </audioContent>\n"
            "    <audioObject audioObjectID=\"AO_100b\" audioObjectName=\"StepObj\" start=\"00:00:00.00000\" duration=\"00:00:01.00000\">\n"
            "      <audioPackFormatIDRef>AP_00031001</audioPackFormatIDRef>\n"
            "      <audioTrackUIDRef>ATU_00000001</audioTrackUIDRef>\n"
            "    </audioObject>\n"
            "    <audioPackFormat audioPackFormatID=\"AP_00031001\" audioPackFormatName=\"StepObj\" typeLabel=\"0003\" typeDefinition=\"Objects\">\n"
            "      <audioChannelFormatIDRef>AC_00031001</audioChannelFormatIDRef>\n"
            "    </audioPackFormat>\n"
            "    <audioChannelFormat audioChannelFormatID=\"AC_00031001\" audioChannelFormatName=\"StepObj\" typeLabel=\"0003\" typeDefinition=\"Objects\">\n"
            "      <audioBlockFormat audioBlockFormatID=\"AB_00031001_00000001\" rtime=\"00:00:00.00000\" duration=\"00:00:00.50000\">\n"
            "        <cartesian>1</cartesian><position coordinate=\"X\">-1.0</position><position coordinate=\"Y\">1.0</position><position coordinate=\"Z\">0.0</position>\n"
            "        <jumpPosition interpolationLength=\"0.000000\">1</jumpPosition>\n"
            "      </audioBlockFormat>\n"
            "      <audioBlockFormat audioBlockFormatID=\"AB_00031001_00000002\" rtime=\"00:00:00.50000\" duration=\"00:00:00.50000\">\n"
            "        <cartesian>1</cartesian><position coordinate=\"X\">1.0</position><position coordinate=\"Y\">1.0</position><position coordinate=\"Z\">0.0</position>\n"
            "        <jumpPosition interpolationLength=\"0.005208\">1</jumpPosition>\n"
            "      </audioBlockFormat>\n"
            "    </audioChannelFormat>\n"
            "    <audioStreamFormat audioStreamFormatID=\"AS_00031001\" audioStreamFormatName=\"PCM_StepObj\" formatLabel=\"0001\" formatDefinition=\"PCM\">\n"
            "      <audioChannelFormatIDRef>AC_00031001</audioChannelFormatIDRef><audioPackFormatIDRef>AP_00031001</audioPackFormatIDRef><audioTrackFormatIDRef>AT_00031001_01</audioTrackFormatIDRef>\n"
            "    </audioStreamFormat>\n"
            "    <audioTrackFormat audioTrackFormatID=\"AT_00031001_01\" audioTrackFormatName=\"PCM_StepObj\" formatLabel=\"0001\" formatDefinition=\"PCM\">\n"
            "      <audioStreamFormatIDRef>AS_00031001</audioStreamFormatIDRef>\n"
            "    </audioTrackFormat>\n"
            "    <audioTrackUID UID=\"ATU_00000001\" sampleRate=\"48000\" bitDepth=\"24\">\n"
            "      <audioTrackFormatIDRef>AT_00031001_01</audioTrackFormatIDRef><audioPackFormatIDRef>AP_00031001</audioPackFormatIDRef>\n"
            "    </audioTrackUID>\n"
            "  </audioFormatExtended></format></coreMetadata>\n"
            "</ebuCoreMain>\n";

        std::vector<AdmBwf::ChnaEntry> chna = { { 1, "ATU_00000001", "AT_00031001_01", "AP_00031001" } };
        const auto bytes = buildCustomAdmWav (stepAxml, 1, 48000, 24, 48000, chna);
        const auto fStep = torq::File::getSpecialLocation (torq::File::tempDirectory).getNonexistentChildFile ("adm_step_", ".wav");
        {
            std::ofstream out (fStep.getFullPathName().toStdString(), std::ios::binary);
            out.write (reinterpret_cast<const char*> (bytes.data()), (std::streamsize) bytes.size());
        }

        const auto imp = AdmBwf::importFile (fStep);
        fStep.deleteFile();

        // At 0.40 s (19200 frames, well before 0.50 s step), X MUST still hold -1.0 (NOT ramp linearly to 0.6!)
        // At 0.55 s (26400 frames, after 5.208 ms ramp), X MUST be +1.0!
        const bool ok = imp.error.isEmpty() && ! imp.state.tracks.empty()
                     && std::abs (imp.state.tracks[0].surroundPanAt (19200).x - (-1.0f)) < 0.02f
                     && std::abs (imp.state.tracks[0].surroundPanAt (26400).x - 1.0f) < 0.02f;
        check (ok, "ADM-011 / DOLBY-013: >= 30 ms jumpPosition blocks reconstruct hold + 5.208 ms short ramp instead of slow linear ramp");
    }

    // 9. DOLBY-002/011/012/015 & ADM-006 & BW64-002/006/007/008/009: Negative strict validator checks
    {
        // Build a valid minimal Dolby 1-object ADM WAV, then mutate specific clauses and confirm strict rejection
        AdmBwf::Metadata m;
        m.programmeName = "NegTest";
        m.sampleRate = 48000;
        m.bitsPerSample = 24;
        m.numChannels = 1;
        m.numFrames = 4800;
        m.hasBed712 = false;
        m.profile = AdmBwf::ExportProfile::dolbyAtmosV1_1;
        AdmBwf::ObjectTrackDesc od;
        od.name = "ObjA";
        od.firstChannelIndex = 0;
        AdmBwf::BlockKeyframe kf;
        kf.rtimeSec = 0.0; kf.durationSec = 0.1;
        kf.x = 0.0f; kf.y = 1.0f; kf.z = 0.0f;
        kf.gain = 1.5f; // ADM-009: > 1.0 linear gain preserved without [0, 1] clamp!
        od.keyframesL.push_back (kf);
        m.objects.push_back (od);

        std::vector<AdmBwf::ChnaEntry> chna;
        const std::string baseXml = AdmBwf::buildAxml (m, chna).toStdString();
        const bool gainUnclamped = (baseXml.find ("<gain>1.500000</gain>") != std::string::npos);

        const auto baseWav = buildCustomAdmWav (baseXml, 1, 48000, 24, 4800, chna);
        const auto rBase = AdmBwf::validateBytes (baseWav.data(), baseWav.size(), AdmBwf::ValidationProfile::dolbyAtmosV1_1);

        // Forbidden <audioObjectLabel> rejected in Dolby mode
        std::string xmlBadLabel = baseXml;
        const auto posAo = xmlBadLabel.find ("<audioPackFormatIDRef>");
        xmlBadLabel.insert (posAo, "<audioObjectLabel language=\"en\">binaural:mid</audioObjectLabel>\n");
        const auto wBadLabel = buildCustomAdmWav (xmlBadLabel, 1, 48000, 24, 4800, chna);
        const auto rBadLabel = AdmBwf::validateBytes (wBadLabel.data(), wBadLabel.size(), AdmBwf::ValidationProfile::dolbyAtmosV1_1);

        // Forbidden <profileList> rejected in Dolby mode
        std::string xmlBadProf = baseXml;
        const auto posAfe = xmlBadProf.find ("<audioFormatExtended>") + std::strlen ("<audioFormatExtended>");
        xmlBadProf.insert (posAfe, "\n<profileList><profile>ITU-R BS.2076-2</profile></profileList>");
        const auto wBadProf = buildCustomAdmWav (xmlBadProf, 1, 48000, 24, 4800, chna);
        const auto rBadProf = AdmBwf::validateBytes (wBadProf.data(), wBadProf.size(), AdmBwf::ValidationProfile::dolbyAtmosV1_1);

        // Valid Dolby zoneExclusion (ZM1 + ZB + ZT) accepted; invalid zone rejected (DOLBY-012)
        std::string xmlGoodZone = baseXml;
        const auto posJp = xmlGoodZone.find ("<jumpPosition");
        xmlGoodZone.insert (posJp,
            "<zoneExclusion>"
            "<zone minX=\"-1.0\" maxX=\"1.0\" minY=\"-1.0\" maxY=\"-0.41934\" minZ=\"-0.499\" maxZ=\"0.499\">ZM1</zone>"
            "<zone minX=\"-1.0\" maxX=\"1.0\" minY=\"-1.0\" maxY=\"1.0\" minZ=\"-1.0\" maxZ=\"-0.4995\">ZB</zone>"
            "<zone minX=\"-1.0\" maxX=\"1.0\" minY=\"-1.0\" maxY=\"1.0\" minZ=\"0.4995\" maxZ=\"1.0\">ZT</zone>"
            "</zoneExclusion>\n");
        const auto wGoodZone = buildCustomAdmWav (xmlGoodZone, 1, 48000, 24, 4800, chna);
        const auto rGoodZone = AdmBwf::validateBytes (wGoodZone.data(), wGoodZone.size(), AdmBwf::ValidationProfile::dolbyAtmosV1_1);

        std::string xmlBadZone = baseXml;
        xmlBadZone.insert (posJp, "<zoneExclusion><zone minX=\"0\" maxX=\"1\" minY=\"0\" maxY=\"1\" minZ=\"0\" maxZ=\"1\">BOGUS</zone></zoneExclusion>\n");
        const auto wBadZone = buildCustomAdmWav (xmlBadZone, 1, 48000, 24, 4800, chna);
        const auto rBadZone = AdmBwf::validateBytes (wBadZone.data(), wBadZone.size(), AdmBwf::ValidationProfile::dolbyAtmosV1_1);

        // parseChna: accepts zeroed unused slot, rejects non-zero unused slot and non-zero pad byte (BW64-008/009)
        auto chnaPayload = AdmBwf::serializeChna (1, chna);
        chnaPayload.resize (chnaPayload.size() + 40, 0); // 1 unused zeroed slot
        int parsedTr = 0;
        std::vector<AdmBwf::ChnaEntry> parsedE;
        const bool unusedZeroOk = AdmBwf::parseChna (chnaPayload.data(), chnaPayload.size(), parsedTr, parsedE) && parsedE.size() == 1;
        auto badUnused = chnaPayload;
        badUnused.back() = 1; // dirty unused slot
        const bool dirtyUnusedRejected = ! AdmBwf::parseChna (badUnused.data(), badUnused.size(), parsedTr, parsedE);
        auto badPad = AdmBwf::serializeChna (1, chna);
        badPad[4 + 39] = 0x42; // non-zero pad byte
        const bool dirtyPadRejected = ! AdmBwf::parseChna (badPad.data(), badPad.size(), parsedTr, parsedE);

        // WavCodec: rejects RF64 without ds64 at offset 12 & data-before-fmt (BW64-002, BW64-006)
        auto wavCodec = tq::createWavCodec();
        std::vector<uint8_t> badRf64 = { 'R', 'F', '6', '4', 0xff, 0xff, 0xff, 0xff, 'W', 'A', 'V', 'E' };
        uint8_t fmt2[16] {};
        writeLE16 (fmt2 + 0, 1); writeLE16 (fmt2 + 2, 1); writeLE32 (fmt2 + 4, 48000);
        writeLE32 (fmt2 + 8, 48000 * 3); writeLE16 (fmt2 + 12, 3); writeLE16 (fmt2 + 14, 24);
        appendChunk (badRf64, "fmt ", fmt2, 16);
        uint8_t pcm3[4] {};
        appendChunk (badRf64, "data", pcm3, 3);
        const bool rf64NoDs64Rejected = (wavCodec->openMemory (badRf64) == nullptr);

        std::vector<uint8_t> dataBeforeFmt = { 'R', 'I', 'F', 'F', 0, 0, 0, 0, 'W', 'A', 'V', 'E' };
        appendChunk (dataBeforeFmt, "data", pcm3, 3);
        appendChunk (dataBeforeFmt, "fmt ", fmt2, 16);
        writeLE32 (dataBeforeFmt.data() + 4, (uint32_t) (dataBeforeFmt.size() - 8));
        const bool dataBeforeFmtRejected = (wavCodec->openMemory (dataBeforeFmt) == nullptr);

        // Crafted 16-bit blockAlign truncation (numChannels=16384 * 4 bytes = 65536 -> 0 mod 65536) must be rejected (BW64-006)
        std::vector<uint8_t> overflowBlockAlign = { 'R', 'I', 'F', 'F', 0, 0, 0, 0, 'W', 'A', 'V', 'E' };
        uint8_t fmtOverflow[16] {};
        writeLE16 (fmtOverflow + 0, 1); writeLE16 (fmtOverflow + 2, 16384); writeLE32 (fmtOverflow + 4, 48000);
        writeLE32 (fmtOverflow + 8, 48000); writeLE16 (fmtOverflow + 12, 1); writeLE16 (fmtOverflow + 14, 32);
        appendChunk (overflowBlockAlign, "fmt ", fmtOverflow, 16);
        appendChunk (overflowBlockAlign, "data", pcm3, 4);
        writeLE32 (overflowBlockAlign.data() + 4, (uint32_t) (overflowBlockAlign.size() - 8));
        const bool overflowBlockAlignRejected = (wavCodec->openMemory (overflowBlockAlign) == nullptr);

        check (gainUnclamped && rBase.ok && ! rBadLabel.ok && ! rBadProf.ok
               && rGoodZone.ok && ! rBadZone.ok
               && unusedZeroOk && dirtyUnusedRejected && dirtyPadRejected
               && rf64NoDs64Rejected && dataBeforeFmtRejected && overflowBlockAlignRejected,
               "DOLBY-002/011/012 / ADM-009 / BW64-002/006/008/009: unclamped linear gain >1.0, Dolby whitelist & zoneExclusion checks, chna unused-slot/pad rules, and WavCodec header/overflow checks");
    }
}
