#include "tq/AudioGraph.h"
#include "tq/Turtle.h"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <sstream>

#if defined(_WIN32)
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
    // Minimal standard LV2 C ABI structs (open LV2 specification: http://lv2plug.in/ns/lv2core)
    struct Lv2Feature
    {
        const char* URI;
        void* data;
    };

    using Lv2Handle = void*;

    struct Lv2Descriptor
    {
        const char* URI;
        Lv2Handle (*instantiate) (const Lv2Descriptor* descriptor, double sample_rate,
                                  const char* bundle_path, const Lv2Feature* const* features);
        void (*connect_port) (Lv2Handle instance, uint32_t port, void* data_location);
        void (*activate) (Lv2Handle instance);
        void (*run) (Lv2Handle instance, uint32_t sample_count);
        void (*deactivate) (Lv2Handle instance);
        void (*cleanup) (Lv2Handle instance);
        const void* (*extension_data) (const char* uri);
    };

    using Lv2DescriptorFn = const Lv2Descriptor* (*) (uint32_t index);

    std::string readFileUtf8 (const std::filesystem::path& p)
    {
        std::ifstream in (p, std::ios::binary);
        if (! in) return {};
        std::ostringstream ss;
        ss << in.rdbuf();
        return ss.str();
    }

    std::string stripFileScheme (std::string_view iri, const std::filesystem::path& bundleDir)
    {
        const std::string base = "file://" + bundleDir.string() + "/";
        if (iri.starts_with (base))
            return std::string (iri.substr (base.size()));
        if (iri.starts_with ("file://"))
            return std::string (iri.substr (7));
        return std::string (iri);
    }

    float parseFloatOr (const std::string& s, float fallback) noexcept
    {
        if (s.empty()) return fallback;
        char* end = nullptr;
        const float v = std::strtof (s.c_str(), &end);
        return (end != s.c_str()) ? v : fallback;
    }

    class Lv2PluginProcessor final : public AudioProcessor
    {
    public:
        Lv2PluginInfo info;
        void* libHandle = nullptr;
        const Lv2Descriptor* desc = nullptr;
        Lv2Handle instance = nullptr;
        bool active = false;

        std::vector<float> controlValues;
        std::vector<int> controlPortToParam;
        std::vector<int> audioInPorts;
        std::vector<int> audioOutPorts;
        std::vector<float> dummySilence;

        ~Lv2PluginProcessor() override
        {
            if (instance != nullptr && desc != nullptr)
            {
                if (active && desc->deactivate != nullptr)
                    desc->deactivate (instance);
                if (desc->cleanup != nullptr)
                    desc->cleanup (instance);
            }
           #if defined(_WIN32)
            if (libHandle != nullptr) FreeLibrary (static_cast<HMODULE> (libHandle));
           #else
            if (libHandle != nullptr) dlclose (libHandle);
           #endif
        }

        std::string getName() const override { return info.name.empty() ? info.uri : info.name; }
        int getNumInputChannels() const noexcept override  { return static_cast<int> (audioInPorts.size()); }
        int getNumOutputChannels() const noexcept override { return static_cast<int> (audioOutPorts.size()); }

        void prepareToPlay (double, int maxBlockSize) override
        {
            dummySilence.assign (static_cast<size_t> (max (64, maxBlockSize)), 0.0f);
            if (! active && instance && desc && desc->activate)
            {
                desc->activate (instance);
                active = true;
            }
        }

        void releaseResources() override
        {
            if (active && instance && desc && desc->deactivate)
            {
                desc->deactivate (instance);
                active = false;
            }
        }

        void processBlock (AudioBuffer<float>& audio, MidiBuffer&) override
        {
            if (! instance || ! desc || ! desc->run || ! desc->connect_port)
                return;

            const int n = audio.getNumSamples();
            if (static_cast<int> (dummySilence.size()) < n)
                dummySilence.assign (static_cast<size_t> (n), 0.0f);

            // Sync control parameters -> controlValues[]
            for (size_t i = 0; i < info.ports.size(); ++i)
            {
                if (info.ports[i].isControl && info.ports[i].isInput && controlPortToParam[i] >= 0)
                    controlValues[i] = params[static_cast<size_t> (controlPortToParam[i])]->getValue();
            }

            // Connect audio input & output ports
            for (size_t i = 0; i < audioInPorts.size(); ++i)
            {
                float* ptr = (static_cast<int> (i) < audio.getNumChannels())
                                 ? audio.getWritePointer (static_cast<int> (i))
                                 : dummySilence.data();
                desc->connect_port (instance, static_cast<uint32_t> (audioInPorts[i]), ptr);
            }
            for (size_t i = 0; i < audioOutPorts.size(); ++i)
            {
                float* ptr = (static_cast<int> (i) < audio.getNumChannels())
                                 ? audio.getWritePointer (static_cast<int> (i))
                                 : dummySilence.data();
                desc->connect_port (instance, static_cast<uint32_t> (audioOutPorts[i]), ptr);
            }

            desc->run (instance, static_cast<uint32_t> (n));
        }

        void setupParameters()
        {
            controlValues.resize (info.ports.size(), 0.0f);
            controlPortToParam.assign (info.ports.size(), -1);

            for (size_t i = 0; i < info.ports.size(); ++i)
            {
                const auto& p = info.ports[i];
                if (p.isAudio)
                {
                    if (p.isInput)  audioInPorts.push_back (p.index);
                    if (p.isOutput) audioOutPorts.push_back (p.index);
                }
                else if (p.isControl)
                {
                    controlValues[i] = p.defaultValue;
                    if (p.isInput)
                    {
                        controlPortToParam[i] = static_cast<int> (params.size());
                        addParameter (std::make_unique<AudioParameter> (
                            p.symbol, p.name.empty() ? p.symbol : p.name, p.minValue, p.maxValue, p.defaultValue));
                    }
                    if (desc && desc->connect_port && instance)
                        desc->connect_port (instance, static_cast<uint32_t> (p.index), &controlValues[i]);
                }
            }
        }
    };
}

