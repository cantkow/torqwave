#pragma once

// Clean-room 64-bit VST 2.4 C binary ABI definitions for interoperability under AGPL-3.0.
// Written from scratch with zero third-party SDK headers, source code, or trademarks.

#include <cstddef>
#include <cstdint>

namespace tq::vst2abi
{
    struct Effect;

    using IntPtr = intptr_t;
    using HostCallback = IntPtr (*) (Effect* effect, int32_t opcode, int32_t index, IntPtr value, void* ptr, float opt);
    using DispatcherProc = IntPtr (*) (Effect* effect, int32_t opcode, int32_t index, IntPtr value, void* ptr, float opt);
    using ProcessProc = void (*) (Effect* effect, float** inputs, float** outputs, int32_t sampleFrames);
    using ProcessDoubleProc = void (*) (Effect* effect, double** inputs, double** outputs, int32_t sampleFrames);
    using SetParamProc = void (*) (Effect* effect, int32_t index, float parameter);
    using GetParamProc = float (*) (Effect* effect, int32_t index);
    using EntryPoint = Effect* (*) (HostCallback hostCallback);

    constexpr int32_t kEffectMagic = 0x56737450; // 'VstP'

    // Effect flags
    constexpr int32_t kFlagHasEditor          = 1 << 0;
    constexpr int32_t kFlagCanReplacing       = 1 << 4;
    constexpr int32_t kFlagProgramChunks      = 1 << 5;
    constexpr int32_t kFlagIsSynth            = 1 << 8;
    constexpr int32_t kFlagNoSoundInStop      = 1 << 9;
    constexpr int32_t kFlagCanDoubleReplacing = 1 << 12;

    // Plugin categories returned by kEffGetPlugCategory
    constexpr int32_t kCategoryUnknown        = 0;
    constexpr int32_t kCategoryEffect         = 1;
    constexpr int32_t kCategorySynth          = 2;
    constexpr int32_t kCategoryAnalysis       = 3;
    constexpr int32_t kCategoryMastering      = 4;
    constexpr int32_t kCategorySpacializer    = 5;
    constexpr int32_t kCategoryRoomFx         = 6;
    constexpr int32_t kCategorySurroundFx     = 7;
    constexpr int32_t kCategoryRestoration    = 8;
    constexpr int32_t kCategoryOfflineProcess = 9;
    constexpr int32_t kCategoryShell          = 10;
    constexpr int32_t kCategoryGenerator      = 11;

    // Host-to-plugin dispatcher opcodes
    constexpr int32_t kEffOpen                     = 0;
    constexpr int32_t kEffClose                    = 1;
    constexpr int32_t kEffSetProgram               = 2;
    constexpr int32_t kEffGetProgram               = 3;
    constexpr int32_t kEffSetProgramName           = 4;
    constexpr int32_t kEffGetProgramName           = 5;
    constexpr int32_t kEffGetParamLabel            = 6;
    constexpr int32_t kEffGetParamDisplay          = 7;
    constexpr int32_t kEffGetParamName             = 8;
    constexpr int32_t kEffSetSampleRate            = 10;
    constexpr int32_t kEffSetBlockSize             = 11;
    constexpr int32_t kEffMainsChanged             = 12;
    constexpr int32_t kEffEditGetRect              = 13;
    constexpr int32_t kEffEditOpen                 = 14;
    constexpr int32_t kEffEditClose                = 15;
    constexpr int32_t kEffEditIdle                 = 19;
    constexpr int32_t kEffGetChunk                 = 23;
    constexpr int32_t kEffSetChunk                 = 24;
    constexpr int32_t kEffProcessEvents            = 25;
    constexpr int32_t kEffCanBeAutomated           = 26;
    constexpr int32_t kEffString2Parameter         = 27;
    constexpr int32_t kEffGetProgramNameIndexed    = 29;
    constexpr int32_t kEffGetPlugCategory          = 35;
    constexpr int32_t kEffSetBypass                = 44;
    constexpr int32_t kEffGetEffectName            = 45;
    constexpr int32_t kEffGetVendorString          = 47;
    constexpr int32_t kEffGetProductString         = 48;
    constexpr int32_t kEffGetVendorVersion         = 49;
    constexpr int32_t kEffCanDo                    = 51;
    constexpr int32_t kEffGetTailSize              = 52;
    constexpr int32_t kEffGetVstVersion            = 58;
    constexpr int32_t kEffBeginSetProgram          = 67;
    constexpr int32_t kEffEndSetProgram            = 68;
    constexpr int32_t kEffShellGetNextPlugin       = 70;
    constexpr int32_t kEffStartProcess             = 71;
    constexpr int32_t kEffStopProcess              = 72;
    constexpr int32_t kEffSetProcessPrecision      = 77;
    constexpr int32_t kEffGetNumMidiInputChannels  = 78;
    constexpr int32_t kEffGetNumMidiOutputChannels = 79;

