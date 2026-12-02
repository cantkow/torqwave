#include "tq/AudioGraph.h"
#include "tq/Math.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#if defined(__APPLE__)
 #include <CoreFoundation/CoreFoundation.h>
 #include <dlfcn.h>
#elif defined(_WIN32)
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #define WIN32_LEAN_AND_MEAN
 #include <windows.h>
#else
 #include <dlfcn.h>
#endif

namespace tq
{
namespace
{
    // Clean-room COM-compatible binary ABI definitions for the open VST 3 specification
    // (FUnknown, IPluginFactory/2, IPluginBase, IComponent, IAudioProcessor, IEditController,
    //  IComponentHandler, IConnectionPoint, IParameterChanges, IParamValueQueue, IEventList,
    //  IPlugView, IBStream, ProcessContext).
   #if defined(_WIN32)
    #define TQ_VST3_CALL __stdcall
   #else
    #define TQ_VST3_CALL
   #endif

    using TResult    = int32_t;
    using TBool      = uint8_t;
    using TUID       = char[16];
    using IidBytes   = std::array<char, 16>;
    using ParamID    = uint32_t;
    using ParamValue = double;

   #if defined(_WIN32)
    constexpr TResult kResultOk        = 0;
    constexpr TResult kResultFalse     = 1;
    constexpr TResult kNoInterface     = static_cast<TResult> (0x80004002u);
    constexpr TResult kInvalidArgument = static_cast<TResult> (0x80070057u);
   #else
    constexpr TResult kResultOk        = 0;
    constexpr TResult kResultFalse     = 1;
    constexpr TResult kNoInterface     = -1;
    constexpr TResult kInvalidArgument = 2;
   #endif

    constexpr IidBytes makeIid (uint32_t a, uint32_t b, uint32_t c, uint32_t d) noexcept
    {
        return {
           #if defined(_WIN32)
            static_cast<char> ((a >> 0) & 0xff), static_cast<char> ((a >> 8) & 0xff),
            static_cast<char> ((a >> 16) & 0xff), static_cast<char> ((a >> 24) & 0xff),
            static_cast<char> ((b >> 16) & 0xff), static_cast<char> ((b >> 24) & 0xff),
            static_cast<char> ((b >> 0) & 0xff), static_cast<char> ((b >> 8) & 0xff),
           #else
            static_cast<char> ((a >> 24) & 0xff), static_cast<char> ((a >> 16) & 0xff),
            static_cast<char> ((a >> 8) & 0xff), static_cast<char> ((a >> 0) & 0xff),
            static_cast<char> ((b >> 24) & 0xff), static_cast<char> ((b >> 16) & 0xff),
            static_cast<char> ((b >> 8) & 0xff), static_cast<char> ((b >> 0) & 0xff),
           #endif
            static_cast<char> ((c >> 24) & 0xff), static_cast<char> ((c >> 16) & 0xff),
            static_cast<char> ((c >> 8) & 0xff), static_cast<char> ((c >> 0) & 0xff),
            static_cast<char> ((d >> 24) & 0xff), static_cast<char> ((d >> 16) & 0xff),
            static_cast<char> ((d >> 8) & 0xff), static_cast<char> ((d >> 0) & 0xff)
        };
    }

    constexpr IidBytes kIidFUnknown          = makeIid (0x00000000u, 0x00000000u, 0xC0000000u, 0x00000046u);
    constexpr IidBytes kIidIPluginFactory2   = makeIid (0x0007B650u, 0xF24B4C0Bu, 0xA464EDB9u, 0xF00B2ABBu);
    constexpr IidBytes kIidIPluginFactory3   = makeIid (0x4555A2ABu, 0xC1234E57u, 0x9B122910u, 0x36878931u);
    constexpr IidBytes kIidIComponent        = makeIid (0xE831FF31u, 0xF2D54301u, 0x928EBBEEu, 0x25697802u);
    constexpr IidBytes kIidIAudioProcessor   = makeIid (0x42043F99u, 0xB7DA453Cu, 0xA569E79Du, 0x9AAEC33Du);
    constexpr IidBytes kIidIEditController   = makeIid (0xDCD7BBE3u, 0x7742448Du, 0xA874AACCu, 0x979C759Eu);
    constexpr IidBytes kIidIComponentHandler = makeIid (0x93A0BEA3u, 0x0BD045DBu, 0x8E890B0Cu, 0xC1E46AC6u);
    constexpr IidBytes kIidIConnectionPoint  = makeIid (0x70A4156Fu, 0x6E6E4026u, 0x989148BFu, 0xAA60D8D1u);
    constexpr IidBytes kIidIParamValueQueue  = makeIid (0x01263A18u, 0xED074F6Fu, 0x98C9D356u, 0x4686F9FDu);
    constexpr IidBytes kIidIParameterChanges = makeIid (0xA4779663u, 0x0BB64A56u, 0xB44384A8u, 0x466FEB9Du);
    constexpr IidBytes kIidIEventList        = makeIid (0x3A2C4214u, 0x346349FEu, 0xB2C4F397u, 0xB9695A44u);
    constexpr IidBytes kIidIBStream          = makeIid (0xC3BF6EA2u, 0x30994EF5u, 0x9B6BF990u, 0x1EE33E9Bu);
    constexpr IidBytes kIidIHostApp          = makeIid (0x58E595CCu, 0xDB2D4969u, 0x8B6AAF8Cu, 0x36A664E5u);
    constexpr IidBytes kIidIMessage          = makeIid (0x936F033Bu, 0xC6C047DBu, 0xBB0882F8u, 0x13C1E613u);
    constexpr IidBytes kIidIAttributeList    = makeIid (0x1E5F0AEBu, 0xCC7F4533u, 0xA2544011u, 0x38AD5EE4u);
    constexpr IidBytes kIidIPlugIfSupport    = makeIid (0x4FB58B9Eu, 0x9EAA4E0Fu, 0xAB361C1Cu, 0xCCB56FEAu);
    constexpr IidBytes kIidIPlugFrame        = makeIid (0x367FAF01u, 0xAFA946D1u, 0x9D4D8C3Eu, 0x67063A74u);
    constexpr IidBytes kIidIMidiMapping      = makeIid (0xDF0FF9F7u, 0x49B74669u, 0xB63AB732u, 0x7ADBF5E5u);

    inline bool iidEqual (const TUID a, const IidBytes& b) noexcept { return std::memcmp (a, b.data(), 16) == 0; }

    inline std::string utf16ToUtf8 (const char16_t* s, size_t maxLen)
    {
        std::string out;
        for (size_t i = 0; i < maxLen && s[i] != 0; ++i)
        {
            const uint32_t cp = s[i];
            if (cp < 0x80)
            {
                out.push_back (static_cast<char> (cp));
            }
            else if (cp < 0x800)
            {
                out.push_back (static_cast<char> (0xc0 | (cp >> 6)));
                out.push_back (static_cast<char> (0x80 | (cp & 0x3f)));
            }
            else
            {
                out.push_back (static_cast<char> (0xe0 | (cp >> 12)));
                out.push_back (static_cast<char> (0x80 | ((cp >> 6) & 0x3f)));
                out.push_back (static_cast<char> (0x80 | (cp & 0x3f)));
            }
        }
        return out;
    }

    struct FUnknown
    {
        virtual TResult TQ_VST3_CALL queryInterface (const TUID iid, void** obj) = 0;
        virtual uint32_t TQ_VST3_CALL addRef() = 0;
        virtual uint32_t TQ_VST3_CALL release() = 0;
    };

    struct PFactoryInfo
    {
        char vendor[64];
        char url[256];
        char email[128];
        int32_t flags;
    };

    struct PClassInfo
    {
        TUID cid;
        int32_t cardinality;
        char category[32];
        char name[64];
    };

    struct PClassInfo2
    {
        TUID cid;
        int32_t cardinality;
        char category[32];
        char name[64];
        uint32_t classFlags;
        char subCategories[128];
        char vendor[64];
        char version[64];
        char sdkVersion[64];
    };

    struct IPluginFactory : FUnknown
    {
        virtual TResult TQ_VST3_CALL getFactoryInfo (PFactoryInfo* info) = 0;
        virtual int32_t TQ_VST3_CALL countClasses() = 0;
        virtual TResult TQ_VST3_CALL getClassInfo (int32_t index, PClassInfo* info) = 0;
        virtual TResult TQ_VST3_CALL createInstance (const char* cid, const char* iid, void** obj) = 0;
    };

    struct IPluginFactory2 : IPluginFactory
    {
        virtual TResult TQ_VST3_CALL getClassInfo2 (int32_t index, PClassInfo2* info) = 0;
    };

    struct IPluginFactory3 : IPluginFactory2
    {
        virtual TResult TQ_VST3_CALL getClassInfoUnicode (int32_t index, void* info) = 0;
        virtual TResult TQ_VST3_CALL setHostContext (FUnknown* context) = 0;
    };

    struct IPluginBase : FUnknown
    {
        virtual TResult TQ_VST3_CALL initialize (FUnknown* context) = 0;
        virtual TResult TQ_VST3_CALL terminate() = 0;
    };

    struct IBStream : FUnknown
    {
        virtual TResult TQ_VST3_CALL read (void* buffer, int32_t numBytes, int32_t* numBytesRead) = 0;
        virtual TResult TQ_VST3_CALL write (void* buffer, int32_t numBytes, int32_t* numBytesWritten) = 0;
        virtual TResult TQ_VST3_CALL seek (int64_t pos, int32_t mode, int64_t* result) = 0;
        virtual TResult TQ_VST3_CALL tell (int64_t* pos) = 0;
    };

    struct IConnectionPoint : FUnknown
    {
        virtual TResult TQ_VST3_CALL connect (IConnectionPoint* other) = 0;
        virtual TResult TQ_VST3_CALL disconnect (IConnectionPoint* other) = 0;
        virtual TResult TQ_VST3_CALL notify (void* message) = 0;
    };

    struct BusInfo
    {
        int32_t mediaType;
        int32_t direction;
        int32_t channelCount;
        char16_t name[128];
        int32_t busType;
        uint32_t flags;
    };

    struct IComponent : IPluginBase
    {
        virtual TResult TQ_VST3_CALL getControllerClassId (TUID classId) = 0;
        virtual TResult TQ_VST3_CALL setIoMode (int32_t mode) = 0;
        virtual int32_t TQ_VST3_CALL getBusCount (int32_t type, int32_t dir) = 0;
        virtual TResult TQ_VST3_CALL getBusInfo (int32_t type, int32_t dir, int32_t index, BusInfo& bus) = 0;
        virtual TResult TQ_VST3_CALL getRoutingInfo (void* inInfo, void* outInfo) = 0;
        virtual TResult TQ_VST3_CALL activateBus (int32_t type, int32_t dir, int32_t index, TBool state) = 0;
        virtual TResult TQ_VST3_CALL setActive (TBool state) = 0;
        virtual TResult TQ_VST3_CALL setState (IBStream* state) = 0;
        virtual TResult TQ_VST3_CALL getState (IBStream* state) = 0;
    };

    struct ViewRect
    {
        int32_t left = 0;
        int32_t top = 0;
        int32_t right = 0;
        int32_t bottom = 0;
    };

