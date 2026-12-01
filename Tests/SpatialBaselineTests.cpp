#include "SpatialBaselineTests.h"
#include "TestUtils.h"
#include "../Source/AdmBwf.h"
#include "../Source/AudioEdits.h"
#include "../Source/AudioEngine.h"
#include "../Source/AudioFileIO.h"
#include "../Source/OfflineRender.h"
#include "../Source/Session.h"
#include "../Source/SessionMixer.h"
#include "../Source/SpatialRenderer.h"
#include "../Source/Surround.h"
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <string>
#include <vector>

namespace
{
    using TestUtils::check;

    constexpr double kSampleRate = 48000.0;
    constexpr int kRenderFrames = 4000;
    constexpr int kAdmFrames = 19200;         // 400 ms at 48 kHz (full BS.1770-4 gated block + multiple 50 ms keyframes)
    constexpr int kAdmShortFrames = 2400;     // 50 ms at 48 kHz for 128-channel (bed + 118 objects) export

    // =========================================================================
    // Group A (FROZEN): must never change in this PR.
    // =========================================================================
    constexpr uint64_t kFrozenStereoSession           = 0x55ebc2378ff581ecull;
    constexpr uint64_t kFrozenSurround51Session       = 0xfa517cccfb24741aull;
    constexpr uint64_t kFrozenSurround71Session       = 0xe8fadf9e22f564beull;
    constexpr uint64_t kFrozenWavMultichannel71File   = 0x671b4b112a3a625bull;

    // =========================================================================
    // Group B (TRACKED): may change only when tied to a finding ID.
    // Every entry carries a "// changed by:" line for fixers to annotate.
    //
    // Block-size invariance (REN-010, BASE-002): both static and automated
    // spatial sessions are now stepped on a fixed 32-frame session grid and
    // asserted bit-identical at block sizes 97 and 512 across all monitor modes.
    // =========================================================================

    // Static spatial sessions (asserted identical at block sizes 97 and 512)
    // changed by: LAY-004, REN-001, REN-006, REN-007, REN-011
    constexpr uint64_t kTrackedSpatialStatic712       = 0x219edc5f2234219full;
    // changed by: LAY-004, REN-001, REN-006, REN-007, REN-011
    constexpr uint64_t kTrackedSpatialStatic714       = 0xcd0a655f48748db7ull;
    // changed by: LAY-004, REN-001, REN-006, REN-007, REN-011
    constexpr uint64_t kTrackedSpatialStatic916       = 0x930181bc54c43fb8ull;
    // changed by: LAY-004, REN-001, REN-006, REN-007, REN-011, BASE-003
    constexpr uint64_t kTrackedSpatialStaticBinaural  = 0x44fecd79fdcceb2bull;

    // Automated spatial sessions (bed + mono object + stereo object + z and size automation)
    // rendered across every monitor mode at block sizes 512 and 97 (asserted identical):
    // changed by: LAY-004, REN-001, REN-006, REN-007, REN-010, REN-011, BASE-002
    constexpr uint64_t kTrackedSpatialAutoStereo512        = 0x143cdaf2e17aeec2ull;
    // changed by: LAY-004, REN-001, REN-006, REN-007, REN-010, REN-011, BASE-002
    constexpr uint64_t kTrackedSpatialAutoStereo97         = 0x143cdaf2e17aeec2ull;
    // changed by: LAY-004, REN-001, REN-006, REN-007, REN-010, REN-011, BASE-002
    constexpr uint64_t kTrackedSpatialAutoSurround51_512   = 0x6f5f863d580dbae0ull;
    // changed by: LAY-004, REN-001, REN-006, REN-007, REN-010, REN-011, BASE-002
    constexpr uint64_t kTrackedSpatialAutoSurround51_97    = 0x6f5f863d580dbae0ull;
    // changed by: LAY-004, REN-001, REN-006, REN-007, REN-010, REN-011, BASE-002
    constexpr uint64_t kTrackedSpatialAutoSurround71_512   = 0x4092dd6b4f3795a1ull;
    // changed by: LAY-004, REN-001, REN-006, REN-007, REN-010, REN-011, BASE-002
    constexpr uint64_t kTrackedSpatialAutoSurround71_97    = 0x4092dd6b4f3795a1ull;
    // changed by: LAY-004, REN-001, REN-006, REN-007, REN-010, REN-011, BASE-002
    constexpr uint64_t kTrackedSpatialAuto712_512          = 0xee7c8f60b4352572ull;
    // changed by: LAY-004, REN-001, REN-006, REN-007, REN-010, REN-011, BASE-002
    constexpr uint64_t kTrackedSpatialAuto712_97           = 0xee7c8f60b4352572ull;
    // changed by: LAY-004, REN-001, REN-006, REN-007, REN-010, REN-011, BASE-002
    constexpr uint64_t kTrackedSpatialAuto714_512          = 0x37165f2eb50b035dull;
    // changed by: LAY-004, REN-001, REN-006, REN-007, REN-010, REN-011, BASE-002
    constexpr uint64_t kTrackedSpatialAuto714_97           = 0x37165f2eb50b035dull;
    // changed by: LAY-004, REN-001, REN-006, REN-007, REN-010, REN-011, BASE-002
    constexpr uint64_t kTrackedSpatialAuto916_512          = 0x5f88ff11555dfd29ull;
    // changed by: LAY-004, REN-001, REN-006, REN-007, REN-010, REN-011, BASE-002
    constexpr uint64_t kTrackedSpatialAuto916_97           = 0x5f88ff11555dfd29ull;
    // changed by: LAY-004, REN-001, REN-006, REN-007, REN-010, REN-011, BASE-002, BASE-003
    constexpr uint64_t kTrackedSpatialAutoBinauralMixed512 = 0x27c584dad72f39ecull;
    // changed by: LAY-004, REN-001, REN-006, REN-007, REN-010, REN-011, BASE-002, BASE-003
    constexpr uint64_t kTrackedSpatialAutoBinauralMixed97  = 0x27c584dad72f39ecull;
    // changed by: LAY-004, REN-001, REN-006, REN-007, REN-010, REN-011, BASE-002, BASE-003
    constexpr uint64_t kTrackedSpatialAutoBinauralOff512   = 0xa1511cd6a4495a3eull;
    // changed by: LAY-004, REN-001, REN-006, REN-007, REN-010, REN-011, BASE-002, BASE-003
    constexpr uint64_t kTrackedSpatialAutoBinauralOff97    = 0xa1511cd6a4495a3eull;
    // changed by: LAY-004, REN-001, REN-006, REN-007, REN-010, REN-011, BASE-002
    constexpr uint64_t kTrackedSpatialAutoBinauralNear512  = 0xfcfdc1f0e95c3e27ull;
    // changed by: LAY-004, REN-001, REN-006, REN-007, REN-010, REN-011, BASE-002
    constexpr uint64_t kTrackedSpatialAutoBinauralNear97   = 0xfcfdc1f0e95c3e27ull;
    // changed by: LAY-004, REN-001, REN-006, REN-007, REN-010, REN-011, BASE-002
    constexpr uint64_t kTrackedSpatialAutoBinauralMid512   = 0x731abcd60ebb258dull;
    // changed by: LAY-004, REN-001, REN-006, REN-007, REN-010, REN-011, BASE-002
    constexpr uint64_t kTrackedSpatialAutoBinauralMid97    = 0x731abcd60ebb258dull;
    // changed by: LAY-004, REN-001, REN-006, REN-007, REN-010, REN-011, BASE-002
    constexpr uint64_t kTrackedSpatialAutoBinauralFar512   = 0x62cb226f580d6719ull;
    // changed by: LAY-004, REN-001, REN-006, REN-007, REN-010, REN-011, BASE-002
    constexpr uint64_t kTrackedSpatialAutoBinauralFar97    = 0x62cb226f580d6719ull;

