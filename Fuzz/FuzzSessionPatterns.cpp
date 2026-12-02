#include "Session.h"
#include "SessionMixer.h"
#include "SequenceMidi.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>

namespace
{
    struct ByteCursor
    {
        const uint8_t* ptr = nullptr;
        size_t len = 0;
        size_t pos = 0;

        bool has (size_t n) const noexcept { return pos + n <= len; }

        uint8_t u8() noexcept
        {
            return pos < len ? ptr[pos++] : 0;
        }

        uint16_t u16() noexcept
        {
            const uint16_t lo = u8();
            const uint16_t hi = u8();
            return static_cast<uint16_t> (lo | (hi << 8));
        }

        int32_t i32() noexcept
        {
            uint32_t v = 0;
            for (int i = 0; i < 4; ++i)
                v |= static_cast<uint32_t> (u8()) << (8 * i);
            return static_cast<int32_t> (v);
        }

        float unit() noexcept
        {
            return static_cast<float> (u8()) / 255.0f;
        }
    };
}

extern "C" int LLVMFuzzerTestOneInput (const uint8_t* data, size_t size)
{
    if (data == nullptr || size == 0 || size > (256u * 1024u))
        return 0;

    // 1. Fuzz Standard MIDI File (.mid) binary parser on raw bytes (zero disk I/O).
    {
        torq::MemoryInputStream mis (data, size, false);
        torq::MidiFile mf;
        if (mf.readFrom (mis))
        {
            const int numTracks = std::min (mf.getNumTracks(), 16);
            for (int t = 0; t < numTracks; ++t)
            {
                if (const auto* seq = mf.getTrack (t))
                    (void) seq->getNumEvents();
            }
        }
    }

    // 2. Fuzz SessionFile::readEnvelopes XML parser on arbitrary text/XML bytes.
    if (size <= 32768u)
    {
        const torq::String text (reinterpret_cast<const char*> (data), size);
        if (auto xml = torq::parseXML (text))
        {
            SessionState xs = SessionState::newEmpty (48000.0);
            const auto tid = xs.addTrack().id;
            SessionFile::readEnvelopes (xs, tid, *xml, 1.0);
        }
    }

    // 3. Fuzz SessionState + SessionPattern + SessionEdits + SessionMixer::render.
    ByteCursor cur { data, size, 0 };
    const double rates[] = { 44100.0, 48000.0, 96000.0 };
    SessionState s = SessionState::newEmpty (rates[cur.u8() % 3]);
    s.tempo = 40.0 + static_cast<double> (cur.u8() % 200);
    s.surround = (cur.u8() & 1u) != 0;
    s.spatial = (cur.u8() & 2u) != 0;

    const int nTracks = 1 + (cur.u8() % 8);
    for (int i = 0; i < nTracks; ++i)
    {
        const uint8_t kind = cur.u8() % 6;
        if (kind == 0)
            s.addTrack();
        else if (kind == 1)
            s.addInstrumentTrack();
        else if (kind == 2)
            s.addBus();
        else if (kind == 3)
            s.addFolder();
        else if (kind == 4)
            s.addVca();
        else
            s.addPatternTrack ("Pat " + torq::String (i));
    }

    if (s.findMaster() == nullptr)
        s.addMaster();

    const int nPatterns = 1 + (cur.u8() % 4);
    for (int p = 0; p < nPatterns; ++p)
    {
        const int bars = 1 + (cur.u8() % 16);
        const int spb = (cur.u8() % 2 == 0) ? 16 : 12;
        SessionEdits::addPattern (s, "P" + torq::String (p), bars, spb);
    }

    // Apply up to 32 fuzz-driven SessionEdits operations across patterns, routing, ducking, and clips.
    const int nOps = cur.u8() % 33;
    for (int op = 0; op < nOps && cur.has (3) && ! s.tracks.empty(); ++op)
    {
        const uint8_t action = cur.u8() % 14;
        const size_t ti = cur.u8() % s.tracks.size();
        const size_t ti2 = cur.u8() % s.tracks.size();
        const auto id1 = s.tracks[ti].id;
        const auto id2 = s.tracks[ti2].id;
        const auto pid = s.patterns.empty() ? 0u : s.patterns[cur.u8() % s.patterns.size()].id;

        switch (action)
        {
            case 0:
                if (pid != 0)
                    SessionEdits::setPatternStep (s, pid, id1, cur.u8() % 64, (cur.u8() & 1u) != 0,
                                                  cur.u8() % 128, cur.unit());
                break;
            case 1:
                if (pid != 0)
                    SessionEdits::setPatternStepPitch (s, pid, id1, cur.u8() % 64, static_cast<int> (cur.u8() % 128));
                break;
            case 2:
                if (pid != 0)
                    SessionEdits::setPatternStepPan (s, pid, id1, cur.u8() % 64, cur.unit() * 2.0f - 1.0f);
                break;
            case 3:
                if (pid != 0)
                    SessionEdits::placePattern (s, pid, static_cast<int> (ti), static_cast<torq::int64> (cur.u16()) * 64,
                                                1 + (cur.u8() % 4));
                break;
            case 4:
                (void) SessionEdits::ensurePatternTrackBus (s, id1);
                break;
            case 5:
                (void) SessionEdits::setTrackOutput (s, id1, id2);
                break;
            case 6:
                (void) SessionEdits::setSend (s, id1, { id2, -24.0f + cur.unit() * 30.0f, (cur.u8() & 1u) != 0 });
                break;
            case 7:
                (void) SessionEdits::setDucking (s, id1, { id2, -18.0f * cur.unit(), -36.0f * cur.unit(),
                                                           1.0f + cur.unit() * 50.0f, 10.0f + cur.unit() * 200.0f });
                break;
            case 8:
                (void) SessionEdits::setSidechain (s, id1, 1u + (cur.u8() % 4), id2);
                break;
            case 9:
                (void) SessionEdits::setTrackFolder (s, id1, id2);
                break;
            case 10:
                (void) SessionEdits::setTrackVca (s, id1, id2);
                break;
            case 11:
                (void) SessionEdits::setTrackSpatialRole (s, id1, (cur.u8() & 1u) != 0 ? SpatialRole::object : SpatialRole::bed);
                (void) SessionEdits::setTrackSpatialObjectStereo (s, id1, (cur.u8() & 1u) != 0);
                break;
            case 12:
                SessionEdits::setTempoChange (s, { static_cast<int> (1 + (cur.u8() % 8)),
                                                   40.0 + static_cast<double> (cur.u8() % 180),
                                                   2 + (cur.u8() % 6) });
                break;
            case 13:
                if (s.tracks.size() > 2 && ! s.tracks[ti].isMaster)
                    SessionEdits::removeTrack (s, static_cast<int> (ti));
                break;
            default:
                break;
        }
    }

    // Render small blocks through SessionMixer::render across hostile channel counts & loop folding.
    SessionMixer::Buffers buffers;
    const int chCounts[] = { 0, 1, 2, 6, 8 };
    const int numCh = chCounts[cur.u8() % 5];
    const int blockLen = 1 + (cur.u8() % 128);
    if ((cur.u8() & 1u) != 0)
    {
        buffers.loopFrom = 0;
        buffers.loopTo = static_cast<torq::int64> (1 + (cur.u16() % 4096));
    }

    torq::AudioBuffer<float> out (numCh, blockLen);
    out.clear();
    SessionMixer::render (s, static_cast<torq::int64> (cur.u16()), out, 0, blockLen, buffers, nullptr);

    return 0;
}