    struct IPlugView : FUnknown
    {
        virtual TResult TQ_VST3_CALL isPlatformTypeSupported (const char* type) = 0;
        virtual TResult TQ_VST3_CALL attached (void* parent, const char* type) = 0;
        virtual TResult TQ_VST3_CALL removed() = 0;
        virtual TResult TQ_VST3_CALL onWheel (float distance) = 0;
        virtual TResult TQ_VST3_CALL onKeyDown (char16_t key, int16_t keyCode, int16_t modifiers) = 0;
        virtual TResult TQ_VST3_CALL onKeyUp (char16_t key, int16_t keyCode, int16_t modifiers) = 0;
        virtual TResult TQ_VST3_CALL getSize (ViewRect* size) = 0;
        virtual TResult TQ_VST3_CALL onSize (ViewRect* newSize) = 0;
        virtual TResult TQ_VST3_CALL onFocus (TBool state) = 0;
        virtual TResult TQ_VST3_CALL setFrame (void* frame) = 0;
        virtual TResult TQ_VST3_CALL canResize() = 0;
        virtual TResult TQ_VST3_CALL checkSizeConstraint (ViewRect* rect) = 0;
    };

    struct IPlugFrame : FUnknown
    {
        virtual TResult TQ_VST3_CALL resizeView (IPlugView* view, ViewRect* newSize) = 0;
    };

    struct IMidiMapping : FUnknown
    {
        virtual TResult TQ_VST3_CALL getMidiControllerAssignment (int32_t busIndex, int16_t channel,
                                                                  int16_t midiControllerNumber, ParamID& id) = 0;
    };

    struct ParameterInfo
    {
        ParamID id;
        char16_t title[128];
        char16_t shortTitle[128];
        char16_t units[128];
        int32_t stepCount;
        ParamValue defaultNormalizedValue;
        int32_t unitId;
        int32_t flags;
    };

    struct IComponentHandler : FUnknown
    {
        virtual TResult TQ_VST3_CALL beginEdit (ParamID id) = 0;
        virtual TResult TQ_VST3_CALL performEdit (ParamID id, ParamValue valueNormalized) = 0;
        virtual TResult TQ_VST3_CALL endEdit (ParamID id) = 0;
        virtual TResult TQ_VST3_CALL restartComponent (int32_t flags) = 0;
    };

    struct IEditController : IPluginBase
    {
        virtual TResult TQ_VST3_CALL setComponentState (IBStream* state) = 0;
        virtual TResult TQ_VST3_CALL setState (IBStream* state) = 0;
        virtual TResult TQ_VST3_CALL getState (IBStream* state) = 0;
        virtual int32_t TQ_VST3_CALL getParameterCount() = 0;
        virtual TResult TQ_VST3_CALL getParameterInfo (int32_t paramIndex, ParameterInfo& info) = 0;
        virtual TResult TQ_VST3_CALL getParamStringByValue (ParamID id, ParamValue valueNormalized, char16_t string[128]) = 0;
        virtual TResult TQ_VST3_CALL getParamValueByString (ParamID id, char16_t* string, ParamValue& valueNormalized) = 0;
        virtual ParamValue TQ_VST3_CALL normalizedParamToPlain (ParamID id, ParamValue valueNormalized) = 0;
        virtual ParamValue TQ_VST3_CALL plainParamToNormalized (ParamID id, ParamValue plainValue) = 0;
        virtual ParamValue TQ_VST3_CALL getParamNormalized (ParamID id) = 0;
        virtual TResult TQ_VST3_CALL setParamNormalized (ParamID id, ParamValue value) = 0;
        virtual TResult TQ_VST3_CALL setComponentHandler (IComponentHandler* handler) = 0;
        virtual IPlugView* TQ_VST3_CALL createView (const char* name) = 0;
    };

    struct IParamValueQueue : FUnknown
    {
        virtual ParamID TQ_VST3_CALL getParameterId() = 0;
        virtual int32_t TQ_VST3_CALL getPointCount() = 0;
        virtual TResult TQ_VST3_CALL getPoint (int32_t index, int32_t& sampleOffset, ParamValue& value) = 0;
        virtual TResult TQ_VST3_CALL addPoint (int32_t sampleOffset, ParamValue value, int32_t& index) = 0;
    };

    struct IParameterChanges : FUnknown
    {
        virtual int32_t TQ_VST3_CALL getParameterCount() = 0;
        virtual IParamValueQueue* TQ_VST3_CALL getParameterData (int32_t index) = 0;
        virtual IParamValueQueue* TQ_VST3_CALL addParameterData (const ParamID& id, int32_t& index) = 0;
    };

    struct VstNoteOnEvent
    {
        int16_t channel;
        int16_t pitch;
        float tuning;
        float velocity;
        int32_t length;
        int32_t noteId;
    };

    struct VstNoteOffEvent
    {
        int16_t channel;
        int16_t pitch;
        float velocity;
        int32_t noteId;
        float tuning;
    };

    struct VstPolyPressureEvent
    {
        int16_t channel;
        int16_t pitch;
        float pressure;
        int32_t noteId;
    };

    struct VstEvent
    {
        int32_t busIndex;
        int32_t sampleOffset;
        double ppqPosition;
        uint16_t flags;
        uint16_t type;
        union alignas(8)
        {
            VstNoteOnEvent noteOn;
            VstNoteOffEvent noteOff;
            VstPolyPressureEvent polyPressure;
            uint64_t raw[3];
        };
    };
    static_assert (offsetof (VstEvent, noteOn) == 24 && sizeof (VstEvent) == 48,
                   "VstEvent must match 64-bit VST3 Event ABI layout");

    struct IEventList : FUnknown
    {
        virtual int32_t TQ_VST3_CALL getEventCount() = 0;
        virtual TResult TQ_VST3_CALL getEvent (int32_t index, VstEvent& e) = 0;
        virtual TResult TQ_VST3_CALL addEvent (VstEvent& e) = 0;
    };

    struct ProcessContext
    {
        uint32_t state;
        double sampleRate;
        int64_t projectTimeSamples;
        int64_t systemTime;
        int64_t continousTimeSamples;
        double projectTimeMusic;
        double barPositionMusic;
        double cycleStartMusic;
        double cycleEndMusic;
        double tempo;
        int32_t timeSigNumerator;
        int32_t timeSigDenominator;
        uint8_t chordKeyNote;
        uint8_t chordRootNote;
        int16_t chordMask;
        int32_t smpteOffsetSubframes;
        uint32_t frameRate;
        uint32_t frameRateFlags;
        int32_t samplesToNextClock;
    };
    static_assert (sizeof (ProcessContext) == 112,
                   "ProcessContext must match 64-bit VST3 ProcessContext ABI layout");

    struct ProcessSetup
    {
        int32_t processMode;        // 0 = kRealtime
        int32_t symbolicSampleSize; // 0 = kSample32
        int32_t maxSamplesPerBlock;
        double sampleRate;
    };

    struct AudioBusBuffers
    {
        int32_t numChannels;
        uint64_t silenceFlags;
        union
        {
            float** channelBuffers32;
            double** channelBuffers64;
        };
    };

    struct ProcessData
    {
        int32_t processMode;
        int32_t symbolicSampleSize;
        int32_t numSamples;
        int32_t numInputs;
        int32_t numOutputs;
        AudioBusBuffers* inputs;
        AudioBusBuffers* outputs;
        IParameterChanges* inputParameterChanges;
        IParameterChanges* outputParameterChanges;
        IEventList* inputEvents;
        IEventList* outputEvents;
        ProcessContext* processContext;
    };

    struct IAudioProcessor : FUnknown
    {
        virtual TResult TQ_VST3_CALL setBusArrangements (uint64_t* inputs, int32_t numIns,
                                                         uint64_t* outputs, int32_t numOuts) = 0;
        virtual TResult TQ_VST3_CALL getBusArrangement (int32_t dir, int32_t index, uint64_t& arr) = 0;
        virtual TResult TQ_VST3_CALL canProcessSampleSize (int32_t symbolicSampleSize) = 0;
        virtual uint32_t TQ_VST3_CALL getLatencySamples() = 0;
        virtual TResult TQ_VST3_CALL setupProcessing (ProcessSetup& setup) = 0;
        virtual TResult TQ_VST3_CALL setProcessing (TBool state) = 0;
        virtual TResult TQ_VST3_CALL process (ProcessData& data) = 0;
        virtual uint32_t TQ_VST3_CALL getTailSamples() = 0;
    };

    struct IAttributeList : FUnknown
    {
        virtual TResult TQ_VST3_CALL setInt (const char* id, int64_t value) = 0;
        virtual TResult TQ_VST3_CALL getInt (const char* id, int64_t& value) = 0;
        virtual TResult TQ_VST3_CALL setFloat (const char* id, double value) = 0;
        virtual TResult TQ_VST3_CALL getFloat (const char* id, double& value) = 0;
        virtual TResult TQ_VST3_CALL setString (const char* id, const char16_t* string) = 0;
        virtual TResult TQ_VST3_CALL getString (const char* id, char16_t* string, uint32_t sizeInBytes) = 0;
        virtual TResult TQ_VST3_CALL setBinary (const char* id, const void* data, uint32_t sizeInBytes) = 0;
        virtual TResult TQ_VST3_CALL getBinary (const char* id, const void*& data, uint32_t& sizeInBytes) = 0;
    };

    struct IMessage : FUnknown
    {
        virtual const char* TQ_VST3_CALL getMessageID() = 0;
        virtual void TQ_VST3_CALL setMessageID (const char* id) = 0;
        virtual IAttributeList* TQ_VST3_CALL getAttributes() = 0;
    };

    struct IPlugInterfaceSupport : FUnknown
    {
        virtual TResult TQ_VST3_CALL isPlugInterfaceSupported (const TUID _iid) = 0;
    };

    struct IHostApplication : FUnknown
    {
        virtual TResult TQ_VST3_CALL getName (char16_t name[128]) = 0;
        virtual TResult TQ_VST3_CALL createInstance (TUID cid, TUID iid, void** obj) = 0;
    };

    //==========================================================================
    class HostAttributeList final : public IAttributeList
    {
    public:
        explicit HostAttributeList (bool heapOwned = true) : owned (heapOwned) {}

        TResult TQ_VST3_CALL queryInterface (const TUID iid, void** obj) override
        {
            if (iidEqual (iid, kIidFUnknown) || iidEqual (iid, kIidIAttributeList))
            {
                addRef();
                *obj = this;
                return kResultOk;
            }
            *obj = nullptr;
            return kNoInterface;
        }
        uint32_t TQ_VST3_CALL addRef() override { return ++refs; }
        uint32_t TQ_VST3_CALL release() override
        {
            const uint32_t r = --refs;
            if (r == 0 && owned) delete this;
            return r;
        }