    // ADM BWF export file byte hashes (with wall-clock bext payload bytes [320..337] zeroed):
    // changed by: BW64-001, BW64-012, DOLBY-001..018, LOUD-001..006
    constexpr uint64_t kTrackedAdmExportBedOnly            = 0xcbd2ba197f9f05e8ull;
    // changed by: BW64-001, BW64-012, DOLBY-001..018, LOUD-001..006
    constexpr uint64_t kTrackedAdmExportBedPlus4ObjRf64    = 0x35c3452608694074ull;
    // changed by: BW64-001, BW64-012, BW64-015, ADM-001/007/015, CD-001..006, LOUD-001..006
    constexpr uint64_t kTrackedAdmExportBedPlus4ObjBw64    = 0x5de2acbe4f4e395full;
    // changed by: BW64-001, BW64-012, DOLBY-001..018, LOUD-001..006
    constexpr uint64_t kTrackedAdmExportBedPlus118Obj      = 0x42c2e7429694dd03ull;

    // =========================================================================
    // FNV-1a 64-bit hashing helpers
    // =========================================================================
    constexpr uint64_t kFnvOffsetBasis = 14695981039346656037ull;
    constexpr uint64_t kFnvPrime       = 1099511628211ull;

    uint64_t fnv1aUpdate (uint64_t h, const uint8_t* data, size_t len) noexcept
    {
        for (size_t i = 0; i < len; ++i)
        {
            h ^= (uint64_t) data[i];
            h *= kFnvPrime;
        }
        return h;
    }

    uint64_t fnv1aU32 (uint64_t h, uint32_t v) noexcept
    {
        const uint8_t b[4] = {
            (uint8_t) (v & 0xffu),
            (uint8_t) ((v >> 8) & 0xffu),
            (uint8_t) ((v >> 16) & 0xffu),
            (uint8_t) ((v >> 24) & 0xffu)
        };
        return fnv1aUpdate (h, b, 4);
    }

    /** Channel-major FNV-1a 64 over raw IEEE-754 float bit patterns (plus shape). */
    uint64_t hashBuffer (const torq::AudioBuffer<float>& buf) noexcept
    {
        uint64_t h = kFnvOffsetBasis;
        const int numCh = buf.getNumChannels();
        const int numFrames = buf.getNumSamples();
        h = fnv1aU32 (h, (uint32_t) numCh);
        h = fnv1aU32 (h, (uint32_t) numFrames);

        for (int ch = 0; ch < numCh; ++ch)
        {
            const float* p = buf.getReadPointer (ch);
            for (int i = 0; i < numFrames; ++i)
            {
                uint32_t bits = 0;
                std::memcpy (&bits, &p[i], sizeof (bits));
                h = fnv1aU32 (h, bits);
            }
        }
        return h;
    }

    torq::String hex64 (uint64_t v)
    {
        char buf[32];
        std::snprintf (buf, sizeof (buf), "0x%016llx", (unsigned long long) v);
        return torq::String (buf);
    }

    uint32_t readLE32 (const uint8_t* p) noexcept
    {
        return (uint32_t) p[0] | ((uint32_t) p[1] << 8) | ((uint32_t) p[2] << 16) | ((uint32_t) p[3] << 24);
    }

    uint64_t readLE64 (const uint8_t* p) noexcept
    {
        return (uint64_t) readLE32 (p) | ((uint64_t) readLE32 (p + 4) << 32);
    }

    std::vector<uint8_t> readAllBytes (const torq::File& file)
    {
        std::ifstream in (file.getFullPathName().toStdString(), std::ios::binary | std::ios::ate);
        if (! in)
            return {};
        const auto sz = (size_t) in.tellg();
        in.seekg (0);
        std::vector<uint8_t> data (sz);
        if (sz > 0)
            in.read (reinterpret_cast<char*> (data.data()), (std::streamsize) sz);
        return data;
    }

