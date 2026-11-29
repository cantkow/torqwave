#include "tq/AudioGraph.h"
#include "tq/Math.h"

#include <array>
#include <atomic>
#include <cstring>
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
    // (Steinberg VST 3 public ABI: FUnknown, IPluginFactory/2, IPluginBase, IComponent, IAudioProcessor, IBStream).
   #if defined(_WIN32)
    #define TQ_VST3_CALL __stdcall
   #else
    #define TQ_VST3_CALL
   #endif

    using TResult  = int32_t;
    using TBool    = uint8_t;
    using TUID     = char[16];
    using IidBytes = std::array<char, 16>;

    constexpr TResult kResultOk = 0;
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

    constexpr IidBytes kIidFUnknown        = makeIid (0x00000000u, 0x00000000u, 0xC0000000u, 0x00000046u);
    constexpr IidBytes kIidIPluginFactory2 = makeIid (0x0007B650u, 0xF24B4C0Bu, 0xA464EDB9u, 0xF00B2ABBu);
    constexpr IidBytes kIidIComponent      = makeIid (0xE831FF31u, 0xF2D54301u, 0x928EBBEEu, 0x25697802u);
    constexpr IidBytes kIidIAudioProcessor = makeIid (0x42043F99u, 0xB7DA453Cu, 0xA569E79Du, 0x9AAEC33Du);
    constexpr IidBytes kIidIBStream        = makeIid (0xC3BF6EA2u, 0x30994EF5u, 0x9B6BF990u, 0x1EE33E9Bu);
    constexpr IidBytes kIidIHostApp        = makeIid (0x58E595CCu, 0xDB2D4969u, 0x8B6AAF8Cu, 0x36A664E5u);

    inline bool iidEqual (const TUID a, const IidBytes& b) noexcept { return std::memcmp (a, b.data(), 16) == 0; }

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
        void* inputParameterChanges;
        void* outputParameterChanges;
        void* inputEvents;
        void* outputEvents;
        void* processContext;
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

    // Minimal clean-room IHostApplication implementation for plugin initialize()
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

    class Vst3PluginProcessor final : public AudioProcessor
    {
    public:
        Vst3PluginInfo info;
        std::unique_ptr<LoadedVst3Module> module;
        HostApplication hostApp;
        IComponent* component = nullptr;
        IAudioProcessor* processor = nullptr;
        bool active = false;
        bool processing = false;
        int inCh = 2;
        int outCh = 2;

        ~Vst3PluginProcessor() override
        {
            releaseResources();
            if (processor) { processor->release(); processor = nullptr; }
            if (component) { component->terminate(); component->release(); component = nullptr; }
        }

        std::string getName() const override { return info.name; }
        int getNumInputChannels() const noexcept override  { return inCh; }
        int getNumOutputChannels() const noexcept override { return outCh; }

        void prepareToPlay (double sampleRate, int maxBlockSize) override
        {
            if (! component || ! processor) return;
            releaseResources();

            uint64_t stereo = 0x3ull;   // L | R
            if (inCh > 0 && outCh > 0)
                processor->setBusArrangements (&stereo, 1, &stereo, 1);

            ProcessSetup setup {};
            setup.processMode = 0;         // kRealtime
            setup.symbolicSampleSize = 0;  // kSample32
            setup.maxSamplesPerBlock = max (64, maxBlockSize);
            setup.sampleRate = sampleRate > 0.0 ? sampleRate : 48000.0;
            processor->setupProcessing (setup);

            if (inCh > 0)  component->activateBus (0, 0, 0, 1);
            if (outCh > 0) component->activateBus (0, 1, 0, 1);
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

        void processBlock (AudioBuffer<float>& audio, MidiBuffer&) override
        {
            if (! processor || ! active || audio.getNumSamples() <= 0)
                return;

            AudioBusBuffers inBus {};
            inBus.numChannels = min (inCh, audio.getNumChannels());
            inBus.silenceFlags = 0;
            inBus.channelBuffers32 = const_cast<float**> (audio.getArrayOfWritePointers());

            AudioBusBuffers outBus {};
            outBus.numChannels = min (outCh, audio.getNumChannels());
            outBus.silenceFlags = 0;
            outBus.channelBuffers32 = const_cast<float**> (audio.getArrayOfWritePointers());

            ProcessData pd {};
            pd.processMode = 0;
            pd.symbolicSampleSize = 0;
            pd.numSamples = audio.getNumSamples();
            pd.numInputs  = inCh > 0 ? 1 : 0;
            pd.numOutputs = outCh > 0 ? 1 : 0;
            pd.inputs  = inCh > 0 ? &inBus : nullptr;
            pd.outputs = outCh > 0 ? &outBus : nullptr;

            processor->process (pd);
        }

        std::vector<uint8_t> getState() const override
        {
            if (! component) return {};
            MemoryBStream stream;
            if (component->getState (&stream) != kResultOk)
                return {};
            return stream.data;
        }

        bool setState (std::span<const uint8_t> blob) override
        {
            if (! component) return false;
            MemoryBStream stream;
            stream.data.assign (blob.begin(), blob.end());
            return component->setState (&stream) == kResultOk;
        }
    };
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
    factory->release();
    if (cr != kResultOk || ! comp)
    {
        if (errorOut) *errorOut = "VST3 createInstance(IComponent) failed";
        return nullptr;
    }

    auto proc = std::make_unique<Vst3PluginProcessor>();
    proc->info = info;
    proc->module = std::move (mod);
    proc->component = comp;

    if (comp->initialize (&proc->hostApp) != kResultOk)
    {
        if (errorOut) *errorOut = "VST3 IComponent::initialize failed";
        return nullptr;
    }

    IAudioProcessor* audioProc = nullptr;
    if (comp->queryInterface (kIidIAudioProcessor.data(), reinterpret_cast<void**> (&audioProc)) != kResultOk || ! audioProc)
    {
        if (errorOut) *errorOut = "VST3 queryInterface(IAudioProcessor) failed";
        return nullptr;
    }
    proc->processor = audioProc;

    proc->inCh  = comp->getBusCount (0, 0) > 0 ? 2 : 0;
    proc->outCh = comp->getBusCount (0, 1) > 0 ? 2 : 0;
    proc->prepareToPlay (sampleRate, maxBlockSize);
    return proc;
}
}