        TResult TQ_VST3_CALL setInt (const char* id, int64_t value) override
        {
            if (! id) return kInvalidArgument;
            std::lock_guard<std::mutex> lock (mu);
            ints[id] = value;
            return kResultOk;
        }
        TResult TQ_VST3_CALL getInt (const char* id, int64_t& value) override
        {
            if (! id) return kInvalidArgument;
            std::lock_guard<std::mutex> lock (mu);
            auto it = ints.find (id);
            if (it == ints.end()) return kResultFalse;
            value = it->second;
            return kResultOk;
        }
        TResult TQ_VST3_CALL setFloat (const char* id, double value) override
        {
            if (! id) return kInvalidArgument;
            std::lock_guard<std::mutex> lock (mu);
            floats[id] = value;
            return kResultOk;
        }
        TResult TQ_VST3_CALL getFloat (const char* id, double& value) override
        {
            if (! id) return kInvalidArgument;
            std::lock_guard<std::mutex> lock (mu);
            auto it = floats.find (id);
            if (it == floats.end()) return kResultFalse;
            value = it->second;
            return kResultOk;
        }
        TResult TQ_VST3_CALL setString (const char* id, const char16_t* string) override
        {
            if (! id || ! string) return kInvalidArgument;
            std::u16string s;
            for (const char16_t* p = string; *p != 0; ++p) s.push_back (*p);
            std::lock_guard<std::mutex> lock (mu);
            strings[id] = std::move (s);
            return kResultOk;
        }
        TResult TQ_VST3_CALL getString (const char* id, char16_t* string, uint32_t sizeInBytes) override
        {
            if (! id || ! string || sizeInBytes < sizeof (char16_t)) return kInvalidArgument;
            std::lock_guard<std::mutex> lock (mu);
            auto it = strings.find (id);
            if (it == strings.end()) return kResultFalse;
            const size_t maxChars = (sizeInBytes / sizeof (char16_t)) - 1;
            const size_t n = min (maxChars, it->second.size());
            if (n > 0) std::memcpy (string, it->second.data(), n * sizeof (char16_t));
            string[n] = 0;
            return kResultOk;
        }
        TResult TQ_VST3_CALL setBinary (const char* id, const void* data, uint32_t sizeInBytes) override
        {
            if (! id || (! data && sizeInBytes > 0)) return kInvalidArgument;
            std::vector<uint8_t> buf (sizeInBytes);
            if (sizeInBytes > 0) std::memcpy (buf.data(), data, sizeInBytes);
            std::lock_guard<std::mutex> lock (mu);
            binaries[id] = std::move (buf);
            return kResultOk;
        }
        TResult TQ_VST3_CALL getBinary (const char* id, const void*& data, uint32_t& sizeInBytes) override
        {
            if (! id) return kInvalidArgument;
            std::lock_guard<std::mutex> lock (mu);
            auto it = binaries.find (id);
            if (it == binaries.end()) return kResultFalse;
            data = it->second.empty() ? nullptr : it->second.data();
            sizeInBytes = static_cast<uint32_t> (it->second.size());
            return kResultOk;
        }

    private:
        bool owned = true;
        std::atomic<uint32_t> refs { 1 };
        std::mutex mu;
        std::map<std::string, int64_t> ints;
        std::map<std::string, double> floats;
        std::map<std::string, std::u16string> strings;
        std::map<std::string, std::vector<uint8_t>> binaries;
    };

    class HostMessage final : public IMessage
    {
    public:
        HostMessage() : attrs (false) {}

        TResult TQ_VST3_CALL queryInterface (const TUID iid, void** obj) override
        {
            if (iidEqual (iid, kIidFUnknown) || iidEqual (iid, kIidIMessage))
            {
                addRef();
                *obj = this;
                return kResultOk;
            }
            *obj = nullptr;
            return kNoInterface;
        }
        uint32_t TQ_VST3_CALL addRef() override { return ++refs; }
        uint32_t TQ_VST3_CALL release() override
        {
            const uint32_t r = --refs;
            if (r == 0) delete this;
            return r;
        }

        const char* TQ_VST3_CALL getMessageID() override { return msgId.c_str(); }
        void TQ_VST3_CALL setMessageID (const char* id) override { msgId = id ? id : ""; }
        IAttributeList* TQ_VST3_CALL getAttributes() override { return &attrs; }

    private:
        std::atomic<uint32_t> refs { 1 };
        std::string msgId;
        HostAttributeList attrs;
    };

    class HostPlugInterfaceSupport final : public IPlugInterfaceSupport
    {
    public:
        TResult TQ_VST3_CALL queryInterface (const TUID iid, void** obj) override
        {
            if (iidEqual (iid, kIidFUnknown) || iidEqual (iid, kIidIPlugIfSupport))
            {
                addRef();
                *obj = this;
                return kResultOk;
            }
            *obj = nullptr;
            return kNoInterface;
        }
        uint32_t TQ_VST3_CALL addRef() override  { return ++refs; }
        uint32_t TQ_VST3_CALL release() override { return --refs; }

        TResult TQ_VST3_CALL isPlugInterfaceSupported (const TUID iid) override
        {
            if (iidEqual (iid, kIidIComponent) || iidEqual (iid, kIidIAudioProcessor)
                || iidEqual (iid, kIidIEditController) || iidEqual (iid, kIidIConnectionPoint))
                return kResultOk;
            return kResultFalse;
        }

    private:
        std::atomic<uint32_t> refs { 1 };
    };

    class HostApplication final : public IHostApplication
    {
    public:
        TResult TQ_VST3_CALL queryInterface (const TUID iid, void** obj) override
        {
            if (iidEqual (iid, kIidFUnknown) || iidEqual (iid, kIidIHostApp))
            {
                addRef();
                *obj = this;
                return kResultOk;
            }
            if (iidEqual (iid, kIidIPlugIfSupport))
            {
                ifSupport.addRef();
                *obj = static_cast<IPlugInterfaceSupport*> (&ifSupport);
                return kResultOk;
            }
            *obj = nullptr;
            return kNoInterface;
        }
        uint32_t TQ_VST3_CALL addRef() override  { return ++refs; }
        uint32_t TQ_VST3_CALL release() override { return --refs; }

        TResult TQ_VST3_CALL getName (char16_t name[128]) override
        {
            const char* s = "Torqwave";
            size_t i = 0;
            for (; s[i] != '\0' && i < 127; ++i) name[i] = static_cast<char16_t> (s[i]);
            name[i] = 0;
            return kResultOk;
        }
        TResult TQ_VST3_CALL createInstance (TUID cid, TUID iid, void** obj) override
        {
            if (! obj) return kInvalidArgument;
            *obj = nullptr;
            if (iidEqual (cid, kIidIMessage) || iidEqual (iid, kIidIMessage))
            {
                auto* m = new HostMessage();
                if (iidEqual (iid, kIidFUnknown) || iidEqual (iid, kIidIMessage))
                {
                    *obj = m;
                    return kResultOk;
                }
                m->release();
                return kNoInterface;
            }
            if (iidEqual (cid, kIidIAttributeList) || iidEqual (iid, kIidIAttributeList))
            {
                auto* a = new HostAttributeList (true);
                if (iidEqual (iid, kIidFUnknown) || iidEqual (iid, kIidIAttributeList))
                {
                    *obj = a;
                    return kResultOk;
                }
                a->release();
                return kNoInterface;
            }
            return kNoInterface;
        }

    private:
        std::atomic<uint32_t> refs { 1 };
        HostPlugInterfaceSupport ifSupport;
    };

    class HostParamValueQueue final : public IParamValueQueue
    {
    public:
        ParamID paramId = 0;
        struct Point { int32_t offset; ParamValue value; };
        std::vector<Point> points;

        TResult TQ_VST3_CALL queryInterface (const TUID iid, void** obj) override
        {
            if (iidEqual (iid, kIidFUnknown) || iidEqual (iid, kIidIParamValueQueue))
            {
                addRef();
                *obj = this;
                return kResultOk;
            }
            *obj = nullptr;
            return kNoInterface;
        }
        uint32_t TQ_VST3_CALL addRef() override  { return ++refs; }
        uint32_t TQ_VST3_CALL release() override { return --refs; }

        ParamID TQ_VST3_CALL getParameterId() override { return paramId; }
        int32_t TQ_VST3_CALL getPointCount() override  { return static_cast<int32_t> (points.size()); }
        TResult TQ_VST3_CALL getPoint (int32_t index, int32_t& sampleOffset, ParamValue& value) override
        {
            if (index < 0 || static_cast<size_t> (index) >= points.size()) return -1;
            sampleOffset = points[static_cast<size_t> (index)].offset;
            value        = points[static_cast<size_t> (index)].value;
            return kResultOk;
        }
        TResult TQ_VST3_CALL addPoint (int32_t sampleOffset, ParamValue value, int32_t& index) override
        {
            index = static_cast<int32_t> (points.size());
            points.push_back ({ sampleOffset, value });
            return kResultOk;
        }

    private:
        std::atomic<uint32_t> refs { 1 };
    };

    class HostParameterChanges final : public IParameterChanges
    {
    public:
        void clear() { queues.clear(); }

        void setParamChange (ParamID id, ParamValue value, int32_t offset = 0)
        {
            int32_t idx = 0;
            if (auto* q = addParameterData (id, idx))
            {
                int32_t ptIdx = 0;
                q->addPoint (offset, value, ptIdx);
            }
        }

        TResult TQ_VST3_CALL queryInterface (const TUID iid, void** obj) override
        {
            if (iidEqual (iid, kIidFUnknown) || iidEqual (iid, kIidIParameterChanges))
            {
                addRef();
                *obj = this;
                return kResultOk;
            }
            *obj = nullptr;
            return kNoInterface;
        }
        uint32_t TQ_VST3_CALL addRef() override  { return ++refs; }
        uint32_t TQ_VST3_CALL release() override { return --refs; }

        int32_t TQ_VST3_CALL getParameterCount() override { return static_cast<int32_t> (queues.size()); }
        IParamValueQueue* TQ_VST3_CALL getParameterData (int32_t index) override
        {
            if (index < 0 || static_cast<size_t> (index) >= queues.size()) return nullptr;
            return queues[static_cast<size_t> (index)].get();
        }
        IParamValueQueue* TQ_VST3_CALL addParameterData (const ParamID& id, int32_t& index) override
        {
            for (size_t i = 0; i < queues.size(); ++i)
            {
                if (queues[i]->paramId == id)
                {
                    index = static_cast<int32_t> (i);
                    return queues[i].get();
                }
            }
            index = static_cast<int32_t> (queues.size());
            auto q = std::make_unique<HostParamValueQueue>();
            q->paramId = id;
            auto* raw = q.get();
            queues.push_back (std::move (q));
            return raw;
        }

    private:
        std::vector<std::unique_ptr<HostParamValueQueue>> queues;
        std::atomic<uint32_t> refs { 1 };
    };

    class HostEventList final : public IEventList
    {
    public:
        std::vector<VstEvent> events;

        void clear() { events.clear(); }

        TResult TQ_VST3_CALL queryInterface (const TUID iid, void** obj) override
        {
            if (iidEqual (iid, kIidFUnknown) || iidEqual (iid, kIidIEventList))
            {
                addRef();
                *obj = this;
                return kResultOk;
            }
            *obj = nullptr;
            return kNoInterface;
        }
        uint32_t TQ_VST3_CALL addRef() override  { return ++refs; }
        uint32_t TQ_VST3_CALL release() override { return --refs; }

        int32_t TQ_VST3_CALL getEventCount() override { return static_cast<int32_t> (events.size()); }
        TResult TQ_VST3_CALL getEvent (int32_t index, VstEvent& e) override
        {
            if (index < 0 || static_cast<size_t> (index) >= events.size()) return -1;
            e = events[static_cast<size_t> (index)];
            return kResultOk;
        }
        TResult TQ_VST3_CALL addEvent (VstEvent& e) override
        {
            events.push_back (e);
            return kResultOk;
        }