    /** Hashes an ADM BWF file after zeroing the wall-clock bext originationDate and
        originationTime fields (bext payload bytes [320..337], 18 bytes total). */
    uint64_t hashAdmFileMasked (const torq::File& file, size_t& outSize, int64_t& outMaskedOffset)
    {
        outSize = 0;
        outMaskedOffset = -1;
        auto bytes = readAllBytes (file);
        outSize = bytes.size();
        if (bytes.size() < 12)
            return 0;

        const bool is64 = std::memcmp (bytes.data(), "RF64", 4) == 0
                       || std::memcmp (bytes.data(), "BW64", 4) == 0;
        uint64_t ds64DataSize = 0;
        std::map<std::string, uint64_t> ds64Table;

        size_t pos = 12;
        while (pos + 8 <= bytes.size())
        {
            const std::string id (reinterpret_cast<const char*> (bytes.data() + pos), 4);
            const uint32_t ckSize32 = readLE32 (bytes.data() + pos + 4);
            pos += 8;

            uint64_t ckLen = ckSize32;
            if (is64 && ckSize32 == 0xffffffffu)
            {
                if (id == "data")
                    ckLen = ds64DataSize;
                else if (auto it = ds64Table.find (id); it != ds64Table.end())
                    ckLen = it->second;
            }
            if (ckLen > bytes.size() - pos)
                ckLen = bytes.size() - pos;

            if (id == "ds64" && ckLen >= 28)
            {
                ds64DataSize = readLE64 (bytes.data() + pos + 8);
                const uint32_t tableLen = readLE32 (bytes.data() + pos + 24);
                const size_t maxEntries = std::min<size_t> (tableLen, (size_t) ((ckLen - 28) / 12));
                for (size_t t = 0; t < maxEntries; ++t)
                {
                    const uint8_t* te = bytes.data() + pos + 28 + t * 12;
                    ds64Table[std::string (reinterpret_cast<const char*> (te), 4)] = readLE64 (te + 4);
                }
            }
            else if (id == "bext" && ckLen >= 338)
            {
                // Zero originationDate [320..329] and originationTime [330..337] (18 bytes)
                std::memset (bytes.data() + pos + 320, 0, 18);
                outMaskedOffset = (int64_t) (pos + 320);
            }

            const uint64_t padded = ckLen + (ckLen & 1ull);
            if (padded > bytes.size() - pos)
                break;
            pos += (size_t) padded;
        }

        return fnv1aUpdate (kFnvOffsetBasis, bytes.data(), bytes.size());
    }

    // =========================================================================
    // Deterministic audio & session builders
    // =========================================================================
    AudioDocument::Snapshot makeNoise (int channels, int length, uint64_t seed, float amp = 0.20f)
    {
        torq::Random r (seed);
        torq::AudioBuffer<float> b (channels, length);
        for (int ch = 0; ch < channels; ++ch)
            for (int i = 0; i < length; ++i)
                b.setSample (ch, i, (r.nextFloat() * 2.0f - 1.0f) * amp);

        std::vector<AudioSnapshot::Segment> segs { { std::make_shared<const AudioBlock> (std::move (b)), 0, length } };
        return std::make_shared<const AudioSnapshot> (channels, std::move (segs));
    }

    SessionTrack& addNoiseTrack (SessionState& s, const char* name, int channels,
                                 torq::int64 pos, int length, uint64_t seed,
                                 torq::int64 fadeIn = 40, torq::int64 fadeOut = 120, float amp = 0.20f)
    {
        auto& t = s.addTrack();
        t.name = name;
        SessionClip c;
        c.id = s.nextId++;
        c.audio = makeNoise (channels, length, seed, amp);
        c.position = pos;
        c.length = length;
        c.fadeIn = fadeIn;
        c.fadeOut = fadeOut;
        t.clips.push_back (c);
        return t;
    }

    torq::AudioBuffer<float> renderAtBlockSize (const SessionState& s, int numFrames, int blockSize)
    {
        const int ch = s.masterChannels();
        torq::AudioBuffer<float> out (ch, numFrames);
        out.clear();

        SessionMixer::Buffers buffers;
        buffers.reserve (blockSize);
        buffers.surroundChannel = (ch > 2) ? 2 : -1;
        buffers.interfaceChannel = -1;

        for (int p = 0; p < numFrames; p += blockSize)
            SessionMixer::render (s, p, out, p, torq::jmin (blockSize, numFrames - p), buffers);

        return out;
    }

    // Group A session 1: stereo with pans, pan/volume automation, bus + sends
    SessionState buildStereoSession()
    {
        SessionState s;
        s.sampleRate = kSampleRate;

        auto& t1 = addNoiseTrack (s, "Mono Lead", 1, 100, 3200, 1001);
        t1.pan = -0.45f;
        t1.gainDb = -2.0f;
        const auto t1Id = t1.id;

        auto& t2 = addNoiseTrack (s, "Stereo Pad", 2, 250, 3400, 1002);
        t2.gainDb = -1.5f;
        const auto t2Id = t2.id;

        auto& bus = s.addBus();
        bus.name = "FX Bus";
        bus.pan = 0.25f;
        bus.gainDb = -2.5f;
        const auto busId = bus.id;

        SessionEdits::setSend (s, t1Id, { busId, -6.0f, false });
        SessionEdits::setSend (s, t2Id, { busId, -9.0f, true });
        SessionEdits::setEnvelope (s, t2Id, AutomationParameter::pan,
                                   Envelope { { { 0, -0.8f }, { 2000, 0.7f }, { 4000, -0.2f } } });
        SessionEdits::setEnvelope (s, t2Id, AutomationParameter::volume,
                                   Envelope { { { 0, -9.0f }, { 2500, -1.5f }, { 4000, -6.0f } } });

        auto& m = s.addMaster();
        m.gainDb = -1.0f;
        return s;
    }

    // Group A session 2: 5.1 master with pad positions, width, LFE, surround automation, 5.1 wide track
    SessionState buildSurround51Session()
    {
        SessionState s;
        s.sampleRate = kSampleRate;
        SessionEdits::setMasterChannels (s, Surround::fiveOneChannels);

        auto& t1 = addNoiseTrack (s, "Surround Stereo", 2, 80, 3300, 2001);
        t1.gainDb = -2.0f;
        const auto t1Id = t1.id;

        auto& t2 = addNoiseTrack (s, "Surround Sweep", 1, 0, 3600, 2002, 0, 80);
        t2.gainDb = -1.5f;
        const auto t2Id = t2.id;

        auto& t3 = addNoiseTrack (s, "Wide 5.1 Stem", 6, 200, 3100, 2003, 0, 0);
        t3.fiveOne = true;
        t3.gainDb = -2.5f;

        auto& bus = s.addBus();
        bus.name = "Surround Bus";
        bus.gainDb = -3.0f;
        const auto busId = bus.id;

        SessionEdits::setSurroundPan (s, t1Id, { 0.35f, -0.55f, 0.75f, -6.0f });
        SessionEdits::setSurroundPan (s, busId, { -0.60f, -0.80f, 0.50f, -12.0f });
        SessionEdits::setSend (s, t1Id, { busId, -5.0f, false });

        SessionEdits::setEnvelope (s, t2Id, AutomationParameter::surroundX,
                                   Envelope { { { 0, -1.0f }, { 3600, 0.8f } } });
        SessionEdits::setEnvelope (s, t2Id, AutomationParameter::surroundY,
                                   Envelope { { { 0, 1.0f }, { 3600, -0.9f } } });
        SessionEdits::setEnvelope (s, t2Id, AutomationParameter::surroundWidth,
                                   Envelope { { { 0, 1.0f }, { 3600, 0.2f } } });
        SessionEdits::setEnvelope (s, t2Id, AutomationParameter::lfe,
                                   Envelope { { { 0, -60.0f }, { 1200, -60.0f }, { 3600, -3.0f } } });

        auto& m = s.addMaster();
        m.gainDb = -0.5f;
        return s;
    }