std::vector<Lv2PluginInfo> scanLv2Bundle (const std::filesystem::path& bundleDir, std::string* errorOut)
{
    std::vector<Lv2PluginInfo> results;
    const auto manifestPath = bundleDir / "manifest.ttl";
    if (! std::filesystem::exists (manifestPath))
    {
        if (errorOut) *errorOut = "Missing LV2 manifest.ttl";
        return results;
    }

    const std::string baseIri = "file://" + bundleDir.string() + "/";
    RdfGraph graph;
    if (! graph.parseTurtle (readFileUtf8 (manifestPath), baseIri, errorOut))
        return results;

    constexpr std::string_view kRdfType   = "http://www.w3.org/1999/02/22-rdf-syntax-ns#type";
    constexpr std::string_view kLv2Plugin = "http://lv2plug.in/ns/lv2core#Plugin";
    constexpr std::string_view kLv2Binary = "http://lv2plug.in/ns/lv2core#binary";
    constexpr std::string_view kSeeAlso   = "http://www.w3.org/2000/01/rdf-schema#seeAlso";
    constexpr std::string_view kDoapName  = "http://usefulinc.com/ns/doap#name";
    constexpr std::string_view kLv2Port   = "http://lv2plug.in/ns/lv2core#port";
    constexpr std::string_view kLv2Index  = "http://lv2plug.in/ns/lv2core#index";
    constexpr std::string_view kLv2Symbol = "http://lv2plug.in/ns/lv2core#symbol";
    constexpr std::string_view kLv2Name   = "http://lv2plug.in/ns/lv2core#name";
    constexpr std::string_view kLv2Def    = "http://lv2plug.in/ns/lv2core#default";
    constexpr std::string_view kLv2Min    = "http://lv2plug.in/ns/lv2core#minimum";
    constexpr std::string_view kLv2Max    = "http://lv2plug.in/ns/lv2core#maximum";
    constexpr std::string_view kAudioPort = "http://lv2plug.in/ns/lv2core#AudioPort";
    constexpr std::string_view kCtrlPort  = "http://lv2plug.in/ns/lv2core#ControlPort";
    constexpr std::string_view kInPort    = "http://lv2plug.in/ns/lv2core#InputPort";
    constexpr std::string_view kOutPort   = "http://lv2plug.in/ns/lv2core#OutputPort";

    const auto pluginUris = graph.findSubjects (kRdfType, kLv2Plugin);
    for (const auto& uri : pluginUris)
    {
        for (const auto& seeAlso : graph.findObjects (uri, kSeeAlso))
        {
            const std::filesystem::path extra = bundleDir / stripFileScheme (seeAlso.value, bundleDir);
            if (std::filesystem::exists (extra))
                graph.parseTurtle (readFileUtf8 (extra), baseIri, nullptr);
        }

        Lv2PluginInfo info;
        info.uri = uri;
        info.name = graph.findFirstValue (uri, kDoapName);
        info.bundleDir = bundleDir;

        const std::string binIri = graph.findFirstValue (uri, kLv2Binary);
        if (! binIri.empty())
            info.binaryPath = bundleDir / stripFileScheme (binIri, bundleDir);

        for (const auto& portObj : graph.findObjects (uri, kLv2Port))
        {
            Lv2PluginInfo::Port port;
            port.index  = std::atoi (graph.findFirstValue (portObj.value, kLv2Index).c_str());
            port.symbol = graph.findFirstValue (portObj.value, kLv2Symbol);
            port.name   = graph.findFirstValue (portObj.value, kLv2Name);
            port.minValue     = parseFloatOr (graph.findFirstValue (portObj.value, kLv2Min), 0.0f);
            port.maxValue     = parseFloatOr (graph.findFirstValue (portObj.value, kLv2Max), 1.0f);
            port.defaultValue = parseFloatOr (graph.findFirstValue (portObj.value, kLv2Def), port.minValue);

            for (const auto& typeTerm : graph.findObjects (portObj.value, kRdfType))
            {
                if (typeTerm.value == kAudioPort) port.isAudio = true;
                if (typeTerm.value == kCtrlPort)  port.isControl = true;
                if (typeTerm.value == kInPort)    port.isInput = true;
                if (typeTerm.value == kOutPort)   port.isOutput = true;
            }
            info.ports.push_back (std::move (port));
        }

        std::sort (info.ports.begin(), info.ports.end(), [] (const auto& a, const auto& b) { return a.index < b.index; });
        results.push_back (std::move (info));
    }

    return results;
}

