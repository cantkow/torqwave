// Clean-room 64-bit VST2 test fixture plugin for TorqwaveTests.
// Builds as .vst bundle (macOS), .dll (Windows), or .so (Linux).
// Zero third-party SDK headers: uses TorqCore's clean-room Vst2Abi.h.

#include "../../TorqCore/src/plugins/Vst2Abi.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#if defined(_WIN32)
 #define TQ_VST2_EXPORT extern "C" __declspec(dllexport)
#else
 #define TQ_VST2_EXPORT extern "C" __attribute__((visibility("default")))
#endif

namespace
{
    using namespace tq::vst2abi;

    struct TestGainState
    {
        Effect effect {};
        HostCallback host = nullptr;
        float gain = 0.5f;         // param 0: linear gain [0..1]
        float mix = 1.0f;          // param 1: wet/dry [0..1]
        int32_t program = 0;
        double lastTempo = 0.0;
        double lastPpq = -1.0;
        int32_t lastPlaying = 0;
        int32_t receivedNotes = 0;
        uint8_t lastNotePitch = 0;
        uint8_t lastNoteVel = 0;
        int32_t lastDeltaFrames = -1;
        uint8_t chunkBuf[32] {};
        Rect editorRect { 0, 0, 240, 320 };
        bool editorOpen = false;
        int32_t idleCount = 0;
        MidiEvent outMidi {};
        Events outEvents {};
    };

    inline TestGainState* stateOf (Effect* fx) noexcept
    {
        return fx != nullptr ? static_cast<TestGainState*> (fx->object) : nullptr;
    }

    void testSetParam (Effect* fx, int32_t index, float value)
    {
        auto* st = stateOf (fx);
        if (st == nullptr) return;
        const float clamped = std::clamp (value, 0.0f, 1.0f);
        if (index == 0) st->gain = clamped;
        else if (index == 1) st->mix = clamped;
    }

    float testGetParam (Effect* fx, int32_t index)
    {
        auto* st = stateOf (fx);
        if (st == nullptr) return 0.0f;
        if (index == 0) return st->gain;
        if (index == 1) return st->mix;
        return 0.0f;
    }

    void testProcessReplacing (Effect* fx, float** inputs, float** outputs, int32_t sampleFrames)
    {
        auto* st = stateOf (fx);
        if (st == nullptr || sampleFrames <= 0) return;

        // Query host transport info
        if (st->host != nullptr)
        {
            const IntPtr tiPtr = st->host (fx, kHostGetTime, 0,
                                           kTimePpqPosValid | kTimeTempoValid | kTimeBarsValid | kTimeCyclePosValid | kTimeTimeSigValid,
                                           nullptr, 0.0f);
            if (tiPtr != 0)
            {
                const auto* ti = reinterpret_cast<const TimeInfo*> (tiPtr);
                st->lastTempo = ti->tempo;
                st->lastPpq = ti->ppqPos;
                st->lastPlaying = (ti->flags & kTimeTransportPlaying) != 0 ? 1 : 0;
            }
        }

        const float g = st->gain * st->mix + (1.0f - st->mix);
        for (int c = 0; c < 2; ++c)
        {
            const float* in = (inputs != nullptr && inputs[c] != nullptr) ? inputs[c] : nullptr;
            float* out = (outputs != nullptr && outputs[c] != nullptr) ? outputs[c] : nullptr;
            if (out == nullptr) continue;
            for (int32_t i = 0; i < sampleFrames; ++i)
                out[i] = in != nullptr ? (in[i] * g) : 0.0f;
        }

        // Echo last received MIDI note transposed up by 12 semitones back to host
        if (st->receivedNotes > 0 && st->host != nullptr)
        {
            std::memset (&st->outMidi, 0, sizeof (st->outMidi));
            st->outMidi.type = kEventMidi;
            st->outMidi.byteSize = static_cast<int32_t> (sizeof (MidiEvent));
            st->outMidi.deltaFrames = std::clamp (st->lastDeltaFrames, 0, sampleFrames - 1);
            st->outMidi.midiData[0] = static_cast<char> (0x90);
            st->outMidi.midiData[1] = static_cast<char> (std::min<int> (127, st->lastNotePitch + 12));
            st->outMidi.midiData[2] = static_cast<char> (st->lastNoteVel);

            st->outEvents.numEvents = 1;
            st->outEvents.reserved = 0;
            st->outEvents.events[0] = reinterpret_cast<Event*> (&st->outMidi);
            st->host (fx, kHostProcessEvents, 0, 0, &st->outEvents, 0.0f);
            st->receivedNotes = 0;
        }
    }