    // Group A session 3: 7.1 master with pad positions, width, LFE, surround automation, 5.1 + 7.1 wide tracks
    SessionState buildSurround71Session()
    {
        SessionState s;
        s.sampleRate = kSampleRate;
        SessionEdits::setMasterChannels (s, Surround::sevenOneChannels);

        auto& t1 = addNoiseTrack (s, "7.1 Stereo", 2, 50, 3400, 3001);
        t1.gainDb = -2.0f;
        const auto t1Id = t1.id;

        auto& t2 = addNoiseTrack (s, "7.1 Sweep", 1, 0, 3600, 3002, 0, 80);
        t2.gainDb = -1.5f;
        const auto t2Id = t2.id;

        auto& t3 = addNoiseTrack (s, "Wide 5.1 Stem", 6, 150, 3000, 3003, 0, 0);
        t3.fiveOne = true;
        t3.gainDb = -3.0f;

        auto& t4 = addNoiseTrack (s, "Wide 7.1 Stem", 8, 250, 3000, 3004, 0, 0);
        t4.sevenOne = true;
        t4.gainDb = -2.0f;

        auto& bus = s.addBus();
        bus.name = "7.1 Bus";
        bus.gainDb = -3.0f;
        const auto busId = bus.id;

        SessionEdits::setSurroundPan (s, t1Id, { -0.40f, -0.70f, 0.65f, -4.5f });
        SessionEdits::setSurroundPan (s, busId, { 0.70f, -0.50f, 0.40f, SurroundPan::lfeOff });
        SessionEdits::setSend (s, t1Id, { busId, -6.0f, false });

        SessionEdits::setEnvelope (s, t2Id, AutomationParameter::surroundX,
                                   Envelope { { { 0, -0.9f }, { 3600, 1.0f } } });
        SessionEdits::setEnvelope (s, t2Id, AutomationParameter::surroundY,
                                   Envelope { { { 0, 0.9f }, { 3600, -1.0f } } });
        SessionEdits::setEnvelope (s, t2Id, AutomationParameter::surroundWidth,
                                   Envelope { { { 0, 0.8f }, { 3600, 0.0f } } });
        SessionEdits::setEnvelope (s, t2Id, AutomationParameter::lfe,
                                   Envelope { { { 0, -60.0f }, { 1500, -18.0f }, { 3600, -2.0f } } });

        auto& m = s.addMaster();
        m.gainDb = -0.5f;
        return s;
    }

    // Group B static spatial session (no automation, exercises bed + mono/stereo objects + all 4 BinauralModes)
    SessionState buildStaticSpatialSession (SpatialMonitorMode monitorMode)
    {
        SessionState s = SessionState::newEmpty (kSampleRate);
        SessionEdits::setSpatial (s, true);
        SessionEdits::setSpatialMonitor (s, monitorMode);

        auto& bed1 = addNoiseTrack (s, "Bed Stereo", 2, 0, 3600, 4001, 20, 60, 0.12f);
        bed1.spatialRole = SpatialRole::bed;
        bed1.binauralMode = BinauralMode::mid;
        bed1.surroundPan = { -0.25f, 0.60f, 0.80f, -9.0f, 0.30f, 0.15f };

        auto& bed2 = addNoiseTrack (s, "Bed 5.1", 6, 100, 3400, 4002, 0, 0, 0.08f);
        bed2.spatialRole = SpatialRole::bed;
        bed2.fiveOne = true;
        bed2.binauralMode = BinauralMode::off;

        auto& objMono = addNoiseTrack (s, "Mono Static Obj", 1, 50, 3500, 4003, 20, 60, 0.14f);
        objMono.spatialRole = SpatialRole::object;
        objMono.spatialObjectStereo = false;
        objMono.binauralMode = BinauralMode::nearField;
        objMono.surroundPan = { 0.65f, 0.35f, 0.0f, SurroundPan::lfeOff, 0.75f, 0.20f };

        auto& objStereo = addNoiseTrack (s, "Stereo Static Obj", 2, 120, 3300, 4004, 20, 60, 0.11f);
        objStereo.spatialRole = SpatialRole::object;
        objStereo.spatialObjectStereo = true;
        objStereo.binauralMode = BinauralMode::farField;
        objStereo.surroundPan = { -0.30f, -0.45f, 0.70f, SurroundPan::lfeOff, 0.50f, 0.35f };

        auto& m = s.addMaster();
        m.gainDb = -0.5f;
        return s;
    }

