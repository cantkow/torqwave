#include "tq/AudioGraph.h"
#include "Vst2Abi.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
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
    using namespace vst2abi;

    //==========================================================================
    // Reference-counted shared dynamic module cache (mirrors Vst3Host / ClapHost)
    struct LoadedVst2Module
    {
        std::filesystem::path path;
        EntryPoint entryPoint = nullptr;
        bool ownsHandle = true;

       #if defined(__APPLE__)
        CFBundleRef cfBundle = nullptr;
        void* dlHandle = nullptr;
       #elif defined(_WIN32)
        HMODULE winModule = nullptr;
       #else
        void* dlHandle = nullptr;
       #endif

        ~LoadedVst2Module()
        {
            if (! ownsHandle)
                return;
           #if defined(__APPLE__)
            if (dlHandle != nullptr)
                dlclose (dlHandle);
            if (cfBundle != nullptr)
                CFRelease (cfBundle);
           #elif defined(_WIN32)
            if (winModule != nullptr)
                FreeLibrary (winModule);
           #else
            if (dlHandle != nullptr)
                dlclose (dlHandle);
           #endif
        }
    };

    std::mutex& moduleCacheMutex()
    {
        static std::mutex m;
        return m;
    }

    std::map<std::string, std::shared_ptr<LoadedVst2Module>>& moduleCache()
    {
        static std::map<std::string, std::shared_ptr<LoadedVst2Module>> cache;
        return cache;
    }

    std::shared_ptr<LoadedVst2Module> loadVst2Module (const std::filesystem::path& pluginPath, std::string* errorOut)
    {
        std::error_code ec;
        const auto canon = std::filesystem::weakly_canonical (pluginPath, ec);
        const std::string key = (ec ? pluginPath : canon).string();

        {
            std::lock_guard<std::mutex> lk (moduleCacheMutex());
            if (auto it = moduleCache().find (key); it != moduleCache().end() && it->second != nullptr)
                return it->second;
        }

        auto mod = std::make_shared<LoadedVst2Module>();
        mod->path = pluginPath;

       #if defined(__APPLE__)
        if (std::filesystem::is_directory (pluginPath, ec))
        {
            CFURLRef url = CFURLCreateFromFileSystemRepresentation (
                kCFAllocatorDefault,
                reinterpret_cast<const UInt8*> (key.c_str()),
                static_cast<CFIndex> (key.size()),
                true);
            if (url == nullptr)
            {
                if (errorOut) *errorOut = "Could not create bundle URL for VST2 plugin";
                return nullptr;
            }
            CFBundleRef bundle = CFBundleCreate (kCFAllocatorDefault, url);
            CFRelease (url);
            if (bundle == nullptr)
            {
                if (errorOut) *errorOut = "Could not open macOS VST2 bundle";
                return nullptr;
            }

            if (! CFBundleLoadExecutable (bundle))
            {
                CFRelease (bundle);
                if (errorOut) *errorOut = "Could not load macOS VST2 executable (architecture mismatch or missing binary)";
                return nullptr;
            }

            void* sym = CFBundleGetFunctionPointerForName (bundle, CFSTR ("VSTPluginMain"));
            if (sym == nullptr)
                sym = CFBundleGetFunctionPointerForName (bundle, CFSTR ("main_macho"));
            if (sym == nullptr)
                sym = CFBundleGetFunctionPointerForName (bundle, CFSTR ("main"));

            if (sym == nullptr)
            {
                CFRelease (bundle);
                if (errorOut) *errorOut = "VST2 bundle exports neither VSTPluginMain nor main_macho";
                return nullptr;
            }

            mod->cfBundle = bundle;
            mod->entryPoint = reinterpret_cast<EntryPoint> (sym);
        }
        else
        {
            void* handle = dlopen (key.c_str(), RTLD_LOCAL | RTLD_LAZY);
            if (handle == nullptr)
            {
                if (errorOut) *errorOut = std::string ("dlopen failed: ") + (dlerror() ? dlerror() : "unknown");
                return nullptr;
            }
            void* sym = dlsym (handle, "VSTPluginMain");
            if (sym == nullptr)
                sym = dlsym (handle, "main_macho");
            if (sym == nullptr)
                sym = dlsym (handle, "main");
            if (sym == nullptr)
            {
                dlclose (handle);
                if (errorOut) *errorOut = "VST2 shared library exports no VSTPluginMain entry point";
                return nullptr;
            }
            mod->dlHandle = handle;
            mod->entryPoint = reinterpret_cast<EntryPoint> (sym);
        }
       #elif defined(_WIN32)
        const std::wstring widePath = pluginPath.wstring();
        HMODULE hMod = LoadLibraryExW (widePath.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
        if (hMod == nullptr)
            hMod = LoadLibraryW (widePath.c_str());
        if (hMod == nullptr)
        {
            if (errorOut) *errorOut = "LoadLibrary failed for VST2 DLL (missing dependency or 32-bit binary)";
            return nullptr;
        }

        FARPROC sym = GetProcAddress (hMod, "VSTPluginMain");
        if (sym == nullptr)
            sym = GetProcAddress (hMod, "main");
        if (sym == nullptr)
        {
            FreeLibrary (hMod);
            if (errorOut) *errorOut = "DLL does not export VSTPluginMain or main (not a VST2 plugin)";
            return nullptr;
        }
        mod->winModule = hMod;
        mod->entryPoint = reinterpret_cast<EntryPoint> (sym);
       #else
        void* handle = dlopen (key.c_str(), RTLD_LOCAL | RTLD_LAZY);
        if (handle == nullptr)
        {
            if (errorOut) *errorOut = std::string ("dlopen failed: ") + (dlerror() ? dlerror() : "unknown");
            return nullptr;
        }
        void* sym = dlsym (handle, "VSTPluginMain");
        if (sym == nullptr)
            sym = dlsym (handle, "main");
        if (sym == nullptr)
        {
            dlclose (handle);
            if (errorOut) *errorOut = "Shared object exports neither VSTPluginMain nor main (not a VST2 plugin)";
            return nullptr;
        }
        mod->dlHandle = handle;
        mod->entryPoint = reinterpret_cast<EntryPoint> (sym);
       #endif

        {
            std::lock_guard<std::mutex> lk (moduleCacheMutex());
            moduleCache()[key] = mod;
        }
        return mod;
    }

    //==========================================================================
    // Helpers
    inline IntPtr dispatch (Effect* fx, int32_t opcode, int32_t index = 0, IntPtr value = 0, void* ptr = nullptr, float opt = 0.0f) noexcept
    {
        if (fx == nullptr || fx->dispatcher == nullptr)
            return 0;
        return fx->dispatcher (fx, opcode, index, value, ptr, opt);
    }

    std::string readPluginString (Effect* fx, int32_t opcode, int32_t index = 0)
    {
        char buf[256] {};
        dispatch (fx, opcode, index, 0, buf, 0.0f);
        buf[sizeof (buf) - 1] = '\0';
        std::string s (buf);
        while (! s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n'))
            s.pop_back();
        return s;
    }

    std::string categoryNameFor (int32_t cat, bool isSynth)
    {
        if (isSynth || cat == kCategorySynth) return "Synth";
        switch (cat)
        {
            case kCategoryAnalysis:       return "Analyzer";
            case kCategoryMastering:      return "Mastering";
            case kCategorySpacializer:    return "Spatial";
            case kCategoryRoomFx:         return "Reverb";
            case kCategorySurroundFx:     return "Surround";
            case kCategoryRestoration:    return "Restoration";
            case kCategoryGenerator:      return "Generator";
            case kCategoryOfflineProcess: return "Offline";
            case kCategoryShell:          return "Shell";
            default:                      return "Effect";
        }
    }

    uint32_t readBE32 (const uint8_t* p) noexcept
    {
        return (static_cast<uint32_t> (p[0]) << 24)
             | (static_cast<uint32_t> (p[1]) << 16)
             | (static_cast<uint32_t> (p[2]) << 8)
             | static_cast<uint32_t> (p[3]);
    }

    float readBEFloat (const uint8_t* p) noexcept
    {
        const uint32_t bits = readBE32 (p);
        float f = 0.0f;
        std::memcpy (&f, &bits, sizeof (f));
        return f;
    }

    void appendLE32 (std::vector<uint8_t>& out, uint32_t v)
    {
        out.push_back (static_cast<uint8_t> (v & 0xffu));
        out.push_back (static_cast<uint8_t> ((v >> 8) & 0xffu));
        out.push_back (static_cast<uint8_t> ((v >> 16) & 0xffu));
        out.push_back (static_cast<uint8_t> ((v >> 24) & 0xffu));
    }

    uint32_t readLE32 (const uint8_t* p) noexcept
    {
        return static_cast<uint32_t> (p[0])
             | (static_cast<uint32_t> (p[1]) << 8)
             | (static_cast<uint32_t> (p[2]) << 16)
             | (static_cast<uint32_t> (p[3]) << 24);
    }

    //==========================================================================
    // Host callback dispatch context
    class Vst2AudioProcessor;

    struct CreationState
    {
        Vst2AudioProcessor* owner = nullptr;
        int32_t shellPluginId = 0;
        double sampleRate = 48000.0;
        int blockSize = 512;
    };

    thread_local CreationState* gCreationState = nullptr;

    std::mutex& instanceMapMutex()
    {
        static std::mutex m;
        return m;
    }

    std::unordered_map<Effect*, Vst2AudioProcessor*>& instanceMap()
    {
        static std::unordered_map<Effect*, Vst2AudioProcessor*> map;
        return map;
    }

    IntPtr handleHostCanDo (const char* feature) noexcept
    {
        if (feature == nullptr)
            return 0;

        static const char* supported[] = {
            "sendVstEvents",
            "sendVstMidiEvent",
            "sendVstMidiEventFlagIsRealtime",
            "sendVstTimeInfo",
            "receiveVstEvents",
            "receiveVstMidiEvent",
            "receiveVstTimeInfo",
            "sizeWindow",
            "supplyIdle",
            "acceptIOChanges",
            "startStopProcess",
            "shellCategory",
            "supportShell",
            "reportConnectionChanges",
            "NIMKPIVendorSpecificCallbacks"
        };

        for (const char* s : supported)
            if (std::strcmp (feature, s) == 0)
                return 1;

        return 0;
    }

    //==========================================================================
    // Clean-room VST2 Parameter wrapper
    class Vst2Parameter final : public AudioParameter
    {
    public:
        Vst2Parameter (Effect* fx, int32_t idx, std::string paramName, float initialVal)
            : AudioParameter ("vst2_" + std::to_string (idx), std::move (paramName), 0.0f, 1.0f, initialVal),
              effect (fx), paramIndex (idx)
        {
            setNormalized (initialVal);
        }

        void setNormalized (float norm) noexcept override
        {
            const float clamped = std::clamp (norm, 0.0f, 1.0f);
            AudioParameter::setNormalized (clamped);
            if (effect != nullptr && effect->setParameter != nullptr)
                effect->setParameter (effect, paramIndex, clamped);
        }

        void syncFromPlugin (float norm) noexcept
        {
            AudioParameter::setNormalized (std::clamp (norm, 0.0f, 1.0f));
        }

        [[nodiscard]] std::string formatValue (float norm) const override
        {
            if (effect == nullptr)
                return AudioParameter::formatValue (norm);

            const std::string disp = readPluginString (effect, kEffGetParamDisplay, paramIndex);
            const std::string lbl = readPluginString (effect, kEffGetParamLabel, paramIndex);
            if (! disp.empty())
                return lbl.empty() ? disp : (disp + " " + lbl);
            return AudioParameter::formatValue (norm);
        }

    private:
        Effect* effect = nullptr;
        int32_t paramIndex = 0;
    };

    //==========================================================================
    // Clean-room VST2 AudioProcessor
    class Vst2AudioProcessor final : public AudioProcessor
    {
    public:
        static constexpr size_t kMaxMidiEventsPerBlock = 2048;

        Vst2AudioProcessor (std::shared_ptr<LoadedVst2Module> mod,
                            int32_t shellId,
                            double sr,
                            int blk)
            : module (std::move (mod)),
              shellPluginId (shellId),
              currentRate (sr > 0.0 ? sr : 48000.0),
              currentBlockSize (std::max (16, blk))
        {
            midiInStorage.resize (kMaxMidiEventsPerBlock);
            midiEventsHeaderBytes.resize (sizeof (Events) + kMaxMidiEventsPerBlock * sizeof (Event*));
            midiOutQueue.reserve (256);
        }

        ~Vst2AudioProcessor() override
        {
            destroyNativeEditorView (nullptr);
            releaseResources();

            if (effect != nullptr)
            {
                {
                    std::lock_guard<std::mutex> lk (instanceMapMutex());
                    instanceMap().erase (effect);
                }
                dispatch (effect, kEffClose);
                effect = nullptr;
            }
        }

        bool initialise (std::string* errorOut)
        {
            if (module == nullptr || module->entryPoint == nullptr)
            {
                if (errorOut) *errorOut = "Missing VST2 entry point";
                return false;
            }

            CreationState cs { this, shellPluginId, currentRate, currentBlockSize };
            CreationState* prev = gCreationState;
            gCreationState = &cs;
            Effect* fx = module->entryPoint (&Vst2AudioProcessor::staticHostCallback);
            gCreationState = prev;

            if (fx == nullptr || fx->magic != kEffectMagic)
            {
                if (errorOut) *errorOut = "VST2 entry point returned invalid Effect handle";
                return false;
            }

            effect = fx;
            effect->resvd1 = reinterpret_cast<IntPtr> (this);
            {
                std::lock_guard<std::mutex> lk (instanceMapMutex());
                instanceMap()[effect] = this;
            }

            dispatch (effect, kEffOpen);

            pluginName = readPluginString (effect, kEffGetEffectName);
            if (pluginName.empty())
                pluginName = readPluginString (effect, kEffGetProductString);
            if (pluginName.empty() && ! module->path.empty())
                pluginName = module->path.stem().string();
            if (pluginName.empty())
                pluginName = "VST2 Plugin";

            const int32_t cat = static_cast<int32_t> (dispatch (effect, kEffGetPlugCategory));
            isSynthPlugin = ((effect->flags & kFlagIsSynth) != 0) || (cat == kCategorySynth);

            const int rawIn = std::max (0, static_cast<int> (effect->numInputs));
            const int rawOut = std::max (0, static_cast<int> (effect->numOutputs));
            totalPluginInputs = rawIn;
            totalPluginOutputs = rawOut;

            if (! isSynthPlugin && rawIn >= 4 && rawOut == 2)
            {
                mainInputs = 2;
                sidechainInputs = std::min (2, rawIn - 2);
            }
            else
            {
                mainInputs = std::min (16, rawIn);
                sidechainInputs = 0;
            }
            mainOutputs = std::max (1, std::min (16, rawOut));

            // Query MIDI input/output capabilities
            char canRecMidi[] = "receiveVstMidiEvent";
            char canRecEvents[] = "receiveVstEvents";
            char canSendMidi[] = "sendVstMidiEvent";
            char canSendEvents[] = "sendVstEvents";
            const IntPtr recMidi = dispatch (effect, kEffCanDo, 0, 0, canRecMidi, 0.0f);
            const IntPtr recEvents = dispatch (effect, kEffCanDo, 0, 0, canRecEvents, 0.0f);
            const IntPtr sendMidi = dispatch (effect, kEffCanDo, 0, 0, canSendMidi, 0.0f);
            const IntPtr sendEvents = dispatch (effect, kEffCanDo, 0, 0, canSendEvents, 0.0f);
            const IntPtr midiInCh = dispatch (effect, kEffGetNumMidiInputChannels);
            const IntPtr midiOutCh = dispatch (effect, kEffGetNumMidiOutputChannels);

            wantsMidiIn = isSynthPlugin || (recMidi > 0) || (recEvents > 0) || (midiInCh > 0) || wantMidiFlag.load (std::memory_order_relaxed);
            producesMidiOut = (sendMidi > 0) || (sendEvents > 0) || (midiOutCh > 0);

            // Populate parameters
            const int nParams = std::clamp (static_cast<int> (effect->numParams), 0, 8192);
            vstParams.reserve (static_cast<size_t> (nParams));
            for (int i = 0; i < nParams; ++i)
            {
                std::string pname = readPluginString (effect, kEffGetParamName, i);
                if (pname.empty())
                    pname = "Param " + std::to_string (i + 1);
                const float initVal = (effect->getParameter != nullptr) ? std::clamp (effect->getParameter (effect, i), 0.0f, 1.0f) : 0.0f;
                auto p = std::make_unique<Vst2Parameter> (effect, i, std::move (pname), initVal);
                vstParams.push_back (p.get());
                addParameter (std::move (p));
            }

            setLatencySamples (std::max (0, static_cast<int> (effect->initialDelay)));
            prepareToPlay (currentRate, currentBlockSize);
            return true;
        }

        [[nodiscard]] std::string getName() const override { return pluginName; }
        [[nodiscard]] int getNumInputChannels() const noexcept override { return mainInputs; }
        [[nodiscard]] int getNumOutputChannels() const noexcept override { return mainOutputs; }
        [[nodiscard]] int getSidechainInputChannels() const noexcept override { return sidechainInputs; }
        [[nodiscard]] bool acceptsMidi() const noexcept override { return wantsMidiIn; }
        [[nodiscard]] bool producesMidi() const noexcept override { return producesMidiOut; }
        [[nodiscard]] bool isMidiEffect() const noexcept override { return ! isSynthPlugin && mainOutputs == 0 && producesMidiOut; }

        void prepareToPlay (double sampleRate, int maxBlockSize) override
        {
            if (effect == nullptr)
                return;

            currentRate = sampleRate > 0.0 ? sampleRate : 48000.0;
            currentBlockSize = std::max (16, maxBlockSize);

            if (active)
            {
                dispatch (effect, kEffStopProcess);
                dispatch (effect, kEffMainsChanged, 0, 0);
                active = false;
            }

            dispatch (effect, kEffSetSampleRate, 0, 0, nullptr, static_cast<float> (currentRate));
            dispatch (effect, kEffSetBlockSize, 0, static_cast<IntPtr> (currentBlockSize));
            dispatch (effect, kEffSetProcessPrecision, 0, static_cast<IntPtr> (kPrecision32));

            // Pre-allocate scratch channel buffers so processBlock performs zero heap allocations
            const int inCount = std::max (totalPluginInputs, mainInputs + sidechainInputs);
            const int outCount = std::max (totalPluginOutputs, mainOutputs);
            scratchIn.setSize (std::max (1, inCount), currentBlockSize, false, true, false);
            scratchOut.setSize (std::max (1, outCount), currentBlockSize, false, true, false);
            inPtrs.resize (static_cast<size_t> (std::max (1, totalPluginInputs)), nullptr);
            outPtrs.resize (static_cast<size_t> (std::max (1, totalPluginOutputs)), nullptr);

            dispatch (effect, kEffMainsChanged, 0, 1);
            dispatch (effect, kEffStartProcess);
            active = true;

            const int lat = std::max (0, static_cast<int> (effect->initialDelay));
            setLatencySamples (lat);
        }

        void releaseResources() override
        {
            if (effect != nullptr && active)
            {
                dispatch (effect, kEffStopProcess);
                dispatch (effect, kEffMainsChanged, 0, 0);
                active = false;
            }
        }

        void reset() override
        {
            if (effect != nullptr && active)
            {
                dispatch (effect, kEffStopProcess);
                dispatch (effect, kEffMainsChanged, 0, 0);
                dispatch (effect, kEffMainsChanged, 0, 1);
                dispatch (effect, kEffStartProcess);
                scratchIn.clear();
                scratchOut.clear();
            }
        }

        void processBlock (AudioBuffer<float>& audio, MidiBuffer& midi) override
        {
            if (effect == nullptr)
                return;

            const int numSamples = audio.getNumSamples();
            if (numSamples <= 0)
                return;

            if (! active || numSamples > scratchIn.getNumSamples() || numSamples > scratchOut.getNumSamples())
                prepareToPlay (currentRate, std::max (currentBlockSize, numSamples));

            inAudioThread.store (true, std::memory_order_release);

            // Snapshot time info for audioMasterGetTime
            updateTimeInfo();

            // Clear any queued MIDI output before processing this block
            midiOutCount = 0;

            // Deliver incoming MIDI events with sample-accurate deltaFrames
            if (! midi.isEmpty())
            {
                auto* evList = reinterpret_cast<Events*> (midiEventsHeaderBytes.data());
                int32_t count = 0;
                for (const auto& ev : midi)
                {
                    if (count >= static_cast<int32_t> (kMaxMidiEventsPerBlock))
                        break;
                    if (ev.data == nullptr || ev.numBytes <= 0 || ev.numBytes > 3)
                        continue;

                    MidiEvent& me = midiInStorage[static_cast<size_t> (count)];
                    std::memset (&me, 0, sizeof (me));
                    me.type = kEventMidi;
                    me.byteSize = static_cast<int32_t> (sizeof (MidiEvent));
                    me.deltaFrames = std::clamp (ev.samplePosition, 0, std::max (0, numSamples - 1));
                    for (int b = 0; b < ev.numBytes && b < 3; ++b)
                        me.midiData[b] = static_cast<char> (ev.data[b]);

                    evList->events[count] = reinterpret_cast<Event*> (&me);
                    ++count;
                }

                if (count > 0)
                {
                    evList->numEvents = count;
                    evList->reserved = 0;
                    dispatch (effect, kEffProcessEvents, 0, 0, evList, 0.0f);
                }
            }

            // Prepare safe non-null input/output channel pointer arrays
            const int hostCh = audio.getNumChannels();
            for (int c = 0; c < totalPluginInputs; ++c)
            {
                float* dst = scratchIn.getWritePointer (c);
                if (c < hostCh)
                    std::memcpy (dst, audio.getReadPointer (c), static_cast<size_t> (numSamples) * sizeof (float));
                else
                    std::memset (dst, 0, static_cast<size_t> (numSamples) * sizeof (float));
                inPtrs[static_cast<size_t> (c)] = dst;
            }

            for (int c = 0; c < totalPluginOutputs; ++c)
            {
                float* dst = scratchOut.getWritePointer (c);
                std::memset (dst, 0, static_cast<size_t> (numSamples) * sizeof (float));
                outPtrs[static_cast<size_t> (c)] = dst;
            }

            float** inArr = totalPluginInputs > 0 ? inPtrs.data() : nullptr;
            float** outArr = totalPluginOutputs > 0 ? outPtrs.data() : nullptr;

            if (effect->processReplacing != nullptr)
                effect->processReplacing (effect, inArr, outArr, numSamples);
            else if (effect->processDeprecated != nullptr)
                effect->processDeprecated (effect, inArr, outArr, numSamples);

            // Copy processed audio back to host buffer (handling mono->stereo expansion gracefully)
            if (totalPluginOutputs > 0)
            {
                for (int c = 0; c < hostCh; ++c)
                {
                    const int srcCh = (c < totalPluginOutputs) ? c : (totalPluginOutputs == 1 ? 0 : -1);
                    if (srcCh >= 0)
                        std::memcpy (audio.getWritePointer (c), scratchOut.getReadPointer (srcCh), static_cast<size_t> (numSamples) * sizeof (float));
                    else
                        std::memset (audio.getWritePointer (c), 0, static_cast<size_t> (numSamples) * sizeof (float));
                }
            }

            // Emit any MIDI events produced by the plugin
            if (midiOutCount > 0)
            {
                midi.clear();
                for (size_t i = 0; i < midiOutCount; ++i)
                {
                    const auto& q = midiOutQueue[i];
                    midi.addEvent (q.data, q.size, std::clamp (q.deltaFrames, 0, std::max (0, numSamples - 1)));
                }
            }

            inAudioThread.store (false, std::memory_order_release);
        }

        [[nodiscard]] std::vector<uint8_t> getState() const override
        {
            std::vector<uint8_t> out;
            if (effect == nullptr)
                return out;

            const int32_t curProg = static_cast<int32_t> (dispatch (effect, kEffGetProgram));

            if ((effect->flags & kFlagProgramChunks) != 0)
            {
                void* chunkPtr = nullptr;
                const IntPtr chunkBytes = dispatch (effect, kEffGetChunk, 0, 0, &chunkPtr, 0.0f);
                if (chunkPtr != nullptr && chunkBytes > 0 && chunkBytes <= 64 * 1024 * 1024)
                {
                    out.reserve (24 + static_cast<size_t> (chunkBytes));
                    out.insert (out.end(), { 'T', 'Q', '2', 'C' });
                    appendLE32 (out, 1u);
                    appendLE32 (out, static_cast<uint32_t> (effect->uniqueID));
                    appendLE32 (out, static_cast<uint32_t> (curProg));
                    appendLE32 (out, 0u); // bank chunk
                    appendLE32 (out, static_cast<uint32_t> (chunkBytes));
                    const auto* raw = static_cast<const uint8_t*> (chunkPtr);
                    out.insert (out.end(), raw, raw + static_cast<size_t> (chunkBytes));
                    return out;
                }
            }

            // Parameter-array state fallback
            const uint32_t nParams = static_cast<uint32_t> (vstParams.size());
            out.reserve (20u + static_cast<size_t> (nParams) * 4u);
            out.insert (out.end(), { 'T', 'Q', '2', 'P' });
            appendLE32 (out, 1u);
            appendLE32 (out, static_cast<uint32_t> (effect->uniqueID));
            appendLE32 (out, static_cast<uint32_t> (curProg));
            appendLE32 (out, nParams);
            for (uint32_t i = 0; i < nParams; ++i)
            {
                const float v = (effect->getParameter != nullptr) ? effect->getParameter (effect, static_cast<int32_t> (i)) : 0.0f;
                uint32_t bits = 0;
                std::memcpy (&bits, &v, sizeof (bits));
                appendLE32 (out, bits);
            }
            return out;
        }

        bool setState (std::span<const uint8_t> data) override
        {
            if (effect == nullptr || data.empty())
                return false;

            // 1. Torqwave chunk state ("TQ2C")
            if (data.size() >= 24 && std::memcmp (data.data(), "TQ2C", 4) == 0)
            {
                const int32_t prog = static_cast<int32_t> (readLE32 (data.data() + 12));
                const int32_t isPreset = static_cast<int32_t> (readLE32 (data.data() + 16));
                const uint32_t payloadLen = readLE32 (data.data() + 20);
                if (static_cast<size_t> (payloadLen) > data.size() - 24u)
                    return false;

                if (effect->numPrograms > 0 && prog >= 0 && prog < effect->numPrograms)
                {
                    dispatch (effect, kEffBeginSetProgram);
                    dispatch (effect, kEffSetProgram, 0, prog);
                    dispatch (effect, kEffEndSetProgram);
                }

                std::vector<uint8_t> mutableCopy (data.begin() + 24,
                                                  data.begin() + 24 + static_cast<std::ptrdiff_t> (payloadLen));
                dispatch (effect, kEffSetChunk, isPreset != 0 ? 1 : 0, static_cast<IntPtr> (mutableCopy.size()), mutableCopy.data(), 0.0f);
                syncAllParamsFromPlugin();
                return true;
            }

            // 2. Torqwave parameter state ("TQ2P")
            if (data.size() >= 20 && std::memcmp (data.data(), "TQ2P", 4) == 0)
            {
                const int32_t prog = static_cast<int32_t> (readLE32 (data.data() + 12));
                const uint32_t count = readLE32 (data.data() + 16);
                if (20u + static_cast<size_t> (count) * 4u > data.size())
                    return false;

                if (effect->numPrograms > 0 && prog >= 0 && prog < effect->numPrograms)
                {
                    dispatch (effect, kEffBeginSetProgram);
                    dispatch (effect, kEffSetProgram, 0, prog);
                    dispatch (effect, kEffEndSetProgram);
                }

                const uint32_t limit = std::min<uint32_t> (count, static_cast<uint32_t> (vstParams.size()));
                for (uint32_t i = 0; i < limit; ++i)
                {
                    const uint32_t bits = readLE32 (data.data() + 20 + i * 4);
                    float v = 0.0f;
                    std::memcpy (&v, &bits, sizeof (v));
                    if (std::isfinite (v))
                        vstParams[i]->setNormalized (std::clamp (v, 0.0f, 1.0f));
                }
                return true;
            }

            // 3. Standard .fxb / .fxp ("CcnK") bank/preset format (including FL Fruity Wrapper VST2 chunks)
            if (data.size() >= 28 && std::memcmp (data.data(), "CcnK", 4) == 0)
            {
                const uint32_t fxMagic = readBE32 (data.data() + 8);
                constexpr uint32_t kFBCh = 0x46424368u; // 'FBCh' opaque bank chunk
                constexpr uint32_t kFPCh = 0x46504368u; // 'FPCh' opaque preset chunk
                constexpr uint32_t kFxCk = 0x4678436bu; // 'FxCk' regular preset params

                if (fxMagic == kFBCh && data.size() >= 160)
                {
                    const uint32_t chunkLen = readBE32 (data.data() + 156);
                    if (static_cast<size_t> (chunkLen) <= data.size() - 160u)
                    {
                        std::vector<uint8_t> mutableCopy (data.begin() + 160,
                                                          data.begin() + 160 + static_cast<std::ptrdiff_t> (chunkLen));
                        dispatch (effect, kEffSetChunk, 0, static_cast<IntPtr> (mutableCopy.size()), mutableCopy.data(), 0.0f);
                        syncAllParamsFromPlugin();
                        return true;
                    }
                }
                else if (fxMagic == kFPCh && data.size() >= 60)
                {
                    const uint32_t chunkLen = readBE32 (data.data() + 56);
                    if (static_cast<size_t> (chunkLen) <= data.size() - 60u)
                    {
                        std::vector<uint8_t> mutableCopy (data.begin() + 60,
                                                          data.begin() + 60 + static_cast<std::ptrdiff_t> (chunkLen));
                        dispatch (effect, kEffSetChunk, 1, static_cast<IntPtr> (mutableCopy.size()), mutableCopy.data(), 0.0f);
                        syncAllParamsFromPlugin();
                        return true;
                    }
                }
                else if (fxMagic == kFxCk && data.size() >= 56)
                {
                    const uint32_t count = readBE32 (data.data() + 24);
                    if (56u + static_cast<size_t> (count) * 4u <= data.size())
                    {
                        const uint32_t limit = std::min<uint32_t> (count, static_cast<uint32_t> (vstParams.size()));
                        for (uint32_t i = 0; i < limit; ++i)
                        {
                            const float v = readBEFloat (data.data() + 56 + i * 4);
                            if (std::isfinite (v))
                                vstParams[i]->setNormalized (std::clamp (v, 0.0f, 1.0f));
                        }
                        return true;
                    }
                }
            }

            // 4. Raw chunk fallback (e.g. raw Fruity Wrapper VST2 chunk)
            if ((effect->flags & kFlagProgramChunks) != 0)
            {
                std::vector<uint8_t> mutableCopy (data.begin(), data.end());
                dispatch (effect, kEffSetChunk, 0, static_cast<IntPtr> (mutableCopy.size()), mutableCopy.data(), 0.0f);
                syncAllParamsFromPlugin();
                return true;
            }

            return false;
        }

        //======================================================================
        // Native GUI embedding hooks (macOS NSView*, Windows HWND, Linux X11 Window)
        [[nodiscard]] bool hasNativeEditor() const noexcept override
        {
            return effect != nullptr && ((effect->flags & kFlagHasEditor) != 0);
        }

        [[nodiscard]] bool needsWindowBeforeAttach() const noexcept override
        {
           #if defined(__APPLE__)
            return true;
           #else
            return false;
           #endif
        }

        void* createNativeEditorView (void* parentNativeView, int& widthOut, int& heightOut) override
        {
            if (! hasNativeEditor() || parentNativeView == nullptr)
                return nullptr;

            queryEditorRect (widthOut, heightOut);

           #if defined(__APPLE__)
            // Wait until the NSView is attached to an NSWindow before calling effEditOpen.
            return parentNativeView;
           #else
            return openEditorInParent (parentNativeView, widthOut, heightOut) ? parentNativeView : nullptr;
           #endif
        }

        bool attachNativeEditorViewToWindow (void* parentNativeView, int& widthOut, int& heightOut) override
        {
            if (! hasNativeEditor() || parentNativeView == nullptr)
                return false;
            return openEditorInParent (parentNativeView, widthOut, heightOut);
        }

        void idleNativeEditor() override
        {
            if (editorOpen && effect != nullptr)
                dispatch (effect, kEffEditIdle);
        }

        void setNativeEditorResizeCallback (std::function<void (int, int)> cb) override
        {
            std::lock_guard<std::mutex> lk (resizeMutex);
            onResize = std::move (cb);
        }

        void destroyNativeEditorView (void*) override
        {
            {
                std::lock_guard<std::mutex> lk (resizeMutex);
                onResize = nullptr;
            }
            if (editorOpen && effect != nullptr)
            {
                dispatch (effect, kEffEditClose);
                editorOpen = false;
            }
        }

        //======================================================================
        // Plugin-to-host callback implementation
        static IntPtr staticHostCallback (Effect* fx, int32_t opcode, int32_t index, IntPtr value, void* ptr, float opt)
        {
            if (opcode == kHostVersion)
                return 2400;

            Vst2AudioProcessor* self = nullptr;
            if (fx != nullptr && fx->resvd1 != 0)
            {
                self = reinterpret_cast<Vst2AudioProcessor*> (fx->resvd1);
            }
            else if (fx != nullptr)
            {
                std::lock_guard<std::mutex> lk (instanceMapMutex());
                if (auto it = instanceMap().find (fx); it != instanceMap().end())
                    self = it->second;
            }

            if (self == nullptr && gCreationState != nullptr)
            {
                if (opcode == kHostCurrentId)
                    return static_cast<IntPtr> (gCreationState->shellPluginId);
                if (opcode == kHostGetSampleRate)
                    return static_cast<IntPtr> (gCreationState->sampleRate);
                if (opcode == kHostGetBlockSize)
                    return static_cast<IntPtr> (gCreationState->blockSize);
                self = gCreationState->owner;
            }

            if (self != nullptr)
                return self->handleHostCallback (opcode, index, value, ptr, opt);

            // Stateless fallback during scanning
            switch (opcode)
            {
                case kHostGetVendorString:
                    if (ptr) std::strncpy (static_cast<char*> (ptr), "Torqwave", 63);
                    return 1;
                case kHostGetProductString:
                    if (ptr) std::strncpy (static_cast<char*> (ptr), "Torqwave", 63);
                    return 1;
                case kHostGetVendorVersion:
                    return 2600;
                case kHostGetLanguage:
                    return 1; // English
                case kHostCanDo:
                    return handleHostCanDo (static_cast<const char*> (ptr));
                case kHostWantMidi:
                    return 1;
                default:
                    return 0;
            }
        }

    private:
        struct QueuedMidiOut
        {
            uint8_t data[3] {};
            int size = 0;
            int deltaFrames = 0;
        };

        void queryEditorRect (int& widthOut, int& heightOut) const
        {
            Rect* r = nullptr;
            dispatch (effect, kEffEditGetRect, 0, 0, &r, 0.0f);
            if (r != nullptr && r->right > r->left && r->bottom > r->top)
            {
                widthOut = std::clamp (static_cast<int> (r->right - r->left), 120, 4096);
                heightOut = std::clamp (static_cast<int> (r->bottom - r->top), 80, 4096);
            }
        }

        bool openEditorInParent (void* parentNativeView, int& widthOut, int& heightOut)
        {
            if (editorOpen)
                return true;
            dispatch (effect, kEffEditOpen, 0, 0, parentNativeView, 0.0f);
            editorOpen = true;
            queryEditorRect (widthOut, heightOut);
            return true;
        }

        void syncAllParamsFromPlugin()
        {
            if (effect == nullptr || effect->getParameter == nullptr)
                return;
            for (size_t i = 0; i < vstParams.size(); ++i)
                vstParams[i]->syncFromPlugin (effect->getParameter (effect, static_cast<int32_t> (i)));
        }

        void updateTimeInfo() noexcept
        {
            const auto& ph = getPlayHeadInfo();
            std::memset (&timeInfo, 0, sizeof (timeInfo));
            timeInfo.samplePos = static_cast<double> (ph.samplePosition);
            timeInfo.sampleRate = currentRate;
            timeInfo.nanoSeconds = static_cast<double> (
                std::chrono::duration_cast<std::chrono::nanoseconds> (
                    std::chrono::steady_clock::now().time_since_epoch()).count());
            timeInfo.ppqPos = ph.ppqPosition;
            timeInfo.tempo = ph.bpm > 0.0 ? ph.bpm : 120.0;
            timeInfo.barStartPos = ph.hasBarPosition ? ph.barPositionMusic : std::floor (ph.ppqPosition / std::max (1, ph.timeSigNumerator)) * std::max (1, ph.timeSigNumerator);
            timeInfo.cycleStartPos = ph.hasCyclePoints ? ph.cycleStartMusic : 0.0;
            timeInfo.cycleEndPos = ph.hasCyclePoints ? ph.cycleEndMusic : 0.0;
            timeInfo.timeSigNumerator = std::max (1, ph.timeSigNumerator);
            timeInfo.timeSigDenominator = std::max (1, ph.timeSigDenominator);

            int32_t flags = kTimeNanosValid | kTimePpqPosValid | kTimeTempoValid | kTimeBarsValid | kTimeTimeSigValid;
            if (ph.isPlaying)
                flags |= kTimeTransportPlaying;
            if (ph.isLooping)
                flags |= kTimeTransportCycleActive;
            if (ph.hasCyclePoints)
                flags |= kTimeCyclePosValid;
            if (ph.isPlaying != lastPlayingState)
            {
                flags |= kTimeTransportChanged;
                lastPlayingState = ph.isPlaying;
            }
            timeInfo.flags = flags;
        }

        IntPtr handleHostCallback (int32_t opcode, int32_t index, IntPtr value, void* ptr, float opt)
        {
            switch (opcode)
            {
                case kHostVersion:
                    return 2400;

                case kHostCurrentId:
                    return static_cast<IntPtr> (shellPluginId);

                case kHostAutomate:
                    if (index >= 0 && static_cast<size_t> (index) < vstParams.size())
                    {
                        const float norm = std::clamp (opt, 0.0f, 1.0f);
                        vstParams[static_cast<size_t> (index)]->syncFromPlugin (norm);
                        if (onParameterValueChanged)
                            onParameterValueChanged (index, norm);
                    }
                    return 0;

                case kHostBeginEdit:
                    if (onParameterGestureChanged && index >= 0)
                        onParameterGestureChanged (index, true);
                    return 1;

                case kHostEndEdit:
                    if (onParameterGestureChanged && index >= 0)
                        onParameterGestureChanged (index, false);
                    return 1;

                case kHostWantMidi:
                    wantMidiFlag.store (true, std::memory_order_relaxed);
                    wantsMidiIn = true;
                    return 1;

                case kHostGetTime:
                    return reinterpret_cast<IntPtr> (&timeInfo);

                case kHostProcessEvents:
                    if (ptr != nullptr)
                    {
                        const auto* evs = static_cast<const Events*> (ptr);
                        const int32_t n = std::clamp (evs->numEvents, 0, 256);
                        for (int32_t i = 0; i < n; ++i)
                        {
                            const Event* e = evs->events[i];
                            if (e == nullptr || e->type != kEventMidi)
                                continue;
                            const auto* me = reinterpret_cast<const MidiEvent*> (e);
                            const uint8_t status = static_cast<uint8_t> (me->midiData[0]);
                            if ((status & 0x80u) == 0)
                                continue;
                            const uint8_t type = status & 0xf0u;
                            int sz = 3;
                            if (type == 0xc0u || type == 0xd0u) sz = 2;
                            else if (status >= 0xf8u) sz = 1;

                            QueuedMidiOut q;
                            q.data[0] = status;
                            q.data[1] = static_cast<uint8_t> (me->midiData[1]);
                            q.data[2] = static_cast<uint8_t> (me->midiData[2]);
                            q.size = sz;
                            q.deltaFrames = me->deltaFrames;
                            if (midiOutCount < midiOutQueue.size())
                                midiOutQueue[midiOutCount++] = q;
                            else if (midiOutQueue.size() < 256)
                            {
                                midiOutQueue.push_back (q);
                                ++midiOutCount;
                            }
                        }
                    }
                    return 1;

                case kHostIOChanged:
                    if (effect != nullptr)
                    {
                        const int newLat = std::max (0, static_cast<int> (effect->initialDelay));
                        setLatencySamples (newLat);
                        if (onLatencyChanged)
                            onLatencyChanged (newLat);
                    }
                    return 1;

                case kHostSizeWindow:
                {
                    const int nw = std::clamp (static_cast<int> (index), 120, 4096);
                    const int nh = std::clamp (static_cast<int> (value), 80, 4096);
                    std::function<void (int, int)> cb;
                    {
                        std::lock_guard<std::mutex> lk (resizeMutex);
                        cb = onResize;
                    }
                    if (cb)
                        cb (nw, nh);
                    return 1;
                }

                case kHostGetSampleRate:
                    return static_cast<IntPtr> (currentRate);

                case kHostGetBlockSize:
                    return static_cast<IntPtr> (currentBlockSize);

                case kHostGetInputLatency:
                case kHostGetOutputLatency:
                    return 0;

                case kHostGetCurrentProcessLevel:
                    return inAudioThread.load (std::memory_order_acquire) ? 2 : 1; // 2=realtime, 1=GUI

                case kHostGetAutomationState:
                    return 1; // off/read-capable

                case kHostGetVendorString:
                    if (ptr) std::strncpy (static_cast<char*> (ptr), "Torqwave", 63);
                    return 1;

                case kHostGetProductString:
                    if (ptr) std::strncpy (static_cast<char*> (ptr), "Torqwave", 63);
                    return 1;

                case kHostGetVendorVersion:
                    return 2600;

                case kHostCanDo:
                    return handleHostCanDo (static_cast<const char*> (ptr));

                case kHostGetLanguage:
                    return 1; // English

                case kHostUpdateDisplay:
                    syncAllParamsFromPlugin();
                    return 1;

                case kHostIdle:
                    return 0;

                default:
                    return 0;
            }
        }

        std::shared_ptr<LoadedVst2Module> module;
        Effect* effect = nullptr;
        int32_t shellPluginId = 0;
        std::string pluginName;
        double currentRate = 48000.0;
        int currentBlockSize = 512;
        bool active = false;
        bool editorOpen = false;
        bool isSynthPlugin = false;
        bool wantsMidiIn = false;
        bool producesMidiOut = false;
        bool lastPlayingState = false;
        std::atomic<bool> wantMidiFlag { false };
        std::atomic<bool> inAudioThread { false };

        int totalPluginInputs = 2;
        int totalPluginOutputs = 2;
        int mainInputs = 2;
        int mainOutputs = 2;
        int sidechainInputs = 0;

        std::vector<Vst2Parameter*> vstParams;
        AudioBuffer<float> scratchIn;
        AudioBuffer<float> scratchOut;
        std::vector<float*> inPtrs;
        std::vector<float*> outPtrs;
        std::vector<MidiEvent> midiInStorage;
        std::vector<uint8_t> midiEventsHeaderBytes;
        std::vector<QueuedMidiOut> midiOutQueue;
        size_t midiOutCount = 0;
        TimeInfo timeInfo {};

        std::mutex resizeMutex;
        std::function<void (int, int)> onResize;
    };

    // Helper for scanning a single opened Effect* (or shell sub-plugin)
    Vst2PluginInfo describeEffect (Effect* fx, const std::filesystem::path& path, int32_t shellId, const std::string& fallbackName)
    {
        Vst2PluginInfo info;
        info.binaryPath = path;
        info.uniqueId = fx->uniqueID;
        info.shellPluginId = shellId;
        info.version = static_cast<int32_t> (dispatch (fx, kEffGetVendorVersion));
        if (info.version == 0)
            info.version = fx->version;

        info.name = readPluginString (fx, kEffGetEffectName);
        if (info.name.empty())
            info.name = readPluginString (fx, kEffGetProductString);
        if (info.name.empty())
            info.name = fallbackName;
        if (info.name.empty())
            info.name = path.stem().string();

        info.vendor = readPluginString (fx, kEffGetVendorString);
        const int32_t cat = static_cast<int32_t> (dispatch (fx, kEffGetPlugCategory));
        info.isInstrument = ((fx->flags & kFlagIsSynth) != 0) || (cat == kCategorySynth);
        info.category = categoryNameFor (cat, info.isInstrument);
        info.numInputs = std::max (0, static_cast<int> (fx->numInputs));
        info.numOutputs = std::max (0, static_cast<int> (fx->numOutputs));
        info.numParams = std::max (0, static_cast<int> (fx->numParams));
        info.hasEditor = (fx->flags & kFlagHasEditor) != 0;
        info.usesChunks = (fx->flags & kFlagProgramChunks) != 0;
        return info;
    }
}

//==============================================================================
std::vector<Vst2PluginInfo> scanVst2Plugin (const std::filesystem::path& pluginPath, std::string* errorOut)
{
    std::vector<Vst2PluginInfo> out;
    auto mod = loadVst2Module (pluginPath, errorOut);
    if (mod == nullptr || mod->entryPoint == nullptr)
        return out;

    CreationState cs { nullptr, 0, 48000.0, 512 };
    CreationState* prev = gCreationState;
    gCreationState = &cs;
    Effect* fx = mod->entryPoint (&Vst2AudioProcessor::staticHostCallback);
    gCreationState = prev;

    if (fx == nullptr || fx->magic != kEffectMagic)
    {
        if (errorOut) *errorOut = "Binary did not return a valid VST2 Effect structure";
        return out;
    }

    dispatch (fx, kEffOpen);
    const int32_t cat = static_cast<int32_t> (dispatch (fx, kEffGetPlugCategory));

    if (cat == kCategoryShell)
    {
        // Enumerate sub-plugins inside a VST2 shell bundle
        std::vector<std::pair<int32_t, std::string>> subPlugins;
        for (int guard = 0; guard < 1024; ++guard)
        {
            char nameBuf[256] {};
            const int32_t subId = static_cast<int32_t> (dispatch (fx, kEffShellGetNextPlugin, 0, 0, nameBuf, 0.0f));
            if (subId == 0)
                break;
            nameBuf[sizeof (nameBuf) - 1] = '\0';
            subPlugins.emplace_back (subId, std::string (nameBuf));
        }
        dispatch (fx, kEffClose);

        for (const auto& [subId, subName] : subPlugins)
        {
            CreationState subCs { nullptr, subId, 48000.0, 512 };
            gCreationState = &subCs;
            Effect* subFx = mod->entryPoint (&Vst2AudioProcessor::staticHostCallback);
            gCreationState = prev;
            if (subFx != nullptr && subFx->magic == kEffectMagic)
            {
                dispatch (subFx, kEffOpen);
                out.push_back (describeEffect (subFx, pluginPath, subId, subName));
                dispatch (subFx, kEffClose);
            }
        }
        return out;
    }

    out.push_back (describeEffect (fx, pluginPath, 0, pluginPath.stem().string()));
    dispatch (fx, kEffClose);
    return out;
}

std::unique_ptr<AudioProcessor> instantiateVst2Plugin (const Vst2PluginInfo& info,
                                                       double sampleRate,
                                                       int maxBlockSize,
                                                       std::string* errorOut)
{
    auto mod = loadVst2Module (info.binaryPath, errorOut);
    if (mod == nullptr)
        return nullptr;

    auto proc = std::make_unique<Vst2AudioProcessor> (std::move (mod), info.shellPluginId, sampleRate, maxBlockSize);
    if (! proc->initialise (errorOut))
        return nullptr;

    return proc;
}

std::unique_ptr<AudioProcessor> instantiateVst2FromEntry (void* entryPointFn,
                                                          int32_t shellPluginId,
                                                          double sampleRate,
                                                          int maxBlockSize,
                                                          std::string* errorOut)
{
    if (entryPointFn == nullptr)
    {
        if (errorOut) *errorOut = "Null VST2 entry point";
        return nullptr;
    }

    auto mod = std::make_shared<LoadedVst2Module>();
    mod->entryPoint = reinterpret_cast<EntryPoint> (entryPointFn);
    mod->ownsHandle = false;

    auto proc = std::make_unique<Vst2AudioProcessor> (std::move (mod), shellPluginId, sampleRate, maxBlockSize);
    if (! proc->initialise (errorOut))
        return nullptr;

    return proc;
}

void shutdownVst2Modules()
{
    std::lock_guard<std::mutex> lk (moduleCacheMutex());
    moduleCache().clear();
}
}