    private:
        std::atomic<uint32_t> refs { 1 };
    };

    class MemoryBStream final : public IBStream
    {
    public:
        std::vector<uint8_t> data;
        int64_t pos = 0;

        TResult TQ_VST3_CALL queryInterface (const TUID iid, void** obj) override
        {
            if (iidEqual (iid, kIidFUnknown) || iidEqual (iid, kIidIBStream))
            {
                addRef();
                *obj = this;
                return kResultOk;
            }
            *obj = nullptr;
            return kNoInterface;
        }
        uint32_t TQ_VST3_CALL addRef() override  { return ++refs; }
        uint32_t TQ_VST3_CALL release() override { return --refs; }

        TResult TQ_VST3_CALL read (void* buffer, int32_t numBytes, int32_t* numBytesRead) override
        {
            const int64_t avail = max (static_cast<int64_t> (0), static_cast<int64_t> (data.size()) - pos);
            const int32_t n = static_cast<int32_t> (min (static_cast<int64_t> (max (0, numBytes)), avail));
            if (n > 0 && buffer)
                std::memcpy (buffer, data.data() + pos, static_cast<size_t> (n));
            pos += n;
            if (numBytesRead) *numBytesRead = n;
            return kResultOk;
        }

        TResult TQ_VST3_CALL write (void* buffer, int32_t numBytes, int32_t* numBytesWritten) override
        {
            if (numBytes <= 0 || ! buffer)
            {
                if (numBytesWritten) *numBytesWritten = 0;
                return kResultOk;
            }
            const size_t endPos = static_cast<size_t> (pos) + static_cast<size_t> (numBytes);
            if (endPos > data.size())
                data.resize (endPos);
            std::memcpy (data.data() + pos, buffer, static_cast<size_t> (numBytes));
            pos = static_cast<int64_t> (endPos);
            if (numBytesWritten) *numBytesWritten = numBytes;
            return kResultOk;
        }

        TResult TQ_VST3_CALL seek (int64_t offset, int32_t mode, int64_t* result) override
        {
            int64_t target = pos;
            if (mode == 0) target = offset;
            else if (mode == 1) target = pos + offset;
            else if (mode == 2) target = static_cast<int64_t> (data.size()) + offset;
            pos = clamp (static_cast<int64_t> (0), static_cast<int64_t> (data.size()), target);
            if (result) *result = pos;
            return kResultOk;
        }

        TResult TQ_VST3_CALL tell (int64_t* outPos) override
        {
            if (outPos) *outPos = pos;
            return kResultOk;
        }

    private:
        std::atomic<uint32_t> refs { 1 };
    };

    using GetFactoryFn = IPluginFactory* (TQ_VST3_CALL*)();

    struct LoadedVst3Module
    {
       #if defined(__APPLE__)
        CFBundleRef cfBundle = nullptr;
       #endif
        bool exited = false;
        void* handle = nullptr;
        GetFactoryFn getFactory = nullptr;

        bool load (const std::filesystem::path& bundlePath)
        {
           #if defined(__APPLE__)
            const std::string pStr = bundlePath.string();
            CFURLRef url = CFURLCreateFromFileSystemRepresentation (
                kCFAllocatorDefault, reinterpret_cast<const UInt8*> (pStr.data()),
                static_cast<CFIndex> (pStr.size()), true);
            if (! url) return false;
            cfBundle = CFBundleCreate (kCFAllocatorDefault, url);
            CFRelease (url);
            if (! cfBundle) return false;
            if (! CFBundleLoadExecutable (cfBundle))
            {
                CFRelease (cfBundle);
                cfBundle = nullptr;
                return false;
            }
            using BundleEntryFn = bool (*)(CFBundleRef);
            if (auto entry = reinterpret_cast<BundleEntryFn> (CFBundleGetFunctionPointerForName (cfBundle, CFSTR ("bundleEntry"))))
                entry (cfBundle);
            getFactory = reinterpret_cast<GetFactoryFn> (CFBundleGetFunctionPointerForName (cfBundle, CFSTR ("GetPluginFactory")));
            return getFactory != nullptr;
           #elif defined(_WIN32)
            std::filesystem::path dll = bundlePath;
            if (std::filesystem::is_directory (bundlePath))
            {
                const char* archDirs[] = {
                   #if defined(_M_ARM64) || defined(__aarch64__)
                    "Contents/arm64-win", "Contents/x86_64-win"
                   #else
                    "Contents/x86_64-win", "Contents/arm64-win"
                   #endif
                };
                bool foundDll = false;
                for (const char* sub : archDirs)
                {
                    const auto dir = bundlePath / sub;
                    if (! std::filesystem::exists (dir)) continue;
                    const auto exact = dir / bundlePath.filename();
                    if (std::filesystem::exists (exact)) { dll = exact; foundDll = true; break; }
                    for (const auto& e : std::filesystem::directory_iterator (dir))
                    {
                        if (e.is_regular_file() && (e.path().extension() == ".vst3" || e.path().extension() == ".dll"))
                        {
                            dll = e.path();
                            foundDll = true;
                            break;
                        }
                    }
                    if (foundDll) break;
                }
            }
            handle = LoadLibraryA (dll.string().c_str());
            if (! handle) return false;
            using InitDllFn = bool (*)();
            if (auto initFn = reinterpret_cast<InitDllFn> (GetProcAddress (static_cast<HMODULE> (handle), "InitDll")))
                initFn();
            getFactory = reinterpret_cast<GetFactoryFn> (GetProcAddress (static_cast<HMODULE> (handle), "GetPluginFactory"));
            return getFactory != nullptr;
           #else
            std::filesystem::path so = bundlePath;
            if (std::filesystem::is_directory (bundlePath))
            {
                const char* archDirs[] = {
                   #if defined(__aarch64__)
                    "Contents/aarch64-linux", "Contents/x86_64-linux"
                   #else
                    "Contents/x86_64-linux", "Contents/aarch64-linux"
                   #endif
                };
                for (const char* sub : archDirs)
                {
                    const auto dir = bundlePath / sub;
                    if (! std::filesystem::exists (dir)) continue;
                    for (const auto& e : std::filesystem::directory_iterator (dir))
                        if (e.path().extension() == ".so") { so = e.path(); break; }
                    if (so != bundlePath) break;
                }
            }
            handle = dlopen (so.string().c_str(), RTLD_LOCAL | RTLD_NOW);
            if (! handle) return false;
            using ModuleEntryFn = bool (*)(void*);
            if (auto entryFn = reinterpret_cast<ModuleEntryFn> (dlsym (handle, "ModuleEntry")))
                entryFn (handle);
            getFactory = reinterpret_cast<GetFactoryFn> (dlsym (handle, "GetPluginFactory"));
            return getFactory != nullptr;
           #endif
        }

        void callExitOnce()
        {
           #if defined(__APPLE__)
            if (cfBundle && ! exited)
            {
                exited = true;
                using BundleExitFn = bool (*)();
                if (auto exitFn = reinterpret_cast<BundleExitFn> (CFBundleGetFunctionPointerForName (cfBundle, CFSTR ("bundleExit"))))
                    exitFn();
            }
           #elif defined(_WIN32)
            if (handle && ! exited)
            {
                exited = true;
                using ExitDllFn = bool (*)();
                if (auto exitFn = reinterpret_cast<ExitDllFn> (GetProcAddress (static_cast<HMODULE> (handle), "ExitDll")))
                    exitFn();
            }
           #else
            if (handle && ! exited)
            {
                exited = true;
                using ModuleExitFn = bool (*)();
                if (auto exitFn = reinterpret_cast<ModuleExitFn> (dlsym (handle, "ModuleExit")))
                    exitFn();
            }
           #endif
        }

        ~LoadedVst3Module()
        {
           #if defined(__APPLE__)
            callExitOnce();
            if (cfBundle)
            {
                CFRelease (cfBundle);
                cfBundle = nullptr;
            }
           #elif defined(_WIN32)
            callExitOnce();
            if (handle) FreeLibrary (static_cast<HMODULE> (handle));
           #else
            callExitOnce();
            if (handle) dlclose (handle);
           #endif
        }
    };

    struct Vst3ModuleRegistry
    {
        std::mutex mutex;
        std::map<std::string, std::shared_ptr<LoadedVst3Module>> cache;
        std::vector<std::shared_ptr<LoadedVst3Module>> loadOrder;
    };

    Vst3ModuleRegistry& vst3ModuleRegistry()
    {
        static auto& reg = *new Vst3ModuleRegistry();
        return reg;
    }

    // Keep loaded VST3 modules cached per canonical path so bundleEntry/bundleExit are not
    // bounced between scanVst3Bundle and instantiateVst3Plugin in the same process.
    // Call tq::shutdownVst3Modules() cleanly before process exit (while NSApp / main thread
    // are still alive) so Qt/NI VST3 singletons run bundleExit() before __cxa_finalize_ranges.
    std::shared_ptr<LoadedVst3Module> acquireVst3Module (const std::filesystem::path& bundlePath)
    {
        auto& reg = vst3ModuleRegistry();

        std::error_code ec;
        const auto canonical = std::filesystem::weakly_canonical (bundlePath, ec);
        const std::string key = (ec ? bundlePath : canonical).string();

        std::lock_guard<std::mutex> lock (reg.mutex);
        if (auto it = reg.cache.find (key); it != reg.cache.end() && it->second && it->second->getFactory)
            return it->second;

        auto mod = std::make_shared<LoadedVst3Module>();
        if (! mod->load (bundlePath))
            return nullptr;
        reg.cache[key] = mod;
        reg.loadOrder.push_back (mod);
        return mod;
    }

    uint64_t speakerArrangementForChannels (int ch) noexcept
    {
        switch (ch)
        {
            case 0: return 0ull;
            case 1: return 1ull << 19; // kSpeakerM (mono)
            case 2: return 0x3ull;     // kSpeakerL | kSpeakerR (stereo)
            default:
                return (ch >= 64) ? ~0ull : ((1ull << ch) - 1ull);
        }
    }

    class Vst3PluginProcessor;

    class HostComponentHandler final : public IComponentHandler
    {
    public:
        Vst3PluginProcessor* owner = nullptr;

        TResult TQ_VST3_CALL queryInterface (const TUID iid, void** obj) override
        {
            if (iidEqual (iid, kIidFUnknown) || iidEqual (iid, kIidIComponentHandler))
            {
                addRef();
                *obj = this;
                return kResultOk;
            }
            *obj = nullptr;
            return kNoInterface;
        }
        uint32_t TQ_VST3_CALL addRef() override  { return ++refs; }
        uint32_t TQ_VST3_CALL release() override { return --refs; }

        TResult TQ_VST3_CALL beginEdit (ParamID id) override;
        TResult TQ_VST3_CALL performEdit (ParamID id, ParamValue valueNormalized) override;
        TResult TQ_VST3_CALL endEdit (ParamID id) override;
        TResult TQ_VST3_CALL restartComponent (int32_t flags) override;

    private:
        std::atomic<uint32_t> refs { 1 };
    };