    // Group B animated spatial session (bed + mono/stereo objects + z and size automation)
    SessionState buildAnimatedSpatialSession (SpatialMonitorMode monitorMode,
                                              std::optional<BinauralMode> forceBinauralMode = std::nullopt)
    {
        SessionState s = SessionState::newEmpty (kSampleRate);
        SessionEdits::setSpatial (s, true);
        SessionEdits::setSpatialMonitor (s, monitorMode);

        auto& bed1 = addNoiseTrack (s, "Bed Pad", 2, 0, 3800, 5001, 20, 60, 0.10f);
        bed1.spatialRole = SpatialRole::bed;
        bed1.binauralMode = forceBinauralMode.value_or (BinauralMode::mid);
        bed1.surroundPan = { -0.30f, 0.50f, 0.80f, -9.0f, 0.25f, 0.10f };
        const auto bed1Id = bed1.id;

        auto& bed2 = addNoiseTrack (s, "Bed Wide 5.1", 6, 120, 3500, 5002, 0, 0, 0.07f);
        bed2.spatialRole = SpatialRole::bed;
        bed2.fiveOne = true;
        bed2.binauralMode = forceBinauralMode.value_or (BinauralMode::off);

        auto& bedBus = s.addBus();
        bedBus.name = "Bed Bus";
        bedBus.spatialRole = SpatialRole::bed;
        bedBus.binauralMode = forceBinauralMode.value_or (BinauralMode::mid);
        bedBus.surroundPan = { 0.40f, -0.40f, 0.60f, SurroundPan::lfeOff, 0.50f, 0.0f };
        bedBus.gainDb = -4.0f;
        const auto bedBusId = bedBus.id;
        SessionEdits::setSend (s, bed1Id, { bedBusId, -6.0f, false });

        auto& objMono = addNoiseTrack (s, "Mono Flying Obj", 1, 0, 3900, 5003, 20, 60, 0.12f);
        objMono.spatialRole = SpatialRole::object;
        objMono.spatialObjectStereo = false;
        objMono.binauralMode = forceBinauralMode.value_or (BinauralMode::nearField);
        objMono.surroundPan = { -0.70f, 0.80f, 0.0f, SurroundPan::lfeOff, 0.10f, 0.05f };
        const auto objMonoId = objMono.id;

        auto& objStereo = addNoiseTrack (s, "Stereo Overhead Obj", 2, 60, 3800, 5004, 20, 60, 0.10f);
        objStereo.spatialRole = SpatialRole::object;
        objStereo.spatialObjectStereo = true;
        objStereo.binauralMode = forceBinauralMode.value_or (BinauralMode::farField);
        objStereo.surroundPan = { 0.20f, -0.20f, 0.70f, SurroundPan::lfeOff, 0.60f, 0.20f };
        const auto objStereoId = objStereo.id;

        SessionEdits::setEnvelope (s, objMonoId, AutomationParameter::surroundX,
                                   Envelope { { { 0, -0.70f }, { 3900, 0.80f } } });
        SessionEdits::setEnvelope (s, objMonoId, AutomationParameter::surroundY,
                                   Envelope { { { 0, 0.80f }, { 3900, -0.60f } } });
        SessionEdits::setEnvelope (s, objMonoId, AutomationParameter::surroundZ,
                                   Envelope { { { 0, 0.00f }, { 2000, 1.00f }, { 3900, 0.25f } } });
        SessionEdits::setEnvelope (s, objMonoId, AutomationParameter::surroundSize,
                                   Envelope { { { 0, 0.05f }, { 3900, 0.75f } } });

        SessionEdits::setEnvelope (s, objStereoId, AutomationParameter::surroundZ,
                                   Envelope { { { 0, 0.20f }, { 3800, 0.95f } } });
        SessionEdits::setEnvelope (s, objStereoId, AutomationParameter::surroundSize,
                                   Envelope { { { 0, 0.10f }, { 3800, 0.60f } } });

        auto& m = s.addMaster();
        m.gainDb = -0.5f;
        return s;
    }

    // ADM BWF export session 1: 7.1.2 bed only
    SessionState buildAdmBedOnlySession()
    {
        SessionState s = SessionState::newEmpty (kSampleRate);
        SessionEdits::setSpatial (s, true);
        SessionEdits::setSpatialMonitor (s, SpatialMonitorMode::spatial712);

        auto& bed1 = addNoiseTrack (s, "Bed Stereo", 2, 0, kAdmFrames, 6001, 40, 80, 0.06f);
        bed1.spatialRole = SpatialRole::bed;
        bed1.binauralMode = BinauralMode::mid;
        bed1.surroundPan = { 0.0f, 0.6f, 0.9f, -12.0f, 0.2f, 0.0f };

        auto& bed2 = addNoiseTrack (s, "Bed Surround", 6, 0, kAdmFrames, 6002, 0, 0, 0.04f);
        bed2.spatialRole = SpatialRole::bed;
        bed2.fiveOne = true;
        bed2.binauralMode = BinauralMode::mid;

        s.addMaster();
        return s;
    }

    // ADM BWF export session 2: 7.1.2 bed + 4 object tracks (2 mono + 2 stereo, z/size/x/y automation)
    SessionState buildAdmBedPlus4ObjectsSession()
    {
        SessionState s = buildAdmBedOnlySession();
        // Remove master so we add it at the end after objects
        s.tracks.pop_back();

        auto& o1 = addNoiseTrack (s, "Obj 1 Mono Sweep", 1, 0, kAdmFrames, 6101, 20, 40, 0.05f);
        o1.spatialRole = SpatialRole::object;
        o1.spatialObjectStereo = false;
        o1.binauralMode = BinauralMode::off;
        o1.surroundPan = { -0.8f, 0.8f, 0.0f, SurroundPan::lfeOff, 0.0f, 0.1f };
        const auto o1Id = o1.id;

        auto& o2 = addNoiseTrack (s, "Obj 2 Mono Height", 1, 0, kAdmFrames, 6102, 20, 40, 0.05f);
        o2.spatialRole = SpatialRole::object;
        o2.spatialObjectStereo = false;
        o2.binauralMode = BinauralMode::nearField;
        o2.surroundPan = { 0.6f, -0.4f, 0.0f, SurroundPan::lfeOff, 0.8f, 0.3f };
        const auto o2Id = o2.id;

        auto& o3 = addNoiseTrack (s, "Obj 3 Stereo Mid", 2, 0, kAdmFrames, 6103, 20, 40, 0.04f);
        o3.spatialRole = SpatialRole::object;
        o3.spatialObjectStereo = true;
        o3.binauralMode = BinauralMode::mid;
        o3.surroundPan = { 0.0f, 0.2f, 0.75f, SurroundPan::lfeOff, 0.4f, 0.2f };
        const auto o3Id = o3.id;

        auto& o4 = addNoiseTrack (s, "Obj 4 Stereo Far", 2, 0, kAdmFrames, 6104, 20, 40, 0.04f);
        o4.spatialRole = SpatialRole::object;
        o4.spatialObjectStereo = true;
        o4.binauralMode = BinauralMode::farField;
        o4.surroundPan = { -0.25f, -0.65f, 0.60f, SurroundPan::lfeOff, 0.7f, 0.45f };

        SessionEdits::setEnvelope (s, o1Id, AutomationParameter::surroundX,
                                   Envelope { { { 0, -0.8f }, { kAdmFrames, 0.8f } } });
        SessionEdits::setEnvelope (s, o1Id, AutomationParameter::surroundZ,
                                   Envelope { { { 0, 0.0f }, { kAdmFrames, 1.0f } } });
        SessionEdits::setEnvelope (s, o2Id, AutomationParameter::surroundSize,
                                   Envelope { { { 0, 0.1f }, { kAdmFrames, 0.8f } } });
        SessionEdits::setEnvelope (s, o3Id, AutomationParameter::surroundY,
                                   Envelope { { { 0, 0.9f }, { kAdmFrames, -0.9f } } });
        SessionEdits::setEnvelope (s, o3Id, AutomationParameter::surroundZ,
                                   Envelope { { { 0, 0.1f }, { kAdmFrames, 0.9f } } });

        s.addMaster();
        return s;
    }