    // Plugin-to-host callback opcodes
    constexpr int32_t kHostAutomate                = 0;
    constexpr int32_t kHostVersion                 = 1;
    constexpr int32_t kHostCurrentId               = 2;
    constexpr int32_t kHostIdle                    = 3;
    constexpr int32_t kHostWantMidi                = 6;
    constexpr int32_t kHostGetTime                 = 7;
    constexpr int32_t kHostProcessEvents           = 8;
    constexpr int32_t kHostIOChanged               = 13;
    constexpr int32_t kHostSizeWindow              = 15;
    constexpr int32_t kHostGetSampleRate           = 16;
    constexpr int32_t kHostGetBlockSize            = 17;
    constexpr int32_t kHostGetInputLatency         = 18;
    constexpr int32_t kHostGetOutputLatency        = 19;
    constexpr int32_t kHostGetCurrentProcessLevel  = 23;
    constexpr int32_t kHostGetAutomationState      = 24;
    constexpr int32_t kHostGetVendorString         = 32;
    constexpr int32_t kHostGetProductString        = 33;
    constexpr int32_t kHostGetVendorVersion        = 34;
    constexpr int32_t kHostCanDo                   = 37;
    constexpr int32_t kHostGetLanguage             = 38;
    constexpr int32_t kHostUpdateDisplay           = 42;
    constexpr int32_t kHostBeginEdit               = 43;
    constexpr int32_t kHostEndEdit                 = 44;

    // Event types
    constexpr int32_t kEventMidi  = 1;
    constexpr int32_t kEventSysEx = 6;

    // Process precision
    constexpr int32_t kPrecision32 = 0;
    constexpr int32_t kPrecision64 = 1;

    // TimeInfo flags
    constexpr int32_t kTimeTransportChanged     = 1 << 0;
    constexpr int32_t kTimeTransportPlaying     = 1 << 1;
    constexpr int32_t kTimeTransportCycleActive = 1 << 2;
    constexpr int32_t kTimeNanosValid           = 1 << 8;
    constexpr int32_t kTimePpqPosValid          = 1 << 9;
    constexpr int32_t kTimeTempoValid           = 1 << 10;
    constexpr int32_t kTimeBarsValid            = 1 << 11;
    constexpr int32_t kTimeCyclePosValid        = 1 << 12;
    constexpr int32_t kTimeTimeSigValid         = 1 << 13;

    struct Effect
    {
        int32_t magic;
        DispatcherProc dispatcher;
        ProcessProc processDeprecated;
        SetParamProc setParameter;
        GetParamProc getParameter;
        int32_t numPrograms;
        int32_t numParams;
        int32_t numInputs;
        int32_t numOutputs;
        int32_t flags;
        IntPtr resvd1;
        IntPtr resvd2;
        int32_t initialDelay;
        int32_t realQualities;
        int32_t offQualities;
        float ioRatio;
        void* object;
        void* user;
        int32_t uniqueID;
        int32_t version;
        ProcessProc processReplacing;
        ProcessDoubleProc processDoubleReplacing;
        char future[56];
    };

    struct Rect
    {
        int16_t top;
        int16_t left;
        int16_t bottom;
        int16_t right;
    };

    struct Event
    {
        int32_t type;
        int32_t byteSize;
        int32_t deltaFrames;
        int32_t flags;
        char data[16];
    };

    struct MidiEvent
    {
        int32_t type;
        int32_t byteSize;
        int32_t deltaFrames;
        int32_t flags;
        int32_t noteLength;
        int32_t noteOffset;
        char midiData[4];
        char detune;
        char noteOffVelocity;
        char reserved1;
        char reserved2;
    };

    struct Events
    {
        int32_t numEvents;
        IntPtr reserved;
        Event* events[2];
    };

    struct TimeInfo
    {
        double samplePos;
        double sampleRate;
        double nanoSeconds;
        double ppqPos;
        double tempo;
        double barStartPos;
        double cycleStartPos;
        double cycleEndPos;
        int32_t timeSigNumerator;
        int32_t timeSigDenominator;
        int32_t smpteOffset;
        int32_t smpteFrameRate;
        int32_t samplesToNextClock;
        int32_t flags;
    };

    static_assert (sizeof (void*) == 8, "Clean-room VST2 host requires 64-bit platform");
    static_assert (sizeof (Effect) == 192, "VST2 Effect ABI size mismatch");
    static_assert (offsetof (Effect, dispatcher) == 8, "VST2 dispatcher offset mismatch");
    static_assert (offsetof (Effect, numPrograms) == 40, "VST2 numPrograms offset mismatch");
    static_assert (offsetof (Effect, resvd1) == 64, "VST2 resvd1 offset mismatch");
    static_assert (offsetof (Effect, uniqueID) == 112, "VST2 uniqueID offset mismatch");
    static_assert (offsetof (Effect, processReplacing) == 120, "VST2 processReplacing offset mismatch");
    static_assert (sizeof (MidiEvent) == 32, "VST2 MidiEvent ABI size mismatch");
    static_assert (sizeof (Event) == 32, "VST2 Event ABI size mismatch");
    static_assert (sizeof (TimeInfo) == 88, "VST2 TimeInfo ABI size mismatch");
    static_assert (sizeof (Rect) == 8, "VST2 Rect ABI size mismatch");
}