    class HostPlugFrame final : public IPlugFrame
    {
    public:
        std::function<void (int, int)> onResize;

        TResult TQ_VST3_CALL queryInterface (const TUID iid, void** obj) override
        {
            if (iidEqual (iid, kIidFUnknown) || iidEqual (iid, kIidIPlugFrame))
            {
                addRef();
                *obj = this;
                return kResultOk;
            }
            *obj = nullptr;
            return kNoInterface;
        }
        uint32_t TQ_VST3_CALL addRef() override  { return ++refs; }
        uint32_t TQ_VST3_CALL release() override { return --refs; }

        TResult TQ_VST3_CALL resizeView (IPlugView* view, ViewRect* newSize) override
        {
            if (! newSize) return kInvalidArgument;
            const int w = max (100, newSize->right - newSize->left);
            const int h = max (80, newSize->bottom - newSize->top);
            if (view) view->onSize (newSize);
            if (onResize) onResize (w, h);
            return kResultOk;
        }

    private:
        std::atomic<uint32_t> refs { 1 };
    };

    class Vst3Parameter final : public AudioParameter
    {
    public:
        Vst3Parameter (Vst3PluginProcessor* host, ParamID pid, std::string title, float defNorm)
            : AudioParameter (std::to_string (pid), std::move (title), 0.0f, 1.0f, clamp (0.0f, 1.0f, defNorm)),
              owner (host), paramId (pid) {}

        void setNormalized (float norm) noexcept override;
        void setNormalizedFromHost (float norm) noexcept { AudioParameter::setNormalized (norm); }
        std::string formatValue (float norm) const override;
        [[nodiscard]] ParamID vstParamId() const noexcept { return paramId; }

    private:
        Vst3PluginProcessor* owner = nullptr;
        ParamID paramId = 0;
    };

    class Vst3PluginProcessor final : public AudioProcessor
    {
    public:
        struct BusState
        {
            int channels = 0;
            bool active = false;
            std::vector<std::vector<float>> storage;
            std::vector<float*> ptrs;
        };

        Vst3PluginInfo info;
        std::shared_ptr<LoadedVst3Module> module;
        HostApplication hostApp;
        HostComponentHandler componentHandler;
        HostPlugFrame plugFrame;
        IComponent* component = nullptr;
        IAudioProcessor* processor = nullptr;
        IEditController* controller = nullptr;
        IMidiMapping* midiMapping = nullptr;
        IConnectionPoint* compConn = nullptr;
        IConnectionPoint* ctrlConn = nullptr;
        IPlugView* activeView = nullptr;
        bool activeViewAttached = false;
        bool controllerIsComponent = false;
        bool active = false;
        bool processing = false;
        bool hasEventIn = false;
        bool hasEventOut = false;
        int inCh = 2;
        int outCh = 2;
        double currentSampleRate = 48000.0;
        int64_t continuousSamples = 0;
        std::vector<BusState> inBuses;
        std::vector<BusState> outBuses;
        std::vector<AudioBusBuffers> inBusViews;
        std::vector<AudioBusBuffers> outBusViews;

        std::mutex pendingParamMutex;
        std::vector<std::pair<ParamID, ParamValue>> pendingParams;
        HostParameterChanges inputParamChanges;
        HostParameterChanges outputParamChanges;
        HostEventList inputEvents;
        HostEventList outputEvents;

        ~Vst3PluginProcessor() override
        {
            plugFrame.onResize = nullptr;
            if (activeView)
            {
                if (activeViewAttached)
                    activeView->removed();
                activeView->setFrame (nullptr);
                activeView->release();
                activeView = nullptr;
                activeViewAttached = false;
            }
            releaseResources();
            if (midiMapping) { midiMapping->release(); midiMapping = nullptr; }
            if (compConn && ctrlConn && compConn != ctrlConn)
            {
                compConn->disconnect (ctrlConn);
                ctrlConn->disconnect (compConn);
            }
            if (ctrlConn) { ctrlConn->release(); ctrlConn = nullptr; }
            if (compConn) { compConn->release(); compConn = nullptr; }
            if (controller)
            {
                controller->setComponentHandler (nullptr);
                if (! controllerIsComponent)
                    controller->terminate();
                controller->release();
                controller = nullptr;
            }
            if (processor) { processor->release(); processor = nullptr; }
            if (component) { component->terminate(); component->release(); component = nullptr; }
        }

        void enqueueParamChange (ParamID pid, ParamValue normVal, bool updateController)
        {
            {
                std::lock_guard<std::mutex> lock (pendingParamMutex);
                pendingParams.emplace_back (pid, normVal);
            }
            if (updateController && controller)
                controller->setParamNormalized (pid, normVal);
        }

        void loadParameters()
        {
            if (! controller) return;
            const int32_t count = controller->getParameterCount();
            for (int32_t i = 0; i < count; ++i)
            {
                ParameterInfo pi {};
                if (controller->getParameterInfo (i, pi) != kResultOk)
                    continue;
                std::string title = utf16ToUtf8 (pi.title, 128);
                if (title.empty()) title = "Param " + std::to_string (pi.id);
                const float cur = static_cast<float> (controller->getParamNormalized (pi.id));
                auto p = std::make_unique<Vst3Parameter> (this, pi.id, std::move (title),
                                                          static_cast<float> (pi.defaultNormalizedValue));
                p->setNormalizedFromHost (cur);
                addParameter (std::move (p));
            }
        }

        std::string getName() const override { return info.name; }
        int getNumInputChannels() const noexcept override  { return inCh; }
        int getNumOutputChannels() const noexcept override { return outCh; }
        int getSidechainInputChannels() const noexcept override { return inBuses.size() > 1 ? inBuses[1].channels : 0; }
        bool acceptsMidi() const noexcept override         { return hasEventIn; }
        bool producesMidi() const noexcept override        { return hasEventOut; }
        bool isMidiEffect() const noexcept override        { return hasEventIn && hasEventOut && inCh == 0 && outCh == 0; }

        int findParamIndex (ParamID pid) const noexcept
        {
            for (size_t i = 0; i < params.size(); ++i)
                if (auto* vp = dynamic_cast<Vst3Parameter*> (params[i].get()); vp && vp->vstParamId() == pid)
                    return static_cast<int> (i);
            return -1;
        }

        void handlePluginBeginEdit (ParamID pid)
        {
            const int idx = findParamIndex (pid);
            if (idx >= 0 && onParameterGestureChanged)
                onParameterGestureChanged (idx, true);
        }

        void handlePluginPerformEdit (ParamID pid, ParamValue valueNormalized)
        {
            enqueueParamChange (pid, valueNormalized, false);
            const int idx = findParamIndex (pid);
            if (idx >= 0)
            {
                const float norm = clamp (0.0f, 1.0f, static_cast<float> (valueNormalized));
                if (auto* vp = dynamic_cast<Vst3Parameter*> (params[static_cast<size_t> (idx)].get()))
                    vp->setNormalizedFromHost (norm);
                if (onParameterValueChanged)
                    onParameterValueChanged (idx, norm);
            }
        }

        void handlePluginEndEdit (ParamID pid)
        {
            const int idx = findParamIndex (pid);
            if (idx >= 0 && onParameterGestureChanged)
                onParameterGestureChanged (idx, false);
        }

        void handleRestartComponent (int32_t flags)
        {
            // kLatencyChanged = 1 << 3, kParamValuesChanged = 1 << 1
            if ((flags & (1 << 3)) != 0 && processor != nullptr)
            {
                const int newLat = static_cast<int> (processor->getLatencySamples());
                setLatencySamples (newLat);
                if (onLatencyChanged) onLatencyChanged (newLat);
            }
            if ((flags & (1 << 1)) != 0 && controller != nullptr)
            {
                for (size_t i = 0; i < params.size(); ++i)
                {
                    if (auto* vp = dynamic_cast<Vst3Parameter*> (params[i].get()))
                    {
                        const float norm = clamp (0.0f, 1.0f, static_cast<float> (controller->getParamNormalized (vp->vstParamId())));
                        vp->setNormalizedFromHost (norm);
                        if (onParameterValueChanged)
                            onParameterValueChanged (static_cast<int> (i), norm);
                    }
                }
            }
        }

        bool hasNativeEditor() const noexcept override { return controller != nullptr; }
        bool needsWindowBeforeAttach() const noexcept override { return true; }

        void* createNativeEditorView (void* parentNativeView, int& widthOut, int& heightOut) override
        {
            if (! controller || ! parentNativeView) return nullptr;
            destroyNativeEditorView (nullptr);

            IPlugView* view = controller->createView ("editor");
            if (! view) return nullptr;

           #if defined(__APPLE__)
            constexpr const char* kPlatformType = "NSView";
           #elif defined(_WIN32)
            constexpr const char* kPlatformType = "HWND";
           #else
            constexpr const char* kPlatformType = "X11EmbedWindowID";
           #endif

            if (view->isPlatformTypeSupported (kPlatformType) != kResultOk)
            {
                view->release();
                return nullptr;
            }

            view->setFrame (&plugFrame);

            ViewRect vr {};
            if (view->getSize (&vr) == kResultOk)
            {
                const int w = vr.right - vr.left;
                const int h = vr.bottom - vr.top;
                if (w >= 100 && h >= 80)
                {
                    widthOut  = w;
                    heightOut = h;
                }
            }

            activeView = view;
            activeViewAttached = false;
            return parentNativeView;
        }

        bool attachNativeEditorViewToWindow (void* parentNativeView, int& widthOut, int& heightOut) override
        {
            if (! activeView || ! parentNativeView) return false;
            if (activeViewAttached) return true;

           #if defined(__APPLE__)
            constexpr const char* kPlatformType = "NSView";
           #elif defined(_WIN32)
            constexpr const char* kPlatformType = "HWND";
           #else
            constexpr const char* kPlatformType = "X11EmbedWindowID";
           #endif

            if (activeView->attached (parentNativeView, kPlatformType) != kResultOk)
            {
                activeView->setFrame (nullptr);
                activeView->release();
                activeView = nullptr;
                activeViewAttached = false;
                return false;
            }

            activeViewAttached = true;

            // Re-query view size after attached() for plug-ins that compute layout on attach.
            ViewRect vrAfter {};
            if (activeView->getSize (&vrAfter) == kResultOk)
            {
                const int aw = vrAfter.right - vrAfter.left;
                const int ah = vrAfter.bottom - vrAfter.top;
                if (aw >= 100 && ah >= 80)
                {
                    widthOut  = aw;
                    heightOut = ah;
                }
            }
            return true;
        }

        void resizeNativeEditorView (int width, int height) override
        {
            if (! activeView || ! activeViewAttached || width <= 0 || height <= 0) return;
            if (activeView->canResize() != kResultOk) return;
            ViewRect vr { 0, 0, width, height };
            activeView->checkSizeConstraint (&vr);
            activeView->onSize (&vr);
        }

        void setNativeEditorResizeCallback (std::function<void (int, int)> cb) override
        {
            plugFrame.onResize = std::move (cb);
        }

        void destroyNativeEditorView (void*) override
        {
            plugFrame.onResize = nullptr;
            if (activeView)
            {
                if (activeViewAttached)
                    activeView->removed();
                activeView->setFrame (nullptr);
                activeView->release();
                activeView = nullptr;
                activeViewAttached = false;
            }
        }

