#include "tq/AudioGraph.h"
#include "tq/Math.h"

#include <array>
#include <atomic>
#include <cstring>
#include <mutex>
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

    constexpr TResult kResultOk    = 0;
    constexpr TResult kNoInterface = -1;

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
        union
        {
            VstNoteOnEvent noteOn;
            VstNoteOffEvent noteOff;
            VstPolyPressureEvent polyPressure;
            uint8_t raw[24];
        };
    };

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
        int32_t chordKeyNote;
        int32_t chordRootNote;
        int16_t chordMask;
        int32_t smpteOffsetSubframes;
        uint32_t frameRate;
        uint32_t frameRateFlags;
        int32_t samplesToNextClock;
    };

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

    struct IHostApplication : FUnknown
    {
        virtual TResult TQ_VST3_CALL getName (char16_t name[128]) = 0;
        virtual TResult TQ_VST3_CALL createInstance (TUID cid, TUID iid, void** obj) = 0;
    };

    //==========================================================================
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
        TResult TQ_VST3_CALL createInstance (TUID, TUID, void** obj) override
        {
            if (obj) *obj = nullptr;
            return kNoInterface;
        }

    private:
        std::atomic<uint32_t> refs { 1 };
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
                dll = bundlePath / "Contents/x86_64-win" / bundlePath.filename();
            handle = LoadLibraryA (dll.string().c_str());
            if (! handle) return false;
            getFactory = reinterpret_cast<GetFactoryFn> (GetProcAddress (static_cast<HMODULE> (handle), "GetPluginFactory"));
            return getFactory != nullptr;
           #else
            std::filesystem::path so = bundlePath;
            if (std::filesystem::is_directory (bundlePath))
            {
                const auto dir = bundlePath / "Contents/x86_64-linux";
                if (std::filesystem::exists (dir))
                    for (const auto& e : std::filesystem::directory_iterator (dir))
                        if (e.path().extension() == ".so") { so = e.path(); break; }
            }
            handle = dlopen (so.string().c_str(), RTLD_LOCAL | RTLD_NOW);
            if (! handle) return false;
            getFactory = reinterpret_cast<GetFactoryFn> (dlsym (handle, "GetPluginFactory"));
            return getFactory != nullptr;
           #endif
        }

        ~LoadedVst3Module()
        {
           #if defined(__APPLE__)
            if (cfBundle)
            {
                using BundleExitFn = bool (*)();
                if (auto exitFn = reinterpret_cast<BundleExitFn> (CFBundleGetFunctionPointerForName (cfBundle, CFSTR ("bundleExit"))))
                    exitFn();
                CFRelease (cfBundle);
            }
           #elif defined(_WIN32)
            if (handle) FreeLibrary (static_cast<HMODULE> (handle));
           #else
            if (handle) dlclose (handle);
           #endif
        }
    };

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

        TResult TQ_VST3_CALL beginEdit (ParamID) override { return kResultOk; }
        TResult TQ_VST3_CALL performEdit (ParamID id, ParamValue valueNormalized) override;
        TResult TQ_VST3_CALL endEdit (ParamID) override { return kResultOk; }
        TResult TQ_VST3_CALL restartComponent (int32_t) override { return kResultOk; }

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
        [[nodiscard]] ParamID vstParamId() const noexcept { return paramId; }

    private:
        Vst3PluginProcessor* owner = nullptr;
        ParamID paramId = 0;
    };

    class Vst3PluginProcessor final : public AudioProcessor
    {
    public:
        Vst3PluginInfo info;
        std::unique_ptr<LoadedVst3Module> module;
        HostApplication hostApp;
        HostComponentHandler componentHandler;
        IComponent* component = nullptr;
        IAudioProcessor* processor = nullptr;
        IEditController* controller = nullptr;
        IConnectionPoint* compConn = nullptr;
        IConnectionPoint* ctrlConn = nullptr;
        IPlugView* activeView = nullptr;
        bool controllerIsComponent = false;
        bool active = false;
        bool processing = false;
        int inCh = 2;
        int outCh = 2;
        double currentSampleRate = 48000.0;

        std::mutex pendingParamMutex;
        std::vector<std::pair<ParamID, ParamValue>> pendingParams;
        HostParameterChanges inputParamChanges;
        HostParameterChanges outputParamChanges;
        HostEventList inputEvents;
        HostEventList outputEvents;

        ~Vst3PluginProcessor() override
        {
            if (activeView)
            {
                activeView->removed();
                activeView->release();
                activeView = nullptr;
            }
            releaseResources();
            if (compConn && ctrlConn)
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

        bool hasNativeEditor() const noexcept override { return controller != nullptr; }

        void* createNativeEditorView (void* parentNativeView, int& widthOut, int& heightOut) override
        {
            if (! controller || ! parentNativeView) return nullptr;
            if (activeView)
            {
                activeView->removed();
                activeView->release();
                activeView = nullptr;
            }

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

            ViewRect vr {};
            if (view->getSize (&vr) == kResultOk)
            {
                widthOut  = max (100, vr.right - vr.left);
                heightOut = max (100, vr.bottom - vr.top);
            }

            if (view->attached (parentNativeView, kPlatformType) != kResultOk)
            {
                view->release();
                return nullptr;
            }

            activeView = view;
            return parentNativeView;
        }

        void destroyNativeEditorView (void*) override
        {
            if (activeView)
            {
                activeView->removed();
                activeView->release();
                activeView = nullptr;
            }
        }

        void prepareToPlay (double sampleRate, int maxBlockSize) override
        {
            if (! component || ! processor) return;
            releaseResources();

            currentSampleRate = sampleRate > 0.0 ? sampleRate : 48000.0;
            uint64_t stereo = 0x3ull;
            if (inCh > 0 && outCh > 0)
                processor->setBusArrangements (&stereo, 1, &stereo, 1);

            ProcessSetup setup {};
            setup.processMode = 0;         // kRealtime
            setup.symbolicSampleSize = 0;  // kSample32
            setup.maxSamplesPerBlock = max (64, maxBlockSize);
            setup.sampleRate = currentSampleRate;
            processor->setupProcessing (setup);

            if (inCh > 0)  component->activateBus (0, 0, 0, 1);
            if (outCh > 0) component->activateBus (0, 1, 0, 1);
            if (component->getBusCount (1, 0) > 0)
                component->activateBus (1, 0, 0, 1); // event input bus (MIDI)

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

        void processBlock (AudioBuffer<float>& audio, MidiBuffer& midi) override
        {
            if (! processor || ! active || audio.getNumSamples() <= 0)
                return;

            // Drain pending parameter changes into inputParamChanges
            inputParamChanges.clear();
            outputParamChanges.clear();
            {
                std::lock_guard<std::mutex> lock (pendingParamMutex);
                for (const auto& [pid, val] : pendingParams)
                    inputParamChanges.setParamChange (pid, val, 0);
                pendingParams.clear();
            }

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
                    ve.sampleOffset = clamp (0, max (0, audio.getNumSamples() - 1), ev.samplePosition);
                    ve.ppqPosition = playHead.ppqPosition;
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
                    ve.sampleOffset = clamp (0, max (0, audio.getNumSamples() - 1), ev.samplePosition);
                    ve.ppqPosition = playHead.ppqPosition;
                    ve.type = 1; // kNoteOffEvent
                    ve.noteOff.channel = static_cast<int16_t> (max (0, m.getChannel() - 1));
                    ve.noteOff.pitch = static_cast<int16_t> (m.getNoteNumber());
                    ve.noteOff.velocity = m.getFloatVelocity();
                    ve.noteOff.noteId = -1;
                    inputEvents.addEvent (ve);
                }
            }

            AudioBusBuffers inBus {};
            inBus.numChannels = min (inCh, audio.getNumChannels());
            inBus.silenceFlags = 0;
            inBus.channelBuffers32 = const_cast<float**> (audio.getArrayOfWritePointers());

            AudioBusBuffers outBus {};
            outBus.numChannels = min (outCh, audio.getNumChannels());
            outBus.silenceFlags = 0;
            outBus.channelBuffers32 = const_cast<float**> (audio.getArrayOfWritePointers());

            ProcessContext ctx {};
            ctx.state = (playHead.isPlaying ? 1u << 1 : 0u) | (1u << 10) | (1u << 12) | (1u << 9);
            ctx.sampleRate = currentSampleRate;
            ctx.projectTimeSamples = playHead.samplePosition;
            ctx.projectTimeMusic = playHead.ppqPosition;
            ctx.tempo = playHead.bpm > 0.0 ? playHead.bpm : 120.0;
            ctx.timeSigNumerator = max (1, playHead.timeSigNumerator);
            ctx.timeSigDenominator = max (1, playHead.timeSigDenominator);

            ProcessData pd {};
            pd.processMode = 0;
            pd.symbolicSampleSize = 0;
            pd.numSamples = audio.getNumSamples();
            pd.numInputs  = inCh > 0 ? 1 : 0;
            pd.numOutputs = outCh > 0 ? 1 : 0;
            pd.inputs  = inCh > 0 ? &inBus : nullptr;
            pd.outputs = outCh > 0 ? &outBus : nullptr;
            pd.inputParameterChanges  = &inputParamChanges;
            pd.outputParameterChanges = &outputParamChanges;
            pd.inputEvents  = &inputEvents;
            pd.outputEvents = &outputEvents;
            pd.processContext = &ctx;

            processor->process (pd);
            playHead.samplePosition += audio.getNumSamples();
        }

        std::vector<uint8_t> getState() const override
        {
            if (! component) return {};
            MemoryBStream compStream;
            if (component->getState (&compStream) != kResultOk)
                return {};
            return compStream.data;
        }

        bool setState (std::span<const uint8_t> blob) override
        {
            if (! component) return false;
            MemoryBStream compStream;
            compStream.data.assign (blob.begin(), blob.end());
            const bool ok = (component->setState (&compStream) == kResultOk);
            if (ok && controller)
            {
                compStream.pos = 0;
                controller->setComponentState (&compStream);
                for (auto& p : params)
                {
                    if (auto* vp = dynamic_cast<Vst3Parameter*> (p.get()))
                        vp->setNormalizedFromHost (static_cast<float> (controller->getParamNormalized (vp->vstParamId())));
                }
            }
            return ok;
        }
    };

    TResult TQ_VST3_CALL HostComponentHandler::performEdit (ParamID id, ParamValue valueNormalized)
    {
        if (owner)
            owner->enqueueParamChange (id, valueNormalized, false);
        return kResultOk;
    }

    void Vst3Parameter::setNormalized (float norm) noexcept
    {
        AudioParameter::setNormalized (norm);
        if (owner)
            owner->enqueueParamChange (paramId, static_cast<ParamValue> (getNormalized()), true);
    }
}

std::vector<Vst3PluginInfo> scanVst3Bundle (const std::filesystem::path& bundlePath, std::string* errorOut)
{
    std::vector<Vst3PluginInfo> out;
    auto mod = std::make_unique<LoadedVst3Module>();
    if (! mod->load (bundlePath))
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
    auto mod = std::make_unique<LoadedVst3Module>();
    if (! mod->load (info.bundlePath))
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

    auto proc = std::make_unique<Vst3PluginProcessor>();
    proc->info = info;
    proc->module = std::move (mod);
    proc->component = comp;
    proc->componentHandler.owner = proc.get();

    if (comp->initialize (&proc->hostApp) != kResultOk)
    {
        factory->release();
        if (errorOut) *errorOut = "VST3 IComponent::initialize failed";
        return nullptr;
    }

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
            if (proc->compConn && proc->ctrlConn)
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
        proc->loadParameters();
    }

    proc->inCh  = comp->getBusCount (0, 0) > 0 ? 2 : 0;
    proc->outCh = comp->getBusCount (0, 1) > 0 ? 2 : 0;
    proc->prepareToPlay (sampleRate, maxBlockSize);
    return proc;
}
}