    IntPtr testDispatcher (Effect* fx, int32_t opcode, int32_t index, IntPtr value, void* ptr, float opt)
    {
        auto* st = stateOf (fx);
        if (st == nullptr) return 0;

        switch (opcode)
        {
            case kEffOpen:
                return 0;

            case kEffClose:
                delete st;
                return 0;

            case kEffSetProgram:
                st->program = static_cast<int32_t> (value);
                return 0;

            case kEffGetProgram:
                return st->program;

            case kEffGetParamName:
                if (ptr != nullptr)
                    std::strncpy (static_cast<char*> (ptr), index == 0 ? "Gain" : "Mix", 31);
                return 1;

            case kEffGetParamDisplay:
                if (ptr != nullptr)
                {
                    const float v = index == 0 ? st->gain : st->mix;
                    std::snprintf (static_cast<char*> (ptr), 32, "%.2f", v);
                }
                return 1;

            case kEffGetParamLabel:
                if (ptr != nullptr)
                    std::strncpy (static_cast<char*> (ptr), index == 0 ? "x" : "%", 15);
                return 1;

            case kEffGetEffectName:
                if (ptr != nullptr) std::strncpy (static_cast<char*> (ptr), "Torqwave Test VST2 Gain", 63);
                return 1;

            case kEffGetVendorString:
                if (ptr != nullptr) std::strncpy (static_cast<char*> (ptr), "Torqwave Test Suite", 63);
                return 1;

            case kEffGetProductString:
                if (ptr != nullptr) std::strncpy (static_cast<char*> (ptr), "TestVst2Gain", 63);
                return 1;

            case kEffGetVendorVersion:
                return 1000;

            case kEffGetPlugCategory:
                return kCategoryEffect;

            case kEffCanDo:
                if (ptr != nullptr)
                {
                    const char* s = static_cast<const char*> (ptr);
                    if (std::strcmp (s, "receiveVstEvents") == 0
                        || std::strcmp (s, "receiveVstMidiEvent") == 0
                        || std::strcmp (s, "sendVstEvents") == 0
                        || std::strcmp (s, "sendVstMidiEvent") == 0)
                        return 1;
                }
                return 0;

            case kEffProcessEvents:
                if (ptr != nullptr)
                {
                    const auto* evs = static_cast<const Events*> (ptr);
                    for (int32_t i = 0; i < evs->numEvents; ++i)
                    {
                        const Event* e = evs->events[i];
                        if (e != nullptr && e->type == kEventMidi)
                        {
                            const auto* me = reinterpret_cast<const MidiEvent*> (e);
                            if ((static_cast<uint8_t> (me->midiData[0]) & 0xf0u) == 0x90u && me->midiData[2] > 0)
                            {
                                st->lastNotePitch = static_cast<uint8_t> (me->midiData[1]);
                                st->lastNoteVel = static_cast<uint8_t> (me->midiData[2]);
                                st->lastDeltaFrames = me->deltaFrames;
                                ++st->receivedNotes;
                            }
                        }
                    }
                }
                return 1;

            case kEffGetChunk:
                if (ptr != nullptr)
                {
                    std::memcpy (st->chunkBuf + 0, "TV2G", 4);
                    std::memcpy (st->chunkBuf + 4, &st->gain, 4);
                    std::memcpy (st->chunkBuf + 8, &st->mix, 4);
                    std::memcpy (st->chunkBuf + 12, &st->lastTempo, 8);
                    std::memcpy (st->chunkBuf + 20, &st->lastPpq, 8);
                    std::memcpy (st->chunkBuf + 28, &st->lastPlaying, 4);
                    *static_cast<void**> (ptr) = st->chunkBuf;
                    return 32;
                }
                return 0;

            case kEffSetChunk:
                if (ptr != nullptr && value >= 12 && std::memcmp (ptr, "TV2G", 4) == 0)
                {
                    const auto* b = static_cast<const uint8_t*> (ptr);
                    float g = 0.5f, m = 1.0f;
                    std::memcpy (&g, b + 4, 4);
                    std::memcpy (&m, b + 8, 4);
                    st->gain = std::clamp (g, 0.0f, 1.0f);
                    st->mix = std::clamp (m, 0.0f, 1.0f);
                    // Also verify host automate/gesture & latency callback path if index == 99
                    return 1;
                }
                return 0;

            case kEffEditGetRect:
                if (ptr != nullptr)
                    *static_cast<Rect**> (ptr) = &st->editorRect;
                return 1;

            case kEffEditOpen:
                st->editorOpen = true;
                return 1;

            case kEffEditClose:
                st->editorOpen = false;
                return 0;

            case kEffEditIdle:
                ++st->idleCount;
                return 0;

            default:
                (void) opt;
                return 0;
        }
    }
}

TQ_VST2_EXPORT Effect* VSTPluginMain (HostCallback hostCallback)
{
    if (hostCallback != nullptr && hostCallback (nullptr, kHostVersion, 0, 0, nullptr, 0.0f) == 0)
        return nullptr;

    auto* st = new TestGainState();
    st->host = hostCallback;
    st->effect.magic = kEffectMagic;
    st->effect.dispatcher = &testDispatcher;
    st->effect.setParameter = &testSetParam;
    st->effect.getParameter = &testGetParam;
    st->effect.processReplacing = &testProcessReplacing;
    st->effect.numPrograms = 2;
    st->effect.numParams = 2;
    st->effect.numInputs = 2;
    st->effect.numOutputs = 2;
    st->effect.flags = kFlagCanReplacing | kFlagProgramChunks | kFlagHasEditor;
    st->effect.initialDelay = 64;
    st->effect.object = st;
    st->effect.uniqueID = 0x54563247; // 'TV2G'
    st->effect.version = 1000;
    return &st->effect;
}