        void allocateBusScratch (int numSamples)
        {
            const size_t n = static_cast<size_t> (max (64, numSamples));
            auto prep = [n] (std::vector<BusState>& buses, std::vector<AudioBusBuffers>& views)
            {
                views.resize (buses.size());
                for (size_t i = 0; i < buses.size(); ++i)
                {
                    auto& b = buses[i];
                    const int ch = max (0, b.channels);
                    b.storage.resize (static_cast<size_t> (ch));
                    b.ptrs.resize (static_cast<size_t> (ch));
                    for (int c = 0; c < ch; ++c)
                    {
                        if (b.storage[static_cast<size_t> (c)].size() < n)
                            b.storage[static_cast<size_t> (c)].assign (n, 0.0f);
                        b.ptrs[static_cast<size_t> (c)] = b.storage[static_cast<size_t> (c)].data();
                    }
                    views[i].numChannels = ch;
                    views[i].silenceFlags = 0;
                    views[i].channelBuffers32 = ch > 0 ? b.ptrs.data() : nullptr;
                }
            };
            prep (inBuses, inBusViews);
            prep (outBuses, outBusViews);
        }

        void queryAudioBuses()
        {
            inBuses.clear();
            outBuses.clear();
            if (! component) return;

            const int32_t nIn  = max (0, component->getBusCount (0, 0));
            const int32_t nOut = max (0, component->getBusCount (0, 1));
            inBuses.resize (static_cast<size_t> (nIn));
            outBuses.resize (static_cast<size_t> (nOut));

            for (int32_t i = 0; i < nIn; ++i)
            {
                BusInfo bi {};
                if (component->getBusInfo (0, 0, i, bi) == kResultOk)
                {
                    inBuses[static_cast<size_t> (i)].channels = clamp (0, 64, bi.channelCount);
                    inBuses[static_cast<size_t> (i)].active   = (i == 0) || ((bi.flags & 1u) != 0);
                }
                else
                {
                    inBuses[static_cast<size_t> (i)].channels = (i == 0 ? 2 : 0);
                    inBuses[static_cast<size_t> (i)].active   = (i == 0);
                }
            }
            for (int32_t i = 0; i < nOut; ++i)
            {
                BusInfo bi {};
                if (component->getBusInfo (0, 1, i, bi) == kResultOk)
                {
                    outBuses[static_cast<size_t> (i)].channels = clamp (0, 64, bi.channelCount);
                    outBuses[static_cast<size_t> (i)].active   = (i == 0) || ((bi.flags & 1u) != 0);
                }
                else
                {
                    outBuses[static_cast<size_t> (i)].channels = (i == 0 ? 2 : 0);
                    outBuses[static_cast<size_t> (i)].active   = (i == 0);
                }
            }

            inCh  = ! inBuses.empty()  ? inBuses[0].channels  : 0;
            outCh = ! outBuses.empty() ? outBuses[0].channels : 0;
        }

        void prepareToPlay (double sampleRate, int maxBlockSize) override
        {
            if (! component || ! processor) return;
            releaseResources();

            currentSampleRate = sampleRate > 0.0 ? sampleRate : 48000.0;
            continuousSamples = 0;
            queryAudioBuses();

            std::vector<uint64_t> inArrs, outArrs;
            inArrs.reserve (inBuses.size());
            outArrs.reserve (outBuses.size());
            for (size_t i = 0; i < inBuses.size(); ++i)
            {
                const int wantCh = (i == 0 && inBuses[i].channels >= 2) ? 2 : inBuses[i].channels;
                inArrs.push_back (speakerArrangementForChannels (wantCh));
            }
            for (size_t i = 0; i < outBuses.size(); ++i)
            {
                const int wantCh = (i == 0 && outBuses[i].channels >= 2) ? 2 : outBuses[i].channels;
                outArrs.push_back (speakerArrangementForChannels (wantCh));
            }

            if (! inArrs.empty() || ! outArrs.empty())
            {
                if (processor->setBusArrangements (inArrs.empty() ? nullptr : inArrs.data(),
                                                   static_cast<int32_t> (inArrs.size()),
                                                   outArrs.empty() ? nullptr : outArrs.data(),
                                                   static_cast<int32_t> (outArrs.size())) == kResultOk)
                {
                    queryAudioBuses();
                }
            }

            ProcessSetup setup {};
            setup.processMode = 0;         // kRealtime
            setup.symbolicSampleSize = 0;  // kSample32
            setup.maxSamplesPerBlock = max (64, maxBlockSize);
            setup.sampleRate = currentSampleRate;
            processor->setupProcessing (setup);

            for (size_t i = 0; i < inBuses.size(); ++i)
                component->activateBus (0, 0, static_cast<int32_t> (i), (inBuses[i].active || i == 1) ? 1 : 0);
            for (size_t i = 0; i < outBuses.size(); ++i)
                component->activateBus (0, 1, static_cast<int32_t> (i), outBuses[i].active ? 1 : 0);
            const int32_t nEvIn = max (0, component->getBusCount (1, 0));
            for (int32_t i = 0; i < nEvIn; ++i)
                component->activateBus (1, 0, i, 1);
            const int32_t nEvOut = max (0, component->getBusCount (1, 1));
            for (int32_t i = 0; i < nEvOut; ++i)
                component->activateBus (1, 1, i, 1);

            allocateBusScratch (setup.maxSamplesPerBlock);

            component->setActive (1);
            active = true;
            processor->setProcessing (1);
            processing = true;

            setLatencySamples (static_cast<int> (processor->getLatencySamples()));
        }

        void releaseResources() override
        {
            if (processing && processor) { processor->setProcessing (0); processing = false; }
            if (active && component)     { component->setActive (0); active = false; }
        }

        void reset() override
        {
            if (! processor || ! active)
                return;

            if (processing)
                processor->setProcessing (0);

            processor->setProcessing (1);
            processing = true;

            for (auto& b : inBuses)
                for (auto& ch : b.storage)
                    std::fill (ch.begin(), ch.end(), 0.0f);

            for (auto& b : outBuses)
                for (auto& ch : b.storage)
                    std::fill (ch.begin(), ch.end(), 0.0f);
        }