    // ADM BWF export session 3: 7.1.2 bed + 118 mono objects (128 total channels, short duration)
    SessionState buildAdmBedPlus118ObjectsSession()
    {
        SessionState s = SessionState::newEmpty (kSampleRate);
        SessionEdits::setSpatial (s, true);
        SessionEdits::setSpatialMonitor (s, SpatialMonitorMode::spatial712);

        auto& bed = addNoiseTrack (s, "Bed Base", 2, 0, kAdmShortFrames, 7000, 0, 0, 0.03f);
        bed.spatialRole = SpatialRole::bed;
        bed.binauralMode = BinauralMode::mid;

        static constexpr BinauralMode kModes[4] = {
            BinauralMode::off, BinauralMode::nearField, BinauralMode::mid, BinauralMode::farField
        };

        for (int i = 0; i < AdmBwf::maxObjectChannels; ++i)
        {
            const torq::String name = "Obj " + torq::String (i + 1);
            auto& obj = addNoiseTrack (s, name.toRawUTF8(), 1, 0, kAdmShortFrames, 7100ull + (uint64_t) i, 0, 0, 0.005f);
            obj.spatialRole = SpatialRole::object;
            obj.spatialObjectStereo = false;
            obj.binauralMode = kModes[i % 4];
            const float x = -1.0f + 2.0f * (float) (i % 11) / 10.0f;
            const float y = -1.0f + 2.0f * (float) ((i / 11) % 11) / 10.0f;
            const float z = (float) (i % 5) * 0.25f;
            const float sz = (float) (i % 4) * 0.20f;
            obj.surroundPan = { x, y, 0.0f, SurroundPan::lfeOff, z, sz };

            if (i < 2)
            {
                const auto id = obj.id;
                SessionEdits::setEnvelope (s, id, AutomationParameter::surroundZ,
                                           Envelope { { { 0, 0.0f }, { kAdmShortFrames, 1.0f } } });
                SessionEdits::setEnvelope (s, id, AutomationParameter::surroundSize,
                                           Envelope { { { 0, 0.0f }, { kAdmShortFrames, 0.5f } } });
            }
        }

        s.addMaster();
        return s;
    }

    // Raw IEEE-754 float bit-pattern FNV-1a constants are recorded on macOS Apple Silicon (arm64).
    // On other architectures/libm implementations (x86_64 Rosetta, Linux x86_64, Windows x64),
    // 1-ULP libm/FMA differences change raw-bit hashes, while all structural/determinism invariants
    // (block-size 97 == 512, OfflineRender == block512, repeat-write determinism, ADM validation,
    // channel count, container ID, and bext masking) remain enforced unconditionally everywhere.
   #if defined(__APPLE__) && defined(__aarch64__)
    constexpr bool kEnforceArm64BitHash = true;
   #else
    constexpr bool kEnforceArm64BitHash = false;
   #endif

    // Check helpers with clear group + entry failure messages
    void checkEqualBlockSizesAndHash (const char* group, const char* entry,
                                      const SessionState& s, int numFrames,
                                      uint64_t expectedHash, bool checkOfflineToo)
    {
        const auto buf512 = renderAtBlockSize (s, numFrames, 512);
        const auto buf97  = renderAtBlockSize (s, numFrames, 97);
        const uint64_t h512 = hashBuffer (buf512);
        const uint64_t h97  = hashBuffer (buf97);

        bool offlineOk = true;
        uint64_t hOff = h512;
        if (checkOfflineToo)
        {
            torq::AudioBuffer<float> off;
            OfflineRender::mixSession (s, { 0, numFrames }, off, nullptr, {});
            hOff = hashBuffer (off);
            offlineOk = (hOff == h512);
        }

        const bool blocksMatch = (h97 == h512);
        const bool hashMatch   = (! kEnforceArm64BitHash) || (h512 == expectedHash);
        torq::String msg = torq::String (group) + " [" + entry + "]: hash=" + hex64 (h512)
                         + " (block97=" + hex64 (h97) + ", expected=" + hex64 (expectedHash) + ")";
        if (checkOfflineToo && ! offlineOk)
            msg += " [OfflineRender mismatch: " + hex64 (hOff) + "]";
        if (! blocksMatch)
            msg += " [BLOCK-SIZE 97 vs 512 MISMATCH]";
        if (! hashMatch)
            msg += " [BASELINE HASH CHANGED]";

        check (blocksMatch && offlineOk && hashMatch, msg);
    }

    void checkTrackedPair (const char* entry, const SessionState& s, int numFrames,
                           uint64_t expected512, uint64_t expected97)
    {
        const uint64_t h512 = hashBuffer (renderAtBlockSize (s, numFrames, 512));
        const uint64_t h97  = hashBuffer (renderAtBlockSize (s, numFrames, 97));
        const bool ok512 = (! kEnforceArm64BitHash) || (h512 == expected512);
        const bool ok97  = (! kEnforceArm64BitHash) || (h97 == expected97);
        const bool blocksMatch = (h512 == h97);

        torq::String msg = torq::String ("Group B (TRACKED) [") + entry + "]: "
                         + "block512=" + hex64 (h512) + " (exp=" + hex64 (expected512) + "), "
                         + "block97=" + hex64 (h97) + " (exp=" + hex64 (expected97) + ")";
        if (! blocksMatch)
            msg += " [BLOCK-SIZE 97 vs 512 MISMATCH]";
        if (! ok512 || ! ok97)
            msg += " [BASELINE HASH CHANGED]";
        check (ok512 && ok97 && blocksMatch, msg);
    }