std::unique_ptr<AudioProcessor> instantiateLv2Plugin (const Lv2PluginInfo& info,
                                                      double sampleRate,
                                                      std::string* errorOut)
{
    if (info.binaryPath.empty() || ! std::filesystem::exists (info.binaryPath))
    {
        if (errorOut) *errorOut = "LV2 binary not found: " + info.binaryPath.string();
        return nullptr;
    }

    void* lib = nullptr;
    Lv2DescriptorFn getDesc = nullptr;
   #if defined(_WIN32)
    lib = LoadLibraryA (info.binaryPath.string().c_str());
    if (lib) getDesc = reinterpret_cast<Lv2DescriptorFn> (GetProcAddress (static_cast<HMODULE> (lib), "lv2_descriptor"));
   #else
    lib = dlopen (info.binaryPath.string().c_str(), RTLD_LOCAL | RTLD_NOW);
    if (lib) getDesc = reinterpret_cast<Lv2DescriptorFn> (dlsym (lib, "lv2_descriptor"));
   #endif

    if (! lib || ! getDesc)
    {
        if (errorOut) *errorOut = "Could not load lv2_descriptor symbol";
       #if !defined(_WIN32)
        if (lib) dlclose (lib);
       #else
        if (lib) FreeLibrary (static_cast<HMODULE> (lib));
       #endif
        return nullptr;
    }

    const Lv2Descriptor* matched = nullptr;
    for (uint32_t i = 0; ; ++i)
    {
        const Lv2Descriptor* d = getDesc (i);
        if (! d) break;
        if (d->URI && info.uri == d->URI)
        {
            matched = d;
            break;
        }
    }

    if (! matched || ! matched->instantiate)
    {
        if (errorOut) *errorOut = "LV2 descriptor URI not found in binary";
       #if !defined(_WIN32)
        dlclose (lib);
       #else
        FreeLibrary (static_cast<HMODULE> (lib));
       #endif
        return nullptr;
    }

    const Lv2Feature* emptyFeatures[1] = { nullptr };
    const std::string bundleStr = info.bundleDir.string() + "/";
    Lv2Handle handle = matched->instantiate (matched, sampleRate > 0.0 ? sampleRate : 48000.0,
                                             bundleStr.c_str(), emptyFeatures);
    if (! handle)
    {
        if (errorOut) *errorOut = "LV2 instantiate() returned null";
       #if !defined(_WIN32)
        dlclose (lib);
       #else
        FreeLibrary (static_cast<HMODULE> (lib));
       #endif
        return nullptr;
    }

    auto proc = std::make_unique<Lv2PluginProcessor>();
    proc->info = info;
    proc->libHandle = lib;
    proc->desc = matched;
    proc->instance = handle;
    proc->setupParameters();
    proc->prepareToPlay (sampleRate > 0.0 ? sampleRate : 48000.0, 512);
    return proc;
}
}