        void processBlock (AudioBuffer<float>& audio, MidiBuffer& midi) override
        {
            if (! processor || ! active || audio.getNumSamples() <= 0)
                return;

            const int numSamples = audio.getNumSamples();
            bool needResize = (inBusViews.size() != inBuses.size() || outBusViews.size() != outBuses.size());
            if (! needResize)
            {
                for (const auto& b : inBuses)
                    if (! b.storage.empty() && static_cast<int> (b.storage[0].size()) < numSamples) { needResize = true; break; }
                for (const auto& b : outBuses)
                    if (! b.storage.empty() && static_cast<int> (b.storage[0].size()) < numSamples) { needResize = true; break; }
            }
            if (needResize)
                allocateBusScratch (numSamples);

            // Drain pending parameter changes into inputParamChanges (non-blocking on audio thread)
            inputParamChanges.clear();
            outputParamChanges.clear();
            {
                std::unique_lock<std::mutex> lock (pendingParamMutex, std::try_to_lock);
                if (lock.owns_lock())
                {
                    for (const auto& [pid, val] : pendingParams)
                        inputParamChanges.setParamChange (pid, val, 0);
                    pendingParams.clear();
                }
            }

            const double tempo = playHead.bpm > 0.0 ? playHead.bpm : 120.0;
            const double beatsPerSample = tempo / (60.0 * max (1.0, currentSampleRate));

            // Encode incoming MidiBuffer into VST3 IEventList
            inputEvents.clear();
            outputEvents.clear();
            for (const auto& ev : midi)
            {
                const auto& m = ev.message;
                if (m.isNoteOn())
                {
                    VstEvent ve {};
                    ve.busIndex = 0;
                    ve.sampleOffset = clamp (0, max (0, numSamples - 1), ev.samplePosition);
                    ve.ppqPosition = playHead.ppqPosition + static_cast<double> (ve.sampleOffset) * beatsPerSample;
                    ve.type = 0; // kNoteOnEvent
                    ve.noteOn.channel = static_cast<int16_t> (max (0, m.getChannel() - 1));
                    ve.noteOn.pitch = static_cast<int16_t> (m.getNoteNumber());
                    ve.noteOn.velocity = m.getFloatVelocity();
                    ve.noteOn.noteId = -1;
                    inputEvents.addEvent (ve);
                }
                else if (m.isNoteOff())
                {
                    VstEvent ve {};
                    ve.busIndex = 0;
                    ve.sampleOffset = clamp (0, max (0, numSamples - 1), ev.samplePosition);
                    ve.ppqPosition = playHead.ppqPosition + static_cast<double> (ve.sampleOffset) * beatsPerSample;
                    ve.type = 1; // kNoteOffEvent
                    ve.noteOff.channel = static_cast<int16_t> (max (0, m.getChannel() - 1));
                    ve.noteOff.pitch = static_cast<int16_t> (m.getNoteNumber());
                    ve.noteOff.velocity = m.getFloatVelocity();
                    ve.noteOff.noteId = -1;
                    inputEvents.addEvent (ve);
                }
                else if (m.isAftertouch())
                {
                    VstEvent ve {};
                    ve.busIndex = 0;
                    ve.sampleOffset = clamp (0, max (0, numSamples - 1), ev.samplePosition);
                    ve.ppqPosition = playHead.ppqPosition + static_cast<double> (ve.sampleOffset) * beatsPerSample;
                    ve.type = 2; // kPolyPressureEvent
                    ve.polyPressure.channel = static_cast<int16_t> (max (0, m.getChannel() - 1));
                    ve.polyPressure.pitch = static_cast<int16_t> (m.getNoteNumber());
                    ve.polyPressure.pressure = static_cast<float> (m.getRawData()[2]) / 127.0f;
                    ve.polyPressure.noteId = -1;
                    inputEvents.addEvent (ve);
                }
                else if (midiMapping != nullptr)
                {
                    const int16_t ch = static_cast<int16_t> (max (0, m.getChannel() - 1));
                    const int32_t off = clamp (0, max (0, numSamples - 1), ev.samplePosition);
                    ParamID pid = 0;
                    if (m.isController())
                    {
                        if (midiMapping->getMidiControllerAssignment (0, ch, static_cast<int16_t> (m.getControllerNumber()), pid) == kResultOk)
                            inputParamChanges.setParamChange (pid, static_cast<double> (m.getControllerValue()) / 127.0, off);
                    }
                    else if (m.isChannelPressure())
                    {
                        if (midiMapping->getMidiControllerAssignment (0, ch, 128, pid) == kResultOk)
                            inputParamChanges.setParamChange (pid, static_cast<double> (m.getRawData()[1]) / 127.0, off);
                    }
                    else if (m.isPitchWheel())
                    {
                        if (midiMapping->getMidiControllerAssignment (0, ch, 129, pid) == kResultOk)
                            inputParamChanges.setParamChange (pid, static_cast<double> (m.getPitchWheelValue()) / 16383.0, off);
                    }
                }
            }

            // Populate all input buses (main bus 0 from host audio, bus 1 from sidechain channels when supplied)
            const size_t bytes = static_cast<size_t> (numSamples) * sizeof (float);
            const int mainInCh = ! inBuses.empty() ? inBuses[0].channels : 0;
            for (size_t bi = 0; bi < inBuses.size(); ++bi)
            {
                auto& b = inBuses[bi];
                bool hasSignal = false;
                for (int c = 0; c < b.channels; ++c)
                {
                    float* dst = b.ptrs[static_cast<size_t> (c)];
                    if (bi == 0 && c < audio.getNumChannels())
                    {
                        std::memcpy (dst, audio.getReadPointer (c), bytes);
                        hasSignal = true;
                    }
                    else if (bi == 1 && (mainInCh + c) < audio.getNumChannels())
                    {
                        std::memcpy (dst, audio.getReadPointer (mainInCh + c), bytes);
                        hasSignal = true;
                    }
                    else
                    {
                        std::memset (dst, 0, bytes);
                    }
                }
                inBusViews[bi].silenceFlags = hasSignal ? 0ull : ((b.channels >= 64) ? ~0ull : ((1ull << b.channels) - 1ull));
            }
            for (size_t bi = 0; bi < outBuses.size(); ++bi)
            {
                auto& b = outBuses[bi];
                for (int c = 0; c < b.channels; ++c)
                    std::memset (b.ptrs[static_cast<size_t> (c)], 0, bytes);
                outBusViews[bi].silenceFlags = 0;
            }

            ProcessContext ctx {};
            // kPlaying (1<<1) | kProjectTimeMusicValid (1<<9) | kTempoValid (1<<10) | kTimeSigValid (1<<13) | kContTimeValid (1<<17)
            ctx.state = (playHead.isPlaying ? 1u << 1 : 0u) | (1u << 9) | (1u << 10) | (1u << 13) | (1u << 17);
            if (playHead.hasBarPosition)
            {
                ctx.state |= (1u << 11); // kBarPositionValid
                ctx.barPositionMusic = playHead.barPositionMusic;
            }
            if (playHead.hasCyclePoints)
            {
                ctx.state |= (1u << 12); // kCycleValid
                if (playHead.isLooping)
                    ctx.state |= (1u << 2); // kCycleActive
                ctx.cycleStartMusic = playHead.cycleStartMusic;
                ctx.cycleEndMusic = playHead.cycleEndMusic;
            }
            ctx.sampleRate = currentSampleRate;
            ctx.projectTimeSamples = playHead.samplePosition;
            ctx.continousTimeSamples = continuousSamples;
            ctx.projectTimeMusic = playHead.ppqPosition;
            ctx.tempo = tempo;
            ctx.timeSigNumerator = max (1, playHead.timeSigNumerator);
            ctx.timeSigDenominator = max (1, playHead.timeSigDenominator);

            ProcessData pd {};
            pd.processMode = 0;
            pd.symbolicSampleSize = 0;
            pd.numSamples = numSamples;
            pd.numInputs  = static_cast<int32_t> (inBusViews.size());
            pd.numOutputs = static_cast<int32_t> (outBusViews.size());
            pd.inputs  = inBusViews.empty()  ? nullptr : inBusViews.data();
            pd.outputs = outBusViews.empty() ? nullptr : outBusViews.data();
            pd.inputParameterChanges  = &inputParamChanges;
            pd.outputParameterChanges = &outputParamChanges;
            pd.inputEvents  = &inputEvents;
            pd.outputEvents = &outputEvents;
            pd.processContext = &ctx;

            processor->process (pd);

            // Copy main output bus 0 back to host audio buffer
            if (! outBuses.empty())
            {
                const auto& mainOut = outBuses[0];
                const int copyCh = min (mainOut.channels, audio.getNumChannels());
                for (int c = 0; c < copyCh; ++c)
                    std::memcpy (audio.getWritePointer (c), mainOut.ptrs[static_cast<size_t> (c)], bytes);
            }

            // Propagate output parameter changes back to parameter objects
            const int32_t nOutParams = outputParamChanges.getParameterCount();
            for (int32_t qi = 0; qi < nOutParams; ++qi)
            {
                auto* q = outputParamChanges.getParameterData (qi);
                if (! q) continue;
                const int32_t nPts = q->getPointCount();
                if (nPts <= 0) continue;
                int32_t sOff = 0;
                ParamValue lastVal = 0.0;
                if (q->getPoint (nPts - 1, sOff, lastVal) != kResultOk) continue;
                const int idx = findParamIndex (q->getParameterId());
                if (idx >= 0)
                {
                    const float norm = clamp (0.0f, 1.0f, static_cast<float> (lastVal));
                    if (auto* vp = dynamic_cast<Vst3Parameter*> (params[static_cast<size_t> (idx)].get()))
                        vp->setNormalizedFromHost (norm);
                }
            }

            // Convert VST3 output events back into MidiBuffer
            if (hasEventOut && ! outputEvents.events.empty())
            {
                midi.clear();
                for (const auto& ve : outputEvents.events)
                {
                    const int pos = clamp (0, max (0, numSamples - 1), static_cast<int> (ve.sampleOffset));
                    if (ve.type == 0) // kNoteOnEvent
                        midi.addEvent (MidiMessage::noteOn (ve.noteOn.channel + 1, ve.noteOn.pitch, clamp (0.0f, 1.0f, ve.noteOn.velocity)), pos);
                    else if (ve.type == 1) // kNoteOffEvent
                        midi.addEvent (MidiMessage::noteOff (ve.noteOff.channel + 1, ve.noteOff.pitch, clamp (0.0f, 1.0f, ve.noteOff.velocity)), pos);
                    else if (ve.type == 2) // kPolyPressureEvent
                    {
                        const uint8_t raw[3] = { static_cast<uint8_t> (0xa0u | (ve.polyPressure.channel & 0x0f)),
                                                 static_cast<uint8_t> (ve.polyPressure.pitch & 0x7f),
                                                 static_cast<uint8_t> (clamp (0, 127, static_cast<int> (ve.polyPressure.pressure * 127.0f + 0.5f))) };
                        midi.addEvent (MidiMessage (raw, 3), pos);
                    }
                }
            }

            playHead.samplePosition += numSamples;
            continuousSamples += numSamples;
        }

        static std::string b64Encode (const std::vector<uint8_t>& in)
        {
            static constexpr char tbl[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
            std::string out;
            out.reserve (((in.size() + 2) / 3) * 4);
            size_t i = 0;
            while (i < in.size())
            {
                const uint32_t a = in[i++];
                const bool hasB = (i < in.size());
                const uint32_t b = hasB ? in[i++] : 0u;
                const bool hasC = (i < in.size());
                const uint32_t c = hasC ? in[i++] : 0u;
                const uint32_t v = (a << 16) | (b << 8) | c;
                out.push_back (tbl[(v >> 18) & 63u]);
                out.push_back (tbl[(v >> 12) & 63u]);
                out.push_back (hasB ? tbl[(v >> 6) & 63u] : '=');
                out.push_back (hasC ? tbl[v & 63u] : '=');
            }
            return out;
        }

        static std::vector<uint8_t> b64Decode (std::string_view in)
        {
            auto val = [] (unsigned char ch) -> int
            {
                if (ch >= 'A' && ch <= 'Z') return ch - 'A';
                if (ch >= 'a' && ch <= 'z') return ch - 'a' + 26;
                if (ch >= '0' && ch <= '9') return ch - '0' + 52;
                if (ch == '+') return 62;
                if (ch == '/') return 63;
                return -1;
            };
            std::vector<uint8_t> out;
            out.reserve ((in.size() * 3) / 4);
            uint32_t buf = 0;
            int bits = 0;
            for (unsigned char ch : in)
            {
                if (ch == '=') break;
                const int d = val (ch);
                if (d < 0) continue;
                buf = (buf << 6) | static_cast<uint32_t> (d);
                bits += 6;
                if (bits >= 8)
                {
                    bits -= 8;
                    out.push_back (static_cast<uint8_t> ((buf >> bits) & 0xffu));
                }
            }
            return out;
        }

        static bool extractXmlTagBytes (std::string_view xml, const char* tag, std::vector<uint8_t>& out)
        {
            const std::string open = std::string ("<") + tag + ">";
            const std::string close = std::string ("</") + tag + ">";
            const size_t p0 = xml.find (open);
            if (p0 == std::string_view::npos) return false;
            const size_t p1 = xml.find (close, p0 + open.size());
            if (p1 == std::string_view::npos) return false;
            out = b64Decode (xml.substr (p0 + open.size(), p1 - (p0 + open.size())));
            return true;
        }

        static bool parseVstPreset (std::span<const uint8_t> blob, std::vector<uint8_t>& compOut, std::vector<uint8_t>& ctrlOut)
        {
            // Steinberg .vstpreset header: "VST3"(4) + version(4) + classID(32) + listOffset(8) = 48 bytes
            if (blob.size() < 48 || std::memcmp (blob.data(), "VST3", 4) != 0)
                return false;
            int64_t listOffset = 0;
            std::memcpy (&listOffset, blob.data() + 40, 8);
            if (listOffset < 48 || static_cast<size_t> (listOffset) + 8 > blob.size())
                return false;
            if (std::memcmp (blob.data() + listOffset, "List", 4) != 0)
                return false;
            int32_t count = 0;
            std::memcpy (&count, blob.data() + listOffset + 4, 4);
            if (count <= 0 || count > 64)
                return false;
            size_t pos = static_cast<size_t> (listOffset) + 8;
            bool found = false;
            for (int32_t i = 0; i < count && pos + 20 <= blob.size(); ++i, pos += 20)
            {
                char id[5] {};
                std::memcpy (id, blob.data() + pos, 4);
                int64_t off = 0, sz = 0;
                std::memcpy (&off, blob.data() + pos + 4, 8);
                std::memcpy (&sz, blob.data() + pos + 12, 8);
                if (off < 0 || sz < 0 || static_cast<size_t> (off) + static_cast<size_t> (sz) > blob.size())
                    continue;
                if (std::memcmp (id, "Comp", 4) == 0)
                {
                    compOut.assign (blob.data() + off, blob.data() + off + sz);
                    found = true;
                }
                else if (std::memcmp (id, "Cont", 4) == 0)
                {
                    ctrlOut.assign (blob.data() + off, blob.data() + off + sz);
                }
            }
            return found;
        }

        std::vector<uint8_t> getState() const override
        {
            if (! component) return {};
            MemoryBStream compStream;
            if (component->getState (&compStream) != kResultOk)
                return {};
            MemoryBStream ctrlStream;
            bool hasCtrl = false;
            if (controller && controller != reinterpret_cast<IEditController*> (component))
                hasCtrl = (controller->getState (&ctrlStream) == kResultOk && ! ctrlStream.data.empty());
            if (! hasCtrl)
                return compStream.data;

            std::string xml = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<VST3PluginState><IComponent>";
            xml += b64Encode (compStream.data);
            xml += "</IComponent><IEditController>";
            xml += b64Encode (ctrlStream.data);
            xml += "</IEditController></VST3PluginState>";
            return std::vector<uint8_t> (xml.begin(), xml.end());
        }

        bool setState (std::span<const uint8_t> blob) override
        {
            if (! component) return false;
            std::vector<uint8_t> compBytes, ctrlBytes;
            bool hasCtrl = false;

            // 1) Steinberg .vstpreset container ("VST3" header)
            if (parseVstPreset (blob, compBytes, ctrlBytes))
            {
                hasCtrl = ! ctrlBytes.empty();
            }
            else
            {
                // 2) JUCE binary XML (magic 0x21 0x32 0x43 0x56 + 4-byte length + UTF-8 XML) or plain XML <VST3PluginState>
                std::string_view xmlView;
                if (blob.size() > 16 && blob[0] == 0x21 && blob[1] == 0x32 && blob[2] == 0x43 && blob[3] == 0x56)
                {
                    size_t xmlLen = blob.size() - 8;
                    if (xmlLen > 0 && blob[8 + xmlLen - 1] == 0) --xmlLen;
                    xmlView = std::string_view (reinterpret_cast<const char*> (blob.data() + 8), xmlLen);
                }
                else if (blob.size() > 16 && (blob[0] == '<' || blob[0] == ' ' || blob[0] == '\n' || blob[0] == '\r'))
                {
                    xmlView = std::string_view (reinterpret_cast<const char*> (blob.data()), blob.size());
                }

                if (! xmlView.empty() && xmlView.find ("<VST3PluginState") != std::string_view::npos
                    && extractXmlTagBytes (xmlView, "IComponent", compBytes))
                {
                    hasCtrl = extractXmlTagBytes (xmlView, "IEditController", ctrlBytes) && ! ctrlBytes.empty();
                }
                else
                {
                    // 3) Raw IComponent state bytes (TorqCore native or NI PCHK payload)
                    compBytes.assign (blob.begin(), blob.end());
                }
            }

            MemoryBStream compStream;
            compStream.data = std::move (compBytes);
            const TResult res = component->setState (&compStream);
            const bool ok = (res == kResultOk || res == kResultFalse);
            if (ok && controller)
            {
                compStream.pos = 0;
                controller->setComponentState (&compStream);
                if (hasCtrl)
                {
                    MemoryBStream ctrlStream;
                    ctrlStream.data = std::move (ctrlBytes);
                    controller->setState (&ctrlStream);
                }
                for (auto& p : params)
                {
                    if (auto* vp = dynamic_cast<Vst3Parameter*> (p.get()))
                        vp->setNormalizedFromHost (static_cast<float> (controller->getParamNormalized (vp->vstParamId())));
                }
            }
            return ok;
        }
    };