    void checkAdmExportHash (const char* entry, const SessionState& s, int numFrames,
                             const AdmBwf::ExportOptions& opts, uint64_t expectedHash,
                             int expectedChannels, const char* expectedContainer)
    {
        const auto tmp = torq::File::getSpecialLocation (torq::File::tempDirectory)
                             .getNonexistentChildFile ("torq_baseline_adm_", ".wav");
        const auto exp = AdmBwf::exportSession (s, { 0, numFrames }, tmp, opts);
        const auto val = AdmBwf::validateFile (tmp);

        size_t fileSize = 0;
        int64_t maskedOff = -1;
        const uint64_t hash = hashAdmFileMasked (tmp, fileSize, maskedOff);
        tmp.deleteFile();

        const bool exportOk = exp.error.isEmpty() && val.ok
                           && val.numChannels == expectedChannels
                           && val.container == expectedContainer
                           && maskedOff >= 0 && fileSize > 0;
        const bool hashMatch = (! kEnforceArm64BitHash) || (hash == expectedHash);

        torq::String msg = torq::String ("Group B (TRACKED) [") + entry + "]: "
                         + "hash=" + hex64 (hash) + " (exp=" + hex64 (expectedHash) + "), "
                         + "bytes=" + torq::String ((int64_t) fileSize)
                         + ", ch=" + torq::String (val.numChannels)
                         + ", container=" + val.container
                         + ", bextTimeMaskedAt=" + torq::String (maskedOff);
        if (! exportOk)
            msg += " [EXPORT/VALIDATE ERROR: " + exp.error + " / " + val.errors.joinIntoString ("; ") + "]";
        if (! hashMatch)
            msg += " [BASELINE HASH CHANGED]";
        check (exportOk && hashMatch, msg);
    }
}

