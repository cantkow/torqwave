#include "tq/AudioGraph.h"
#include "tq/Turtle.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <mutex>
#include <sstream>
#include <unordered_map>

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
    // Minimal standard LV2 C ABI structs (open LV2 specification: lv2core, urid, atom, midi, state)
    using Lv2Urid = uint32_t;
    using Lv2Handle = void*;

    struct Lv2Feature
    {
        const char* URI;
        void* data;
    };

    struct Lv2UridMap
    {
        void* handle;
        Lv2Urid (*map) (void* handle, const char* uri);
    };

    struct Lv2UridUnmap
    {
        void* handle;
        const char* (*unmap) (void* handle, Lv2Urid urid);
    };

    struct Lv2Atom
    {
        uint32_t size;
        uint32_t type;
    };

    struct Lv2AtomSequenceBody
    {
        uint32_t unit;
        uint32_t pad;
    };

    struct Lv2AtomSequence
    {
        Lv2Atom atom;
        Lv2AtomSequenceBody body;
    };

    struct Lv2AtomEvent
    {
        int64_t frames;
        Lv2Atom body;
    };

    using Lv2StateStoreFn = int (*)(void* handle, uint32_t key, const void* value, size_t size, uint32_t type, uint32_t flags);
    using Lv2StateRetrieveFn = const void* (*)(void* handle, uint32_t key, size_t* size, uint32_t* type, uint32_t* flags);

    struct Lv2StateInterface
    {
        int (*save) (Lv2Handle instance, Lv2StateStoreFn store, void* handle, uint32_t flags, const Lv2Feature* const* features);
        int (*restore) (Lv2Handle instance, Lv2StateRetrieveFn retrieve, void* handle, uint32_t flags, const Lv2Feature* const* features);
    };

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

    struct UridRegistry
    {
        std::mutex mutex;
        std::unordered_map<std::string, Lv2Urid> uriToId;
        std::vector<std::string> idToUri { "" }; // 0 = invalid

        Lv2Urid map (const char* uri)
        {
            if (! uri) return 0;
            std::lock_guard<std::mutex> lock (mutex);
            auto it = uriToId.find (uri);
            if (it != uriToId.end()) return it->second;
            const Lv2Urid id = static_cast<Lv2Urid> (idToUri.size());
            idToUri.emplace_back (uri);
            uriToId[idToUri.back()] = id;
            return id;
        }

        const char* unmap (Lv2Urid id)
        {
            std::lock_guard<std::mutex> lock (mutex);
            if (id == 0 || id >= idToUri.size()) return nullptr;
            return idToUri[id].c_str();
        }
    };

    Lv2Urid staticUridMap (void* handle, const char* uri)
    {
        return static_cast<UridRegistry*> (handle)->map (uri);
    }

    const char* staticUridUnmap (void* handle, Lv2Urid urid)
    {
        return static_cast<UridRegistry*> (handle)->unmap (urid);
    }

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

    void writeU32 (std::vector<uint8_t>& out, uint32_t v)
    {
        out.push_back (static_cast<uint8_t> (v & 0xff));
        out.push_back (static_cast<uint8_t> ((v >> 8) & 0xff));
        out.push_back (static_cast<uint8_t> ((v >> 16) & 0xff));
        out.push_back (static_cast<uint8_t> ((v >> 24) & 0xff));
    }

    uint32_t readU32 (std::span<const uint8_t> b, size_t& pos)
    {
        if (pos + 4 > b.size()) return 0;
        const uint32_t v = static_cast<uint32_t> (b[pos])
                         | (static_cast<uint32_t> (b[pos + 1]) << 8)
                         | (static_cast<uint32_t> (b[pos + 2]) << 16)
                         | (static_cast<uint32_t> (b[pos + 3]) << 24);
        pos += 4;
        return v;
    }

    struct StateEntry
    {
        std::string keyUri;
        std::string typeUri;
        uint32_t flags = 0;
        std::vector<uint8_t> data;
    };

    class Lv2PluginProcessor final : public AudioProcessor
    {
    public:
        Lv2PluginInfo info;
        void* libHandle = nullptr;
        const Lv2Descriptor* desc = nullptr;
        Lv2Handle instance = nullptr;
        bool active = false;

        std::unique_ptr<UridRegistry> urids = std::make_unique<UridRegistry>();
        Lv2UridMap uridMapFeature {};
        Lv2UridUnmap uridUnmapFeature {};
        Lv2Feature featMap {};
        Lv2Feature featUnmap {};
        const Lv2Feature* featureList[3] { nullptr, nullptr, nullptr };

        Lv2Urid uridAtomSequence = 0;
        Lv2Urid uridMidiEvent = 0;

        std::vector<float> controlValues;
        std::vector<int> controlPortToParam;
        std::vector<int> audioInPorts;
        std::vector<int> audioOutPorts;
        std::vector<int> atomInPorts;
        std::vector<int> atomOutPorts;
        std::vector<std::vector<uint8_t>> atomBuffers;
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
        bool acceptsMidi() const noexcept override         { return ! atomInPorts.empty(); }
        bool producesMidi() const noexcept override        { return ! atomOutPorts.empty(); }
        bool isMidiEffect() const noexcept override        { return audioInPorts.empty() && audioOutPorts.empty() && ! atomOutPorts.empty(); }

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

        void reset() override
        {
            if (active && instance && desc)
            {
                if (desc->deactivate) desc->deactivate (instance);
                if (desc->activate)   desc->activate (instance);
            }
        }

        void processBlock (AudioBuffer<float>& audio, MidiBuffer& midi) override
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

            // Fill LV2_Atom_Sequence input ports with incoming MIDI messages
            for (size_t ai = 0; ai < atomInPorts.size(); ++ai)
            {
                auto& buf = atomBuffers[ai];
                auto* seq = reinterpret_cast<Lv2AtomSequence*> (buf.data());
                seq->atom.type = uridAtomSequence;
                seq->atom.size = sizeof (Lv2AtomSequenceBody);
                seq->body.unit = 0;
                seq->body.pad  = 0;

                size_t writeOff = sizeof (Lv2AtomSequence);
                for (const auto& ev : midi)
                {
                    const int rawSz = ev.message.getRawDataSize();
                    const size_t paddedSz = (static_cast<size_t> (rawSz) + 7u) & ~7u;
                    if (writeOff + sizeof (Lv2AtomEvent) + paddedSz > buf.size())
                        break;
                    auto* aev = reinterpret_cast<Lv2AtomEvent*> (buf.data() + writeOff);
                    aev->frames = max (0, ev.samplePosition);
                    aev->body.size = static_cast<uint32_t> (rawSz);
                    aev->body.type = uridMidiEvent;
                    std::memcpy (buf.data() + writeOff + sizeof (Lv2AtomEvent), ev.message.getRawData(), static_cast<size_t> (rawSz));
                    writeOff += sizeof (Lv2AtomEvent) + paddedSz;
                    seq->atom.size = static_cast<uint32_t> (writeOff - sizeof (Lv2Atom));
                }
                desc->connect_port (instance, static_cast<uint32_t> (atomInPorts[ai]), buf.data());
            }

            for (size_t ao = 0; ao < atomOutPorts.size(); ++ao)
            {
                auto& buf = atomBuffers[atomInPorts.size() + ao];
                auto* seq = reinterpret_cast<Lv2AtomSequence*> (buf.data());
                seq->atom.type = uridAtomSequence;
                seq->atom.size = static_cast<uint32_t> (buf.size() - sizeof (Lv2Atom));
                seq->body.unit = 0;
                seq->body.pad  = 0;
                desc->connect_port (instance, static_cast<uint32_t> (atomOutPorts[ao]), buf.data());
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

            // Read latency control output port if plugin reports latency
            for (size_t i = 0; i < info.ports.size(); ++i)
            {
                if (info.ports[i].isControl && ! info.ports[i].isInput
                    && (info.ports[i].symbol == "latency" || info.ports[i].name == "Latency"))
                {
                    const int lat = max (0, roundToInt (controlValues[i]));
                    if (lat != getLatencySamples())
                    {
                        setLatencySamples (lat);
                        if (onLatencyChanged) onLatencyChanged (lat);
                    }
                }
            }

            // Decode LV2_Atom_Sequence MIDI output ports back into MidiBuffer
            if (! atomOutPorts.empty())
            {
                bool decodedAny = false;
                for (size_t ao = 0; ao < atomOutPorts.size(); ++ao)
                {
                    const auto& buf = atomBuffers[atomInPorts.size() + ao];
                    const auto* seq = reinterpret_cast<const Lv2AtomSequence*> (buf.data());
                    const size_t totalBytes = min (buf.size(), static_cast<size_t> (seq->atom.size) + sizeof (Lv2Atom));
                    size_t off = sizeof (Lv2AtomSequence);
                    while (off + sizeof (Lv2AtomEvent) <= totalBytes)
                    {
                        const auto* aev = reinterpret_cast<const Lv2AtomEvent*> (buf.data() + off);
                        const size_t payloadOff = off + sizeof (Lv2AtomEvent);
                        const size_t payloadSz = static_cast<size_t> (aev->body.size);
                        if (payloadOff + payloadSz > totalBytes) break;
                        if (aev->body.type == uridMidiEvent && payloadSz > 0 && payloadSz <= 3)
                        {
                            if (! decodedAny) { midi.clear(); decodedAny = true; }
                            const int pos = clamp (0, max (0, n - 1), static_cast<int> (aev->frames));
                            midi.addEvent (MidiMessage (buf.data() + payloadOff, static_cast<int> (payloadSz)), pos);
                        }
                        const size_t paddedSz = (payloadSz + 7u) & ~7u;
                        off = payloadOff + paddedSz;
                    }
                }
            }
        }

        std::vector<uint8_t> getState() const override
        {
            std::vector<uint8_t> out;
            const char magic[8] = { 'T', 'Q', 'L', 'V', '2', 'S', 'T', '1' };
            out.insert (out.end(), magic, magic + 8);

            // 1. Control input ports
            uint32_t ctrlCount = 0;
            for (size_t i = 0; i < info.ports.size(); ++i)
                if (info.ports[i].isControl && info.ports[i].isInput && controlPortToParam[i] >= 0)
                    ++ctrlCount;
            writeU32 (out, ctrlCount);

            for (size_t i = 0; i < info.ports.size(); ++i)
            {
                if (info.ports[i].isControl && info.ports[i].isInput && controlPortToParam[i] >= 0)
                {
                    const auto& sym = info.ports[i].symbol;
                    writeU32 (out, static_cast<uint32_t> (sym.size()));
                    out.insert (out.end(), sym.begin(), sym.end());
                    const float v = params[static_cast<size_t> (controlPortToParam[i])]->getValue();
                    uint32_t bits = 0;
                    std::memcpy (&bits, &v, 4);
                    writeU32 (out, bits);
                }
            }

            // 2. Optional LV2_State_Interface properties
            std::vector<StateEntry> stateEntries;
            if (desc && desc->extension_data && instance)
            {
                if (auto* st = static_cast<const Lv2StateInterface*> (desc->extension_data ("http://lv2plug.in/ns/ext/state#interface")))
                {
                    if (st->save)
                    {
                        struct SaveCtx { UridRegistry* urids; std::vector<StateEntry>* entries; } ctx { urids.get(), &stateEntries };
                        auto storeFn = [] (void* h, uint32_t key, const void* val, size_t sz, uint32_t type, uint32_t flags) -> int
                        {
                            auto* c = static_cast<SaveCtx*> (h);
                            const char* kUri = c->urids->unmap (key);
                            const char* tUri = c->urids->unmap (type);
                            if (! kUri || ! tUri) return 1;
                            StateEntry e;
                            e.keyUri = kUri;
                            e.typeUri = tUri;
                            e.flags = flags;
                            if (val && sz > 0)
                            {
                                const auto* p = static_cast<const uint8_t*> (val);
                                e.data.assign (p, p + sz);
                            }
                            c->entries->push_back (std::move (e));
                            return 0;
                        };
                        st->save (instance, storeFn, &ctx, 0, featureList);
                    }
                }
            }

            writeU32 (out, static_cast<uint32_t> (stateEntries.size()));
            for (const auto& e : stateEntries)
            {
                writeU32 (out, static_cast<uint32_t> (e.keyUri.size()));
                out.insert (out.end(), e.keyUri.begin(), e.keyUri.end());
                writeU32 (out, static_cast<uint32_t> (e.typeUri.size()));
                out.insert (out.end(), e.typeUri.begin(), e.typeUri.end());
                writeU32 (out, e.flags);
                writeU32 (out, static_cast<uint32_t> (e.data.size()));
                out.insert (out.end(), e.data.begin(), e.data.end());
            }

            return out;
        }

        bool setState (std::span<const uint8_t> blob) override
        {
            if (blob.size() < 12 || std::memcmp (blob.data(), "TQLV2ST1", 8) != 0)
                return false;

            size_t pos = 8;
            const uint32_t ctrlCount = readU32 (blob, pos);
            for (uint32_t c = 0; c < ctrlCount; ++c)
            {
                const uint32_t symLen = readU32 (blob, pos);
                if (pos + symLen + 4 > blob.size()) return false;
                std::string sym (reinterpret_cast<const char*> (blob.data() + pos), symLen);
                pos += symLen;
                const uint32_t bits = readU32 (blob, pos);
                float v = 0.0f;
                std::memcpy (&v, &bits, 4);

                for (size_t i = 0; i < info.ports.size(); ++i)
                {
                    if (info.ports[i].symbol == sym && controlPortToParam[i] >= 0)
                    {
                        params[static_cast<size_t> (controlPortToParam[i])]->setValue (v);
                        controlValues[i] = params[static_cast<size_t> (controlPortToParam[i])]->getValue();
                        break;
                    }
                }
            }

            if (pos + 4 <= blob.size())
            {
                const uint32_t propCount = readU32 (blob, pos);
                std::vector<StateEntry> props;
                for (uint32_t p = 0; p < propCount; ++p)
                {
                    StateEntry e;
                    const uint32_t kLen = readU32 (blob, pos);
                    if (pos + kLen > blob.size()) break;
                    e.keyUri.assign (reinterpret_cast<const char*> (blob.data() + pos), kLen);
                    pos += kLen;
                    const uint32_t tLen = readU32 (blob, pos);
                    if (pos + tLen > blob.size()) break;
                    e.typeUri.assign (reinterpret_cast<const char*> (blob.data() + pos), tLen);
                    pos += tLen;
                    e.flags = readU32 (blob, pos);
                    const uint32_t dLen = readU32 (blob, pos);
                    if (pos + dLen > blob.size()) break;
                    e.data.assign (blob.data() + pos, blob.data() + pos + dLen);
                    pos += dLen;
                    props.push_back (std::move (e));
                }

                if (! props.empty() && desc && desc->extension_data && instance)
                {
                    if (auto* st = static_cast<const Lv2StateInterface*> (desc->extension_data ("http://lv2plug.in/ns/ext/state#interface")))
                    {
                        if (st->restore)
                        {
                            struct RestoreCtx { UridRegistry* urids; const std::vector<StateEntry>* entries; } ctx { urids.get(), &props };
                            auto retrieveFn = [] (void* h, uint32_t key, size_t* sz, uint32_t* type, uint32_t* flags) -> const void*
                            {
                                auto* c = static_cast<RestoreCtx*> (h);
                                const char* kUri = c->urids->unmap (key);
                                if (! kUri) return nullptr;
                                for (const auto& e : *c->entries)
                                {
                                    if (e.keyUri == kUri)
                                    {
                                        if (sz)    *sz = e.data.size();
                                        if (type)  *type = c->urids->map (e.typeUri.c_str());
                                        if (flags) *flags = e.flags;
                                        return e.data.data();
                                    }
                                }
                                return nullptr;
                            };
                            st->restore (instance, retrieveFn, &ctx, 0, featureList);
                        }
                    }
                }
            }
            return true;
        }

        void setupParameters()
        {
            uridAtomSequence = urids->map ("http://lv2plug.in/ns/ext/atom#Sequence");
            uridMidiEvent    = urids->map ("http://lv2plug.in/ns/ext/midi#MidiEvent");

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
                else if (p.isAtom)
                {
                    if (p.isInput)  atomInPorts.push_back (p.index);
                    if (p.isOutput) atomOutPorts.push_back (p.index);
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

            atomBuffers.resize (atomInPorts.size() + atomOutPorts.size());
            for (auto& b : atomBuffers)
                b.assign (16384, 0);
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
    constexpr std::string_view kAtomPort  = "http://lv2plug.in/ns/ext/atom#AtomPort";
    constexpr std::string_view kAtomSupp  = "http://lv2plug.in/ns/ext/atom#supports";
    constexpr std::string_view kMidiEvent = "http://lv2plug.in/ns/ext/midi#MidiEvent";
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
                if (typeTerm.value == kAtomPort)  port.isAtom = true;
                if (typeTerm.value == kInPort)    port.isInput = true;
                if (typeTerm.value == kOutPort)   port.isOutput = true;
            }
            for (const auto& suppTerm : graph.findObjects (portObj.value, kAtomSupp))
                if (suppTerm.value == kMidiEvent) port.supportsMidi = true;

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

    auto proc = std::make_unique<Lv2PluginProcessor>();
    proc->info = info;
    proc->libHandle = lib;
    proc->desc = matched;

    proc->uridMapFeature   = { proc->urids.get(), &staticUridMap };
    proc->uridUnmapFeature = { proc->urids.get(), &staticUridUnmap };
    proc->featMap   = { "http://lv2plug.in/ns/ext/urid#map",   &proc->uridMapFeature };
    proc->featUnmap = { "http://lv2plug.in/ns/ext/urid#unmap", &proc->uridUnmapFeature };
    proc->featureList[0] = &proc->featMap;
    proc->featureList[1] = &proc->featUnmap;
    proc->featureList[2] = nullptr;

    const std::string bundleStr = info.bundleDir.string() + "/";
    Lv2Handle handle = matched->instantiate (matched, sampleRate > 0.0 ? sampleRate : 48000.0,
                                             bundleStr.c_str(), proc->featureList);
    if (! handle)
    {
        if (errorOut) *errorOut = "LV2 instantiate() returned null";
        return nullptr;
    }

    proc->instance = handle;
    proc->setupParameters();
    proc->prepareToPlay (sampleRate > 0.0 ? sampleRate : 48000.0, 512);
    return proc;
}
}