    TResult TQ_VST3_CALL HostComponentHandler::beginEdit (ParamID id)
    {
        if (owner) owner->handlePluginBeginEdit (id);
        return kResultOk;
    }

    TResult TQ_VST3_CALL HostComponentHandler::performEdit (ParamID id, ParamValue valueNormalized)
    {
        if (owner) owner->handlePluginPerformEdit (id, valueNormalized);
        return kResultOk;
    }

    TResult TQ_VST3_CALL HostComponentHandler::endEdit (ParamID id)
    {
        if (owner) owner->handlePluginEndEdit (id);
        return kResultOk;
    }

    TResult TQ_VST3_CALL HostComponentHandler::restartComponent (int32_t flags)
    {
        if (owner) owner->handleRestartComponent (flags);
        return kResultOk;
    }

    void Vst3Parameter::setNormalized (float norm) noexcept
    {
        AudioParameter::setNormalized (norm);
        if (owner)
            owner->enqueueParamChange (paramId, static_cast<ParamValue> (getNormalized()), true);
    }

    std::string Vst3Parameter::formatValue (float norm) const
    {
        if (owner && owner->controller)
        {
            char16_t buf[128] {};
            if (owner->controller->getParamStringByValue (paramId, static_cast<ParamValue> (clamp (0.0f, 1.0f, norm)), buf) == kResultOk)
            {
                const auto s = utf16ToUtf8 (buf, 128);
                if (! s.empty()) return s;
            }
        }
        return AudioParameter::formatValue (norm);
    }
}

std::vector<Vst3PluginInfo> scanVst3Bundle (const std::filesystem::path& bundlePath, std::string* errorOut)
{
    std::vector<Vst3PluginInfo> out;
    auto mod = acquireVst3Module (bundlePath);
    if (! mod)
    {
        if (errorOut) *errorOut = "Could not load VST3 module: " + bundlePath.string();
        return out;
    }

    IPluginFactory* factory = mod->getFactory();
    if (! factory)
    {
        if (errorOut) *errorOut = "GetPluginFactory returned null";
        return out;
    }

    PFactoryInfo fInfo {};
    factory->getFactoryInfo (&fInfo);

    IPluginFactory2* factory2 = nullptr;
    factory->queryInterface (kIidIPluginFactory2.data(), reinterpret_cast<void**> (&factory2));

    const int32_t count = factory->countClasses();
    for (int32_t i = 0; i < count; ++i)
    {
        if (factory2)
        {
            PClassInfo2 ci {};
            if (factory2->getClassInfo2 (i, &ci) == kResultOk && std::strcmp (ci.category, "Audio Module Class") == 0)
            {
                Vst3PluginInfo info;
                std::memcpy (info.classId, ci.cid, 16);
                info.name = ci.name;
                info.vendor = ci.vendor[0] ? ci.vendor : fInfo.vendor;
                info.category = ci.category;
                info.subCategories = ci.subCategories;
                info.bundlePath = bundlePath;
                out.push_back (std::move (info));
            }
        }
        else
        {
            PClassInfo ci {};
            if (factory->getClassInfo (i, &ci) == kResultOk && std::strcmp (ci.category, "Audio Module Class") == 0)
            {
                Vst3PluginInfo info;
                std::memcpy (info.classId, ci.cid, 16);
                info.name = ci.name;
                info.vendor = fInfo.vendor;
                info.category = ci.category;
                info.bundlePath = bundlePath;
                out.push_back (std::move (info));
            }
        }
    }

    if (factory2) factory2->release();
    factory->release();
    return out;
}

std::unique_ptr<AudioProcessor> instantiateVst3Plugin (const Vst3PluginInfo& info,
                                                       double sampleRate,
                                                       int maxBlockSize,
                                                       std::string* errorOut)
{
    auto mod = acquireVst3Module (info.bundlePath);
    if (! mod)
    {
        if (errorOut) *errorOut = "Could not load VST3 module";
        return nullptr;
    }

    IPluginFactory* factory = mod->getFactory();
    if (! factory)
    {
        if (errorOut) *errorOut = "GetPluginFactory returned null";
        return nullptr;
    }

    auto proc = std::make_unique<Vst3PluginProcessor>();
    proc->info = info;
    proc->module = std::move (mod);
    proc->componentHandler.owner = proc.get();

    IPluginFactory3* factory3 = nullptr;
    if (factory->queryInterface (kIidIPluginFactory3.data(), reinterpret_cast<void**> (&factory3)) == kResultOk && factory3)
    {
        factory3->setHostContext (&proc->hostApp);
        factory3->release();
    }

    IComponent* comp = nullptr;
    const TResult cr = factory->createInstance (reinterpret_cast<const char*> (info.classId),
                                                kIidIComponent.data(),
                                                reinterpret_cast<void**> (&comp));
    if (cr != kResultOk || ! comp)
    {
        factory->release();
        if (errorOut) *errorOut = "VST3 createInstance(IComponent) failed";
        return nullptr;
    }

    proc->component = comp;

    if (comp->initialize (&proc->hostApp) != kResultOk)
    {
        factory->release();
        if (errorOut) *errorOut = "VST3 IComponent::initialize failed";
        return nullptr;
    }

    const auto containsCI = [] (const std::string& hay, const char* needle) -> bool
    {
        const size_t nlen = std::strlen (needle);
        if (nlen == 0 || hay.size() < nlen) return false;
        for (size_t i = 0; i + nlen <= hay.size(); ++i)
        {
            bool match = true;
            for (size_t j = 0; j < nlen; ++j)
            {
                if (std::tolower (static_cast<unsigned char> (hay[i + j])) != std::tolower (static_cast<unsigned char> (needle[j])))
                {
                    match = false;
                    break;
                }
            }
            if (match) return true;
        }
        return false;
    };
    const bool subCatIsInst = containsCI (info.subCategories, "Instrument") || containsCI (info.subCategories, "Synth");
    proc->hasEventIn  = (comp->getBusCount (1, 0) > 0) || subCatIsInst;
    proc->hasEventOut = (comp->getBusCount (1, 1) > 0);

    IAudioProcessor* audioProc = nullptr;
    if (comp->queryInterface (kIidIAudioProcessor.data(), reinterpret_cast<void**> (&audioProc)) != kResultOk || ! audioProc)
    {
        factory->release();
        if (errorOut) *errorOut = "VST3 queryInterface(IAudioProcessor) failed";
        return nullptr;
    }
    proc->processor = audioProc;

    // Acquire IEditController (either single-component or separate controller class ID)
    IEditController* ctrl = nullptr;
    if (comp->queryInterface (kIidIEditController.data(), reinterpret_cast<void**> (&ctrl)) == kResultOk && ctrl)
    {
        proc->controller = ctrl;
        proc->controllerIsComponent = true;
    }
    else
    {
        TUID ctrlCid {};
        if (comp->getControllerClassId (ctrlCid) == kResultOk)
        {
            if (factory->createInstance (ctrlCid, kIidIEditController.data(), reinterpret_cast<void**> (&ctrl)) == kResultOk && ctrl)
            {
                if (ctrl->initialize (&proc->hostApp) == kResultOk)
                {
                    proc->controller = ctrl;
                    proc->controllerIsComponent = false;
                }
                else
                {
                    ctrl->release();
                }
            }
        }
    }
    factory->release();

    if (proc->controller)
    {
        proc->controller->setComponentHandler (&proc->componentHandler);
        if (! proc->controllerIsComponent)
        {
            comp->queryInterface (kIidIConnectionPoint.data(), reinterpret_cast<void**> (&proc->compConn));
            proc->controller->queryInterface (kIidIConnectionPoint.data(), reinterpret_cast<void**> (&proc->ctrlConn));
            if (proc->compConn && proc->ctrlConn && proc->compConn != proc->ctrlConn)
            {
                proc->compConn->connect (proc->ctrlConn);
                proc->ctrlConn->connect (proc->compConn);
            }
            MemoryBStream initStream;
            if (comp->getState (&initStream) == kResultOk && ! initStream.data.empty())
            {
                initStream.pos = 0;
                proc->controller->setComponentState (&initStream);
            }
        }
        proc->controller->queryInterface (kIidIMidiMapping.data(), reinterpret_cast<void**> (&proc->midiMapping));
        proc->loadParameters();
    }
    if (! proc->midiMapping)
        comp->queryInterface (kIidIMidiMapping.data(), reinterpret_cast<void**> (&proc->midiMapping));

    proc->queryAudioBuses();
    proc->prepareToPlay (sampleRate, maxBlockSize);
    return proc;
}

void shutdownVst3Modules()
{
    auto& reg = vst3ModuleRegistry();
    std::vector<std::shared_ptr<LoadedVst3Module>> toExit;
    {
        std::lock_guard<std::mutex> lock (reg.mutex);
        toExit.swap (reg.loadOrder);
        reg.cache.clear();
    }
    while (! toExit.empty())
    {
        auto m = std::move (toExit.back());
        toExit.pop_back();
        if (m) m->callExitOnce();
    }
}
}