void runSpatialBaselineTests (AudioEngine& engine)
{
    std::cout << "Spatial & ADM Baseline Hashes:" << std::endl;

    // -------------------------------------------------------------------------
    // Group A (FROZEN): Stereo, 5.1, 7.1, and non-BW64 multichannel WAV write
    // -------------------------------------------------------------------------
    checkEqualBlockSizesAndHash ("Group A (FROZEN)", "stereo_session",
                                 buildStereoSession(), kRenderFrames, kFrozenStereoSession, true);

    checkEqualBlockSizesAndHash ("Group A (FROZEN)", "surround51_session",
                                 buildSurround51Session(), kRenderFrames, kFrozenSurround51Session, true);

    const auto s71 = buildSurround71Session();
    checkEqualBlockSizesAndHash ("Group A (FROZEN)", "surround71_session",
                                 s71, kRenderFrames, kFrozenSurround71Session, true);

    // Non-BW64 8-channel 7.1 WAV write via AudioFileIO::save (24-bit PCM)
    {
        const auto mix71 = renderAtBlockSize (s71, kRenderFrames, 512);
        const auto snap = AudioEdits::fromBuffer (torq::AudioBuffer<float> (mix71));

        const auto f1 = torq::File::getSpecialLocation (torq::File::tempDirectory)
                            .getNonexistentChildFile ("torq_baseline_wav71_a_", ".wav");
        const auto f2 = torq::File::getSpecialLocation (torq::File::tempDirectory)
                            .getNonexistentChildFile ("torq_baseline_wav71_b_", ".wav");
        const auto err1 = AudioFileIO::save (*snap, kSampleRate, f1, 24, engine.formatManager);
        const auto err2 = AudioFileIO::save (*snap, kSampleRate, f2, 24, engine.formatManager);
        const auto bytes1 = readAllBytes (f1);
        const auto bytes2 = readAllBytes (f2);
        f1.deleteFile();
        f2.deleteFile();

        const bool isStandardRiff = bytes1.size() >= 12
                                 && std::memcmp (bytes1.data(), "RIFF", 4) == 0
                                 && std::memcmp (bytes1.data() + 8, "WAVE", 4) == 0;
        const uint64_t h1 = fnv1aUpdate (kFnvOffsetBasis, bytes1.data(), bytes1.size());
        const uint64_t h2 = fnv1aUpdate (kFnvOffsetBasis, bytes2.data(), bytes2.size());
        const bool hashMatch = (! kEnforceArm64BitHash) || (h1 == kFrozenWavMultichannel71File);
        const bool ok = err1.isEmpty() && err2.isEmpty() && isStandardRiff
                     && bytes1.size() == 96068 && h1 == h2 && hashMatch;

        torq::String msg = torq::String ("Group A (FROZEN) [wav_multichannel_71_file]: hash=") + hex64 (h1)
                         + " (repeat=" + hex64 (h2) + ", expected=" + hex64 (kFrozenWavMultichannel71File)
                         + ", bytes=" + torq::String ((int64_t) bytes1.size()) + ")";
        if (! isStandardRiff)
            msg += " [NOT STANDARD RIFF/WAVE]";
        if (h1 != h2)
            msg += " [NONDETERMINISTIC WAV WRITE]";
        if (! hashMatch)
            msg += " [BASELINE HASH CHANGED]";
        check (ok, msg);
    }

    // -------------------------------------------------------------------------
    // Group B (TRACKED): Static spatial renders (block-size 97 == 512 asserted)
    // -------------------------------------------------------------------------
    checkEqualBlockSizesAndHash ("Group B (TRACKED)", "spatial_static_712",
                                 buildStaticSpatialSession (SpatialMonitorMode::spatial712),
                                 kRenderFrames, kTrackedSpatialStatic712, false);
    checkEqualBlockSizesAndHash ("Group B (TRACKED)", "spatial_static_714",
                                 buildStaticSpatialSession (SpatialMonitorMode::spatial714),
                                 kRenderFrames, kTrackedSpatialStatic714, false);
    checkEqualBlockSizesAndHash ("Group B (TRACKED)", "spatial_static_916",
                                 buildStaticSpatialSession (SpatialMonitorMode::spatial916),
                                 kRenderFrames, kTrackedSpatialStatic916, false);
    checkEqualBlockSizesAndHash ("Group B (TRACKED)", "spatial_static_binaural",
                                 buildStaticSpatialSession (SpatialMonitorMode::binaural),
                                 kRenderFrames, kTrackedSpatialStaticBinaural, false);

    // -------------------------------------------------------------------------
    // Group B (TRACKED): Automated spatial renders across every monitor mode
    // and every BinauralMode (tracked at both block sizes 512 and 97)
    // -------------------------------------------------------------------------
    checkTrackedPair ("spatial_auto_stereo",
                      buildAnimatedSpatialSession (SpatialMonitorMode::stereo),
                      kRenderFrames, kTrackedSpatialAutoStereo512, kTrackedSpatialAutoStereo97);
    checkTrackedPair ("spatial_auto_surround51",
                      buildAnimatedSpatialSession (SpatialMonitorMode::surround51),
                      kRenderFrames, kTrackedSpatialAutoSurround51_512, kTrackedSpatialAutoSurround51_97);
    checkTrackedPair ("spatial_auto_surround71",
                      buildAnimatedSpatialSession (SpatialMonitorMode::surround71),
                      kRenderFrames, kTrackedSpatialAutoSurround71_512, kTrackedSpatialAutoSurround71_97);
    checkTrackedPair ("spatial_auto_712",
                      buildAnimatedSpatialSession (SpatialMonitorMode::spatial712),
                      kRenderFrames, kTrackedSpatialAuto712_512, kTrackedSpatialAuto712_97);
    checkTrackedPair ("spatial_auto_714",
                      buildAnimatedSpatialSession (SpatialMonitorMode::spatial714),
                      kRenderFrames, kTrackedSpatialAuto714_512, kTrackedSpatialAuto714_97);
    checkTrackedPair ("spatial_auto_916",
                      buildAnimatedSpatialSession (SpatialMonitorMode::spatial916),
                      kRenderFrames, kTrackedSpatialAuto916_512, kTrackedSpatialAuto916_97);
    checkTrackedPair ("spatial_auto_binaural_mixed",
                      buildAnimatedSpatialSession (SpatialMonitorMode::binaural),
                      kRenderFrames, kTrackedSpatialAutoBinauralMixed512, kTrackedSpatialAutoBinauralMixed97);
    checkTrackedPair ("spatial_auto_binaural_off",
                      buildAnimatedSpatialSession (SpatialMonitorMode::binaural, BinauralMode::off),
                      kRenderFrames, kTrackedSpatialAutoBinauralOff512, kTrackedSpatialAutoBinauralOff97);
    checkTrackedPair ("spatial_auto_binaural_near",
                      buildAnimatedSpatialSession (SpatialMonitorMode::binaural, BinauralMode::nearField),
                      kRenderFrames, kTrackedSpatialAutoBinauralNear512, kTrackedSpatialAutoBinauralNear97);
    checkTrackedPair ("spatial_auto_binaural_mid",
                      buildAnimatedSpatialSession (SpatialMonitorMode::binaural, BinauralMode::mid),
                      kRenderFrames, kTrackedSpatialAutoBinauralMid512, kTrackedSpatialAutoBinauralMid97);
    checkTrackedPair ("spatial_auto_binaural_far",
                      buildAnimatedSpatialSession (SpatialMonitorMode::binaural, BinauralMode::farField),
                      kRenderFrames, kTrackedSpatialAutoBinauralFar512, kTrackedSpatialAutoBinauralFar97);

    // -------------------------------------------------------------------------
    // Group B (TRACKED): ADM BWF export file byte hashes (bext time masked)
    // -------------------------------------------------------------------------
    {
        AdmBwf::ExportOptions opts;
        opts.programmeName = "Torqwave Baseline Bed Only";
        opts.targetSampleRate = 48000;
        opts.bitsPerSample = 24;
        opts.keyframeStepSec = 0.050;
        opts.forceRf64 = false;
        opts.useBw64Header = false;
        opts.includeBed712 = true;
        opts.timeReferenceSamples = 48000ull * 3600ull;   // 01:00:00:00
        checkAdmExportHash ("adm_export_bed_only", buildAdmBedOnlySession(), kAdmFrames,
                            opts, kTrackedAdmExportBedOnly, 10, "RIFF");
    }

    {
        const auto s4 = buildAdmBedPlus4ObjectsSession();

        AdmBwf::ExportOptions rfOpts;
        rfOpts.programmeName = "Torqwave Baseline Bed+4Obj RF64";
        rfOpts.targetSampleRate = 48000;
        rfOpts.bitsPerSample = 24;
        rfOpts.keyframeStepSec = 0.050;
        rfOpts.forceRf64 = true;
        rfOpts.useBw64Header = false;
        rfOpts.includeBed712 = true;
        rfOpts.timeReferenceSamples = 48000ull * 3600ull;
        checkAdmExportHash ("adm_export_bed_plus_4_objects_rf64", s4, kAdmFrames,
                            rfOpts, kTrackedAdmExportBedPlus4ObjRf64, 16, "RF64");

        AdmBwf::ExportOptions bwOpts = rfOpts;
        bwOpts.programmeName = "Torqwave Baseline Bed+4Obj BW64";
        bwOpts.profile = AdmBwf::ExportProfile::ituBs2076_3;
        bwOpts.forceRf64 = true;
        bwOpts.useBw64Header = true;
        checkAdmExportHash ("adm_export_bed_plus_4_objects_bw64", s4, kAdmFrames,
                            bwOpts, kTrackedAdmExportBedPlus4ObjBw64, 16, "BW64");
    }

    {
        AdmBwf::ExportOptions opts118;
        opts118.programmeName = "Torqwave Baseline Bed+118Obj";
        opts118.targetSampleRate = 48000;
        opts118.bitsPerSample = 24;
        opts118.keyframeStepSec = 0.050;
        opts118.forceRf64 = false;
        opts118.useBw64Header = false;
        opts118.includeBed712 = true;
        opts118.timeReferenceSamples = 48000ull * 3600ull;
        checkAdmExportHash ("adm_export_bed_plus_118_objects", buildAdmBedPlus118ObjectsSession(),
                            kAdmShortFrames, opts118, kTrackedAdmExportBedPlus118Obj, 128, "RIFF");
    }
}
