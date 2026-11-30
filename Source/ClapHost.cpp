#include "ClapHost.h"
#include <cstring>
#include <map>
#include <mutex>

#if JUCE_MAC
 #include <objc/runtime.h>
 #include <objc/message.h>
#endif

#if JUCE_LINUX || JUCE_BSD
 #include <poll.h>
#endif

namespace ClapHost
{
namespace
{
    /** Resolves the native shared-library path inside a .clap bundle (macOS) or file (Windows/Linux). */
    juce::File resolveModuleBinary (const juce::File& clapPath)
    {
       #if JUCE_MAC
        if (clapPath.isDirectory())
        {
            const auto macosDir = clapPath.getChildFile ("Contents/MacOS");
            if (macosDir.isDirectory())
            {
                const auto plist = clapPath.getChildFile ("Contents/Info.plist");
                if (plist.existsAsFile())
                {
                    if (const auto xml = juce::parseXML (plist))
                    {
                        if (const auto* dict = xml->getChildByName ("dict"))
                        {
                            for (int i = 0; i + 1 < dict->getNumChildElements(); ++i)
                            {
                                const auto* k = dict->getChildElement (i);
                                const auto* v = dict->getChildElement (i + 1);
                                if (k != nullptr && v != nullptr && k->hasTagName ("key")
                                    && k->getAllSubText().trim() == "CFBundleExecutable")
                                {
                                    const auto candidate = macosDir.getChildFile (v->getAllSubText().trim());
                                    if (candidate.existsAsFile())
                                        return candidate;
                                }
                            }
                        }
                    }
                }
                const auto stem = macosDir.getChildFile (clapPath.getFileNameWithoutExtension());
                if (stem.existsAsFile())
                    return stem;
                auto files = macosDir.findChildFiles (juce::File::findFiles, false);
                if (! files.isEmpty())
                    return files.getFirst();
            }
        }
       #endif
        return clapPath;
    }

    /** Ref-counted loaded CLAP module (calls entry->init once, entry->deinit on final release). */
    struct LoadedModule
    {
        juce::DynamicLibrary library;
        const clap_plugin_entry_t* entry = nullptr;
        bool initialized = false;
        bool ownsEntry = true;

        ~LoadedModule()
        {
            if (ownsEntry && initialized && entry != nullptr && entry->deinit != nullptr)
                entry->deinit();
        }
    };

    std::shared_ptr<LoadedModule> loadModule (const juce::File& clapPath, juce::String& error)
    {
        const auto bin = resolveModuleBinary (clapPath);
        if (! bin.existsAsFile())
        {
            error = "CLAP binary not found at " + clapPath.getFullPathName();
            return nullptr;
        }

       #if JUCE_MAC
        // Keep loaded macOS CLAP Mach-O bundles alive for the process lifetime: plug-in GUIs
        // (such as JUCE/Cocoa plug-ins) register Objective-C classes and NSDistributedNotificationCenter
        // observers backed by CFString literals in the bundle image. Calling dlclose() unmaps those
        // literals and causes CoreFoundation to SIGSEGV on shutdown or theme notifications.
        static auto* moduleCacheMutex = new std::mutex();
        static auto* moduleCache = new std::map<juce::String, std::shared_ptr<LoadedModule>>();
        const auto cacheKey = bin.getFullPathName();
        {
            const std::lock_guard<std::mutex> lock (*moduleCacheMutex);
            if (const auto it = moduleCache->find (cacheKey); it != moduleCache->end())
                return it->second;
        }
       #endif

        auto mod = std::make_shared<LoadedModule>();
        if (! mod->library.open (bin.getFullPathName()))
        {
            error = "Could not load CLAP library " + bin.getFullPathName();
            return nullptr;
        }

        mod->entry = static_cast<const clap_plugin_entry_t*> (mod->library.getFunction ("clap_entry"));
        if (mod->entry == nullptr)
        {
            error = "Missing clap_entry symbol in " + clapPath.getFileName();
            return nullptr;
        }

        if (! clap_version_is_compatible (mod->entry->clap_version))
        {
            error = "Incompatible CLAP ABI version in " + clapPath.getFileName();
            return nullptr;
        }

        if (mod->entry->init != nullptr)
        {
            if (! mod->entry->init (clapPath.getFullPathName().toRawUTF8()))
            {
                error = "clap_entry::init() failed for " + clapPath.getFileName();
                return nullptr;
            }
            mod->initialized = true;
        }

       #if JUCE_MAC
        {
            const std::lock_guard<std::mutex> lock (*moduleCacheMutex);
            auto [it, inserted] = moduleCache->emplace (cacheKey, mod);
            return it->second;
        }
       #else
        return mod;
       #endif
    }

    juce::String encodeIdentifier (const juce::String& filePath, const juce::String& pluginId)
    {
        return filePath + "|" + pluginId;
    }

    std::pair<juce::String, juce::String> decodeIdentifier (const juce::String& id)
    {
        const auto sep = id.lastIndexOfChar ('|');
        if (sep < 0)
            return { id, {} };
        return { id.substring (0, sep), id.substring (sep + 1) };
    }

    bool descriptorHasFeature (const clap_plugin_descriptor_t* desc, const char* feature) noexcept
    {
        if (desc == nullptr || desc->features == nullptr)
            return false;
        for (const char* const* f = desc->features; *f != nullptr; ++f)
            if (std::strcmp (*f, feature) == 0)
                return true;
        return false;
    }

    juce::PluginDescription makeDescription (const juce::File& file, const clap_plugin_descriptor_t* desc)
    {
        juce::PluginDescription d;
        d.pluginFormatName = formatName;
        d.name = d.descriptiveName = (desc != nullptr && desc->name != nullptr) ? juce::String::fromUTF8 (desc->name) : file.getFileNameWithoutExtension();
        d.manufacturerName = (desc != nullptr && desc->vendor != nullptr && desc->vendor[0] != '\0') ? juce::String::fromUTF8 (desc->vendor) : "Unknown";
        d.version = (desc != nullptr && desc->version != nullptr) ? juce::String::fromUTF8 (desc->version) : "1.0";
        const auto clapId = (desc != nullptr && desc->id != nullptr) ? juce::String::fromUTF8 (desc->id) : d.name;
        d.fileOrIdentifier = encodeIdentifier (file.getFullPathName(), clapId);
        d.uniqueId = d.deprecatedUid = (int) clapId.hashCode();
        d.isInstrument = descriptorHasFeature (desc, CLAP_PLUGIN_FEATURE_INSTRUMENT);
        d.category = d.isInstrument ? "Instrument"
                   : descriptorHasFeature (desc, CLAP_PLUGIN_FEATURE_NOTE_EFFECT) ? "MIDI FX" : "Effect";
        d.numInputChannels = d.isInstrument ? 0 : 2;
        d.numOutputChannels = 2;
        return d;
    }

    //==========================================================================
    // CLAP event list adapters
    struct EventQueue
    {
        union AnyEvent
        {
            clap_event_header_t header;
            clap_event_note_t note;
            clap_event_midi_t midi;
            clap_event_param_value_t paramValue;
            clap_event_param_gesture_t gesture;
        };

        static constexpr size_t maxEvents = 1024;
        std::vector<AnyEvent> events;

        EventQueue() { events.reserve (maxEvents); }

        void clear() noexcept { events.clear(); }

        void addNote (uint16_t type, uint32_t sampleOffset, int16_t channel, int16_t key, double velocity) noexcept
        {
            if (events.size() >= events.capacity())
                return;
            AnyEvent e {};
            e.note.header.size = sizeof (clap_event_note_t);
            e.note.header.time = sampleOffset;
            e.note.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
            e.note.header.type = type;
            e.note.header.flags = 0;
            e.note.note_id = -1;
            e.note.port_index = 0;
            e.note.channel = channel;
            e.note.key = key;
            e.note.velocity = velocity;
            events.push_back (e);
        }

        void addRawMidi (uint32_t sampleOffset, const uint8_t* bytes, int size) noexcept
        {
            if (size <= 0 || size > 3 || events.size() >= events.capacity())
                return;
            AnyEvent e {};
            e.midi.header.size = sizeof (clap_event_midi_t);
            e.midi.header.time = sampleOffset;
            e.midi.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
            e.midi.header.type = CLAP_EVENT_MIDI;
            e.midi.header.flags = 0;
            e.midi.port_index = 0;
            for (int i = 0; i < size; ++i)
                e.midi.data[i] = bytes[i];
            events.push_back (e);
        }

        void addParamValue (uint32_t sampleOffset, clap_id paramId, void* cookie, double plainValue) noexcept
        {
            if (events.size() >= events.capacity())
                return;
            AnyEvent e {};
            e.paramValue.header.size = sizeof (clap_event_param_value_t);
            e.paramValue.header.time = sampleOffset;
            e.paramValue.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
            e.paramValue.header.type = CLAP_EVENT_PARAM_VALUE;
            e.paramValue.header.flags = 0;
            e.paramValue.param_id = paramId;
            e.paramValue.cookie = cookie;
            e.paramValue.note_id = -1;
            e.paramValue.port_index = -1;
            e.paramValue.channel = -1;
            e.paramValue.key = -1;
            e.paramValue.value = plainValue;
            events.push_back (e);
        }

        static uint32_t inSize (const clap_input_events_t* list) noexcept
        {
            return (uint32_t) static_cast<const EventQueue*> (list->ctx)->events.size();
        }

        static const clap_event_header_t* inGet (const clap_input_events_t* list, uint32_t index) noexcept
        {
            const auto* q = static_cast<const EventQueue*> (list->ctx);
            return index < q->events.size() ? &q->events[index].header : nullptr;
        }

        static bool outPush (const clap_output_events_t* list, const clap_event_header_t* ev) noexcept
        {
            if (ev == nullptr || ev->size > sizeof (AnyEvent))
                return false;
            auto* q = static_cast<EventQueue*> (list->ctx);
            if (q->events.size() >= q->events.capacity())
                return false;
            AnyEvent copy {};
            std::memcpy (&copy, ev, ev->size);
            q->events.push_back (copy);
            return true;
        }

        clap_input_events_t asInput() noexcept   { return { this, &inSize, &inGet }; }
        clap_output_events_t asOutput() noexcept { return { this, &outPush }; }
    };

    //==========================================================================
    class ClapPluginInstance;

    /** One per plug-in instance: the clap_host_t the plug-in was created with (host_data points
        here, so each callback reaches its own instance) and the host extensions it may ask for:
        clap.gui, clap.params, clap.timer-support and, on Linux, clap.posix-fd-support.
        Requests that may come from any thread are carried to the message thread. */
    class HostBridge final : private juce::AsyncUpdater
    {
    public:
        HostBridge();
        ~HostBridge() override { detach(); }

        const clap_host_t* getHost() const noexcept { return &host; }

        /** Set straight after create_plugin, before init (which may already register timers). */
        void attachPlugin (const clap_plugin_t* p) noexcept { plugin = p; }
        void attachInstance (ClapPluginInstance* i) noexcept { instance = i; }

        /** Called once the plug-in is destroyed: no timer, fd or queued request reaches it after. */
        void detach();

        void requestFlush() { post (flushPending); }

    private:
        enum Pending : int
        {
            mainThreadCallback = 1 << 0,
            resizePending      = 1 << 1,
            hintsPending       = 1 << 2,
            flushPending       = 1 << 3,
            rescanPending      = 1 << 4
        };

        struct PluginTimer final : public juce::Timer
        {
            PluginTimer (HostBridge& b, clap_id i) : bridge (b), id (i) {}
            void timerCallback() override { bridge.timerFired (id); }   // may delete this: nothing after
            HostBridge& bridge;
            const clap_id id;
        };

        clap_host_t host {};
        const clap_plugin_t* plugin = nullptr;
        ClapPluginInstance* instance = nullptr;

        std::atomic<int> pending { 0 };
        std::atomic<uint64_t> requestedSize { 0 };
        std::atomic<uint32_t> rescanFlags { 0 };

        std::map<clap_id, std::unique_ptr<PluginTimer>> timers;
        clap_id nextTimerId = 1;
        const clap_plugin_timer_support_t* pluginTimers = nullptr;

       #if JUCE_LINUX || JUCE_BSD
        std::shared_ptr<bool> fdAlive = std::make_shared<bool> (true);
        std::map<int, clap_posix_fd_flags_t> fds;
        const clap_plugin_posix_fd_support_t* pluginFds = nullptr;
        void fdReady (int fd);
       #endif

        static HostBridge& from (const clap_host_t* h) noexcept { return *static_cast<HostBridge*> (h->host_data); }
        static const void* getExtension (const clap_host_t*, const char* id);

        void post (int what)
        {
            pending.fetch_or (what);
            triggerAsyncUpdate();
        }

        void timerFired (clap_id id);
        void handleAsyncUpdate() override;

        JUCE_DECLARE_NON_COPYABLE (HostBridge)
    };

    //==========================================================================
    class ClapPluginInstance final : public juce::AudioPluginInstance
    {
    public:
        class ClapParameter final : public juce::AudioProcessorParameterWithID
        {
        public:
            ClapParameter (ClapPluginInstance& o, const clap_param_info_t& info)
                : AudioProcessorParameterWithID (juce::ParameterID { juce::String ((juce::int64) info.id), 1 },
                                                 juce::String::fromUTF8 (info.name)),
                  owner (o), clapId (info.id), cookie (info.cookie),
                  minVal (info.min_value), maxVal (info.max_value), defVal (info.default_value),
                  currentPlain (info.default_value), stepped ((info.flags & CLAP_PARAM_IS_STEPPED) != 0)
            {
            }

            float getValue() const override
            {
                const auto span = maxVal - minVal;
                if (span <= 0.0)
                    return 0.0f;
                return (float) juce::jlimit (0.0, 1.0, (currentPlain.load (std::memory_order_relaxed) - minVal) / span);
            }

            void setValue (float newValue) override
            {
                const auto span = maxVal - minVal;
                auto plain = minVal + (double) juce::jlimit (0.0f, 1.0f, newValue) * span;
                if (stepped)
                    plain = std::round (plain);
                currentPlain.store (plain, std::memory_order_relaxed);
                owner.queueParamChange (clapId, cookie, plain);
            }

            float getDefaultValue() const override
            {
                const auto span = maxVal - minVal;
                return span > 0.0 ? (float) juce::jlimit (0.0, 1.0, (defVal - minVal) / span) : 0.0f;
            }

            juce::String getText (float v, int) const override
            {
                const auto plain = minVal + (double) v * (maxVal - minVal);
                if (owner.extParams != nullptr && owner.extParams->value_to_text != nullptr && owner.plugin != nullptr)
                {
                    char buf[128] {};
                    if (owner.extParams->value_to_text (owner.plugin, clapId, plain, buf, sizeof (buf)))
                        return juce::String::fromUTF8 (buf);
                }
                return juce::String (plain, stepped ? 0 : 2);
            }

            float getValueForText (const juce::String& text) const override
            {
                const auto span = maxVal - minVal;
                if (span <= 0.0)
                    return 0.0f;
                return (float) juce::jlimit (0.0, 1.0, (text.getDoubleValue() - minVal) / span);
            }

            void syncPlainFromPlugin (double plain) noexcept
            {
                currentPlain.store (juce::jlimit (minVal, maxVal, plain), std::memory_order_relaxed);
            }

            /** A value the plug-in changed itself (its own window, mostly): listeners hear of it, as
                they do of a VST3's. May be called on the audio thread. */
            void setFromPlugin (double plain)
            {
                syncPlainFromPlugin (plain);
                sendValueChangedMessageToListeners (getValue());
            }

            clap_id getClapId() const noexcept { return clapId; }

        private:
            ClapPluginInstance& owner;
            clap_id clapId;
            void* cookie;
            double minVal, maxVal, defVal;
            std::atomic<double> currentPlain;
            bool stepped = false;
        };

        ClapPluginInstance (std::shared_ptr<LoadedModule> mod, std::unique_ptr<HostBridge> b,
                            const clap_plugin_t* p, const juce::PluginDescription& d)
            : AudioPluginInstance (d.isInstrument
                  ? BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo())
                  : BusesProperties().withInput ("Input", juce::AudioChannelSet::stereo())
                                     .withOutput ("Output", juce::AudioChannelSet::stereo())),
              bridge (std::move (b)), module (std::move (mod)), plugin (p), desc (d)
        {
            bridge->attachInstance (this);
            if (plugin != nullptr && plugin->get_extension != nullptr)
            {
                extParams  = static_cast<const clap_plugin_params_t*>  (plugin->get_extension (plugin, CLAP_EXT_PARAMS));
                extState   = static_cast<const clap_plugin_state_t*>   (plugin->get_extension (plugin, CLAP_EXT_STATE));
                extLatency = static_cast<const clap_plugin_latency_t*> (plugin->get_extension (plugin, CLAP_EXT_LATENCY));
                extTail    = static_cast<const clap_plugin_tail_t*>    (plugin->get_extension (plugin, CLAP_EXT_TAIL));
                extGui     = static_cast<const clap_plugin_gui_t*>     (plugin->get_extension (plugin, CLAP_EXT_GUI));
            }

            if (extParams != nullptr && extParams->count != nullptr && extParams->get_info != nullptr)
            {
                const auto n = extParams->count (plugin);
                for (uint32_t i = 0; i < n; ++i)
                {
                    clap_param_info_t info {};
                    if (extParams->get_info (plugin, i, &info))
                    {
                        auto param = std::make_unique<ClapParameter> (*this, info);
                        if (extParams->get_value != nullptr)
                        {
                            double cur = info.default_value;
                            if (extParams->get_value (plugin, info.id, &cur))
                                param->syncPlainFromPlugin (cur);
                        }
                        paramMap[info.id] = param.get();
                        addHostedParameter (std::move (param));
                    }
                }
            }
        }

        ~ClapPluginInstance() override
        {
            if (plugin != nullptr)
            {
                if (processing.exchange (false))
                    plugin->stop_processing (plugin);
                if (activated.exchange (false))
                    plugin->deactivate (plugin);
                plugin->destroy (plugin);
                plugin = nullptr;
            }

            bridge->detach();
        }

        void fillInPluginDescription (juce::PluginDescription& d) const override { d = desc; }
        const juce::String getName() const override { return desc.name; }
        bool acceptsMidi() const override  { return desc.isInstrument || desc.category == "MIDI FX"; }
        bool producesMidi() const override { return desc.category == "MIDI FX"; }
        double getTailLengthSeconds() const override
        {
            if (extTail != nullptr && extTail->get != nullptr && plugin != nullptr && currentRate > 0.0)
            {
                const auto t = extTail->get (plugin);
                return t == UINT32_MAX ? 0.0 : (double) t / currentRate;
            }
            return 0.0;
        }

        bool isBusesLayoutSupported (const BusesLayout& layout) const override
        {
            const auto out = layout.getMainOutputChannelSet();
            if (desc.isInstrument)
                return layout.getMainInputChannelSet().isDisabled() && (out == juce::AudioChannelSet::mono() || out == juce::AudioChannelSet::stereo());
            const auto in = layout.getMainInputChannelSet();
            return in == out && (in == juce::AudioChannelSet::mono() || in == juce::AudioChannelSet::stereo());
        }

        void prepareToPlay (double sampleRate, int maxBlockSize) override
        {
            if (plugin == nullptr)
                return;

            currentRate = juce::jmax (8000.0, sampleRate);
            const auto block = (uint32_t) juce::jmax (1, maxBlockSize);

            if (processing.exchange (false)) { plugin->stop_processing (plugin); }
            if (activated.exchange (false))  { plugin->deactivate (plugin); }

            // Per CLAP 1.2 specification, activate() runs on the main thread while
            // start_processing() is deferred to the audio thread on the first processBlock().
            if (plugin->activate (plugin, currentRate, 1, block))
                activated.store (true);

            if (extLatency != nullptr && extLatency->get != nullptr)
                setLatencySamples ((int) extLatency->get (plugin));

            inCopy.setSize (2, (int) block);
            outCopy.setSize (2, (int) block);
        }

        void releaseResources() override
        {
            if (plugin != nullptr)
            {
                if (processing.exchange (false)) { plugin->stop_processing (plugin); }
                if (activated.exchange (false))  { plugin->deactivate (plugin); }
            }
        }

        void reset() override
        {
            if (plugin != nullptr && plugin->reset != nullptr && activated.load())
                plugin->reset (plugin);
        }

        void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) override
        {
            juce::ScopedNoDenormals noDenormals;
            const auto numSamples = buffer.getNumSamples();
            if (plugin == nullptr || ! activated.load() || numSamples <= 0)
                return;

            if (! processing.load())
                processing.store (plugin->start_processing (plugin));

            if (inCopy.getNumSamples() < numSamples)
            {
                inCopy.setSize (2, numSamples, false, false, true);
                outCopy.setSize (2, numSamples, false, false, true);
            }

            const auto numCh = juce::jmin (2, buffer.getNumChannels());
            inCopy.clear();
            outCopy.clear();
            for (int c = 0; c < numCh; ++c)
                inCopy.copyFrom (c, 0, buffer, c, 0, numSamples);
            if (numCh == 1)
                inCopy.copyFrom (1, 0, buffer, 0, 0, numSamples);

            inEvents.clear();
            outEvents.clear();

            // Drain lock-free FIFO of queued host parameter changes
            {
                int start1 = 0, size1 = 0, start2 = 0, size2 = 0;
                const auto ready = paramFifo.getNumReady();
                paramFifo.prepareToRead (ready, start1, size1, start2, size2);
                for (int i = 0; i < size1; ++i)
                {
                    const auto& pc = paramRing[(size_t) (start1 + i)];
                    inEvents.addParamValue (0, pc.id, pc.cookie, pc.plain);
                }
                for (int i = 0; i < size2; ++i)
                {
                    const auto& pc = paramRing[(size_t) (start2 + i)];
                    inEvents.addParamValue (0, pc.id, pc.cookie, pc.plain);
                }
                paramFifo.finishedRead (size1 + size2);
            }

            // Convert incoming JUCE MIDI to CLAP events
            for (const auto meta : midi)
            {
                const auto msg = meta.getMessage();
                const auto pos = (uint32_t) juce::jlimit (0, numSamples - 1, meta.samplePosition);
                if (msg.isNoteOn())
                    inEvents.addNote (CLAP_EVENT_NOTE_ON, pos, (int16_t) (msg.getChannel() - 1), (int16_t) msg.getNoteNumber(), (double) msg.getFloatVelocity());
                else if (msg.isNoteOff())
                    inEvents.addNote (CLAP_EVENT_NOTE_OFF, pos, (int16_t) (msg.getChannel() - 1), (int16_t) msg.getNoteNumber(), (double) msg.getFloatVelocity());
                else if (msg.getRawDataSize() > 0 && msg.getRawDataSize() <= 3)
                    inEvents.addRawMidi (pos, msg.getRawData(), msg.getRawDataSize());
            }

            clap_event_transport_t transport {};
            transport.header.size = sizeof (clap_event_transport_t);
            transport.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
            transport.header.type = CLAP_EVENT_TRANSPORT;
            transport.tempo = 120.0;
            if (auto* ph = getPlayHead())
            {
                if (const auto pos = ph->getPosition())
                {
                    if (const auto b = pos->getBpm(); b.hasValue())
                    {
                        transport.tempo = *b;
                        transport.flags |= CLAP_TRANSPORT_HAS_TEMPO;
                    }
                    if (pos->getIsPlaying())
                        transport.flags |= CLAP_TRANSPORT_IS_PLAYING;
                    if (const auto ppq = pos->getPpqPosition(); ppq.hasValue())
                    {
                        transport.song_pos_beats = (clap_beattime) std::llround (*ppq * (double) CLAP_BEATTIME_FACTOR);
                        transport.flags |= CLAP_TRANSPORT_HAS_BEATS_TIMELINE;
                    }
                }
            }

            float* inPtrs[2] = { inCopy.getWritePointer (0), inCopy.getWritePointer (1) };
            float* outPtrs[2] = { outCopy.getWritePointer (0), outCopy.getWritePointer (1) };

            clap_audio_buffer_t inAudio {};
            inAudio.data32 = inPtrs;
            inAudio.channel_count = 2;

            clap_audio_buffer_t outAudio {};
            outAudio.data32 = outPtrs;
            outAudio.channel_count = 2;

            auto inList = inEvents.asInput();
            auto outList = outEvents.asOutput();

            clap_process_t proc {};
            proc.steady_time = steadyTime;
            proc.frames_count = (uint32_t) numSamples;
            proc.transport = &transport;
            proc.audio_inputs = desc.isInstrument ? nullptr : &inAudio;
            proc.audio_inputs_count = desc.isInstrument ? 0u : 1u;
            proc.audio_outputs = &outAudio;
            proc.audio_outputs_count = 1u;
            proc.in_events = &inList;
            proc.out_events = &outList;

            plugin->process (plugin, &proc);
            steadyTime += numSamples;

            for (int c = 0; c < numCh; ++c)
                buffer.copyFrom (c, 0, outCopy, c, 0, numSamples);

            // Convert CLAP output events back to MIDI / parameter updates
            if (! outEvents.events.empty())
            {
                if (producesMidi())
                    midi.clear();

                for (const auto& ev : outEvents.events)
                {
                    if (ev.header.space_id != CLAP_CORE_EVENT_SPACE_ID)
                        continue;
                    if (handlePluginParamEvent (ev))
                        continue;
                    if (producesMidi())
                    {
                        const auto pos = (int) juce::jlimit (0u, (uint32_t) (numSamples - 1), ev.header.time);
                        if (ev.header.type == CLAP_EVENT_NOTE_ON)
                            midi.addEvent (juce::MidiMessage::noteOn (ev.note.channel + 1, ev.note.key, (float) ev.note.velocity), pos);
                        else if (ev.header.type == CLAP_EVENT_NOTE_OFF)
                            midi.addEvent (juce::MidiMessage::noteOff (ev.note.channel + 1, ev.note.key, (float) ev.note.velocity), pos);
                        else if (ev.header.type == CLAP_EVENT_MIDI)
                            midi.addEvent (ev.midi.data, 3, pos);
                    }
                }
            }
        }

        /** The plug-in's own window, embedded, when it has one for this platform; otherwise its parameters. */
        juce::AudioProcessorEditor* createEditor() override;
        bool hasEditor() const override { return true; }

        int getNumPrograms() override { return 1; }
        int getCurrentProgram() override { return 0; }
        void setCurrentProgram (int) override {}
        const juce::String getProgramName (int) override { return {}; }
        void changeProgramName (int, const juce::String&) override {}

        void getStateInformation (juce::MemoryBlock& dest) override
        {
            if (extState == nullptr || extState->save == nullptr || plugin == nullptr)
                return;

            struct Writer { juce::MemoryBlock* out; };
            Writer w { &dest };
            clap_ostream_t stream {};
            stream.ctx = &w;
            stream.write = [] (const clap_ostream_t* s, const void* buf, uint64_t size) -> int64_t
            {
                static_cast<Writer*> (s->ctx)->out->append (buf, (size_t) size);
                return (int64_t) size;
            };
            extState->save (plugin, &stream);
        }

        void setStateInformation (const void* data, int sizeInBytes) override
        {
            if (extState == nullptr || extState->load == nullptr || plugin == nullptr || data == nullptr || sizeInBytes <= 0)
                return;

            struct Reader { const uint8_t* ptr; size_t size, pos; };
            Reader r { static_cast<const uint8_t*> (data), (size_t) sizeInBytes, 0 };
            clap_istream_t stream {};
            stream.ctx = &r;
            stream.read = [] (const clap_istream_t* s, void* buf, uint64_t size) -> int64_t
            {
                auto* rd = static_cast<Reader*> (s->ctx);
                const auto avail = rd->size - rd->pos;
                const auto take = (size_t) std::min<uint64_t> (size, avail);
                if (take > 0)
                {
                    std::memcpy (buf, rd->ptr + rd->pos, take);
                    rd->pos += take;
                }
                return (int64_t) take;
            };

            if (extState->load (plugin, &stream) && extParams != nullptr && extParams->get_value != nullptr)
            {
                for (auto& [cid, param] : paramMap)
                {
                    double cur = 0.0;
                    if (extParams->get_value (plugin, cid, &cur))
                        param->syncPlainFromPlugin (cur);
                }
            }
        }

        void queueParamChange (clap_id id, void* cookie, double plain)
        {
            {
                const juce::SpinLock::ScopedTryLockType sl (paramWriteLock);
                if (! sl.isLocked())
                    return;
                int start1 = 0, size1 = 0, start2 = 0, size2 = 0;
                paramFifo.prepareToWrite (1, start1, size1, start2, size2);
                if (size1 > 0)
                    paramRing[(size_t) start1] = { id, cookie, plain };
                paramFifo.finishedWrite (size1);
            }

            // Not processing, nothing would carry it to the plug-in (or its window): flush it there.
            if (! activated.load (std::memory_order_acquire))
                bridge->requestFlush();
        }

        //======================================================================
        // From HostBridge, on the message thread

        /** clap_host_params::request_flush: while inactive, the host calls params->flush itself. */
        void flushIfIdle()
        {
            if (plugin == nullptr || activated.load (std::memory_order_acquire) || extParams == nullptr || extParams->flush == nullptr)
                return;

            EventQueue in, out;
            {
                int start1 = 0, size1 = 0, start2 = 0, size2 = 0;
                const auto ready = paramFifo.getNumReady();
                paramFifo.prepareToRead (ready, start1, size1, start2, size2);
                for (int i = 0; i < size1; ++i)
                {
                    const auto& pc = paramRing[(size_t) (start1 + i)];
                    in.addParamValue (0, pc.id, pc.cookie, pc.plain);
                }
                for (int i = 0; i < size2; ++i)
                {
                    const auto& pc = paramRing[(size_t) (start2 + i)];
                    in.addParamValue (0, pc.id, pc.cookie, pc.plain);
                }
                paramFifo.finishedRead (size1 + size2);
            }

            auto inList = in.asInput();
            auto outList = out.asOutput();
            extParams->flush (plugin, &inList, &outList);

            for (const auto& ev : out.events)
                if (ev.header.space_id == CLAP_CORE_EVENT_SPACE_ID)
                    handlePluginParamEvent (ev);
        }

        /** clap_host_params::rescan. Parameters cannot be added or removed under a JUCE host, so
            values are read again and the host told that names and text may have changed. */
        void rescanParams (uint32_t flags)
        {
            if (plugin == nullptr || flags == 0)
                return;

            if (extParams != nullptr && extParams->get_value != nullptr)
            {
                for (auto& [cid, param] : paramMap)
                {
                    double cur = 0.0;
                    if (extParams->get_value (plugin, cid, &cur))
                        param->setFromPlugin (cur);
                }
            }

            updateHostDisplay (ChangeDetails().withParameterInfoChanged (true));
        }

        void editorResizeRequested (uint32_t width, uint32_t height);
        void editorResizeHintsChanged();

    private:
        struct ParamChange { clap_id id; void* cookie; double plain; };

        /** A parameter's value or gesture sent by the plug-in (from process or flush): true if it was one. */
        bool handlePluginParamEvent (const EventQueue::AnyEvent& ev)
        {
            const auto type = ev.header.type;
            if (type != CLAP_EVENT_PARAM_VALUE && type != CLAP_EVENT_PARAM_GESTURE_BEGIN && type != CLAP_EVENT_PARAM_GESTURE_END)
                return false;

            const auto id = type == CLAP_EVENT_PARAM_VALUE ? ev.paramValue.param_id : ev.gesture.param_id;
            if (const auto it = paramMap.find (id); it != paramMap.end())
            {
                if (type == CLAP_EVENT_PARAM_VALUE)
                    it->second->setFromPlugin (ev.paramValue.value);
                else if (type == CLAP_EVENT_PARAM_GESTURE_BEGIN)
                    it->second->beginChangeGesture();
                else
                    it->second->endChangeGesture();
            }
            return true;
        }

        std::unique_ptr<HostBridge> bridge;   // first, so it outlives everything the plug-in might call back into
        std::shared_ptr<LoadedModule> module;
        const clap_plugin_t* plugin = nullptr;
        juce::PluginDescription desc;

        const clap_plugin_params_t*  extParams  = nullptr;
        const clap_plugin_state_t*   extState   = nullptr;
        const clap_plugin_latency_t* extLatency = nullptr;
        const clap_plugin_tail_t*    extTail    = nullptr;
        const clap_plugin_gui_t*     extGui     = nullptr;

        std::atomic<bool> activated { false }, processing { false };
        double currentRate = 48000.0;
        int64_t steadyTime = 0;

        juce::AudioBuffer<float> inCopy, outCopy;
        EventQueue inEvents, outEvents;
        std::map<clap_id, ClapParameter*> paramMap;
        static constexpr int paramRingSize = 512;
        juce::SpinLock paramWriteLock;
        juce::AbstractFifo paramFifo { paramRingSize };
        std::array<ParamChange, paramRingSize> paramRing {};

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ClapPluginInstance)
    };

    //==========================================================================
    HostBridge::HostBridge()
    {
        host.clap_version = CLAP_VERSION;
        host.host_data = this;
        host.name = "Torqwave";
        host.vendor = "Torqwave";
        host.url = "https://bobclawblaw.github.io/torqwave/";
       #ifdef JUCE_APPLICATION_VERSION_STRING
        host.version = JUCE_APPLICATION_VERSION_STRING;
       #else
        host.version = "0";
       #endif
        host.get_extension = &HostBridge::getExtension;
        host.request_restart = [] (const clap_host_t*) {};   // not handled: the plug-in is reactivated when the engine next prepares
        host.request_process = [] (const clap_host_t*) {};   // activated plug-ins are always processed
        host.request_callback = [] (const clap_host_t* h) { from (h).post (mainThreadCallback); };
    }

    void HostBridge::detach()
    {
        cancelPendingUpdate();
        pending = 0;
        timers.clear();

       #if JUCE_LINUX || JUCE_BSD
        if (fdAlive != nullptr)
            *fdAlive = false;
        fdAlive.reset();
        for (const auto& [fd, flags] : fds)
            juce::LinuxEventLoop::unregisterFdCallback (fd);
        fds.clear();
       #endif

        plugin = nullptr;
        instance = nullptr;
    }

    void HostBridge::timerFired (clap_id id)
    {
        if (plugin == nullptr)
            return;
        if (pluginTimers == nullptr && plugin->get_extension != nullptr)
            pluginTimers = static_cast<const clap_plugin_timer_support_t*> (plugin->get_extension (plugin, CLAP_EXT_TIMER_SUPPORT));
        if (pluginTimers != nullptr && pluginTimers->on_timer != nullptr)
            pluginTimers->on_timer (plugin, id);
    }

   #if JUCE_LINUX || JUCE_BSD
    void HostBridge::fdReady (int fd)
    {
        const auto it = fds.find (fd);
        if (plugin == nullptr || it == fds.end())
            return;
        if (pluginFds == nullptr && plugin->get_extension != nullptr)
            pluginFds = static_cast<const clap_plugin_posix_fd_support_t*> (plugin->get_extension (plugin, CLAP_EXT_POSIX_FD_SUPPORT));
        if (pluginFds == nullptr || pluginFds->on_fd == nullptr)
            return;

        // Query actual ready events via zero-timeout poll so we do not falsely report ERROR/CLOSED.
        pollfd pfd {};
        pfd.fd = fd;
        if ((it->second & CLAP_POSIX_FD_READ) != 0)  pfd.events |= POLLIN;
        if ((it->second & CLAP_POSIX_FD_WRITE) != 0) pfd.events |= POLLOUT;

        clap_posix_fd_flags_t readyFlags = 0;
        if (::poll (&pfd, 1, 0) > 0)
        {
            if ((pfd.revents & POLLIN) != 0)  readyFlags |= CLAP_POSIX_FD_READ;
            if ((pfd.revents & POLLOUT) != 0) readyFlags |= CLAP_POSIX_FD_WRITE;
            if ((pfd.revents & POLLERR) != 0) readyFlags |= CLAP_POSIX_FD_ERROR;
            if ((pfd.revents & POLLHUP) != 0) readyFlags |= CLAP_POSIX_FD_CLOSED;
        }
        if (readyFlags == 0)
            readyFlags = it->second & (CLAP_POSIX_FD_READ | CLAP_POSIX_FD_WRITE);

        pluginFds->on_fd (plugin, fd, readyFlags);
    }
   #endif

    void HostBridge::handleAsyncUpdate()
    {
        const auto what = pending.exchange (0);
        if (plugin == nullptr)
            return;

        if ((what & mainThreadCallback) != 0 && plugin->on_main_thread != nullptr)
            plugin->on_main_thread (plugin);

        if (instance == nullptr)
            return;

        if ((what & rescanPending) != 0)
            instance->rescanParams (rescanFlags.exchange (0));
        if ((what & flushPending) != 0)
            instance->flushIfIdle();
        if ((what & hintsPending) != 0)
            instance->editorResizeHintsChanged();
        if ((what & resizePending) != 0)
        {
            const auto packed = requestedSize.load();
            const auto w = (uint32_t) (packed >> 32);
            const auto h = (uint32_t) (packed & 0xffffffffu);
            if (w > 0 && h > 0)
                instance->editorResizeRequested (w, h);
        }
    }

    const void* HostBridge::getExtension (const clap_host_t*, const char* id)
    {
        if (id == nullptr)
            return nullptr;

        static const clap_host_gui_t gui {
            [] (const clap_host_t* h) { from (h).post (hintsPending); },
            [] (const clap_host_t* h, uint32_t width, uint32_t height) -> bool
            {
                if (width == 0 || height == 0)
                    return false;
                auto& b = from (h);
                b.requestedSize.store ((uint64_t (width) << 32) | uint64_t (height));
                b.post (resizePending);
                return true;
            },
            [] (const clap_host_t*) -> bool { return false; },   // the window is the user's to open and close
            [] (const clap_host_t*) -> bool { return false; },
            [] (const clap_host_t*, bool) {}                     // only floating windows close themselves
        };

        static const clap_host_params_t params {
            [] (const clap_host_t* h, clap_param_rescan_flags flags)
            {
                auto& b = from (h);
                b.rescanFlags.fetch_or (flags);
                b.post (rescanPending);
            },
            [] (const clap_host_t*, clap_id, clap_param_clear_flags) {},   // no references kept to clear
            [] (const clap_host_t* h) { from (h).post (flushPending); }
        };

        static const clap_host_timer_support_t timerSupport {
            [] (const clap_host_t* h, uint32_t periodMs, clap_id* timerId) -> bool
            {
                auto& b = from (h);
                if (timerId == nullptr || b.plugin == nullptr)
                    return false;
                const auto newId = b.nextTimerId++;
                auto timer = std::make_unique<PluginTimer> (b, newId);
                timer->startTimer ((int) juce::jlimit (1u, 10000u, periodMs));
                b.timers[newId] = std::move (timer);
                *timerId = newId;
                return true;
            },
            [] (const clap_host_t* h, clap_id timerId) -> bool
            {
                // From inside on_timer, this deletes the timer whose callback is running: JUCE allows it.
                return from (h).timers.erase (timerId) > 0;
            }
        };

        if (std::strcmp (id, CLAP_EXT_GUI) == 0)           return &gui;
        if (std::strcmp (id, CLAP_EXT_PARAMS) == 0)        return &params;
        if (std::strcmp (id, CLAP_EXT_TIMER_SUPPORT) == 0) return &timerSupport;

       #if JUCE_LINUX || JUCE_BSD
        static const clap_host_posix_fd_support_t fdSupport {
            [] (const clap_host_t* h, int fd, clap_posix_fd_flags_t flags) -> bool
            {
                auto& b = from (h);
                if (b.plugin == nullptr || b.fdAlive == nullptr || fd < 0 || b.fds.count (fd) > 0)
                    return false;
                short mask = 0;
                if ((flags & CLAP_POSIX_FD_READ) != 0)  mask |= POLLIN;
                if ((flags & CLAP_POSIX_FD_WRITE) != 0) mask |= POLLOUT;
                if ((flags & CLAP_POSIX_FD_ERROR) != 0) mask |= POLLERR;
                b.fds[fd] = flags;
                std::weak_ptr<bool> weakAlive = b.fdAlive;
                auto* bridgePtr = &b;
                juce::LinuxEventLoop::registerFdCallback (fd, [weakAlive, bridgePtr] (int f)
                {
                    if (const auto alive = weakAlive.lock(); alive != nullptr && *alive)
                        bridgePtr->fdReady (f);
                }, mask);
                return true;
            },
            [] (const clap_host_t* h, int fd, clap_posix_fd_flags_t flags) -> bool
            {
                auto& b = from (h);
                if (b.fds.count (fd) == 0)
                    return false;
                juce::LinuxEventLoop::unregisterFdCallback (fd);
                b.fds.erase (fd);
                return fdSupport.register_fd (h, fd, flags);
            },
            [] (const clap_host_t* h, int fd) -> bool
            {
                auto& b = from (h);
                if (b.fds.erase (fd) == 0)
                    return false;
                juce::LinuxEventLoop::unregisterFdCallback (fd);
                return true;
            }
        };

        if (std::strcmp (id, CLAP_EXT_POSIX_FD_SUPPORT) == 0) return &fdSupport;
       #endif

        return nullptr;
    }

    //==========================================================================
    // The native view a CLAP editor is embedded in, one kind per platform.
   #if JUCE_MAC
    constexpr const char* windowApi = CLAP_WINDOW_API_COCOA;
    constexpr bool windowInPixels = false;   // Cocoa sizes are points; set_scale is not used

    /** A plain, flipped NSView for the plug-in to add its own view to; made through the Objective-C
        runtime so this file stays C++. Returned retained. */
    void* createParentNSView()
    {
        JUCE_BEGIN_IGNORE_WARNINGS_GCC_LIKE ("-Wnullable-to-nonnull-conversion")
        static Class viewClass = []
        {
            const auto* name = "TorqwaveClapParentView";
            if (auto existing = (Class) objc_getClass (name))
                return existing;
            auto c = objc_allocateClassPair ((Class) objc_getClass ("NSView"), name, 0);
            using BoolGetter = BOOL (*) (id, SEL);
            BoolGetter yes = [] (id, SEL) -> BOOL { return YES; };
           #if defined (__arm64__) || defined (__aarch64__)
            const char* types = "B@:";
           #else
            const char* types = "c@:";
           #endif
            class_addMethod (c, sel_registerName ("isFlipped"), reinterpret_cast<IMP> (yes), types);
            class_addMethod (c, sel_registerName ("isOpaque"), reinterpret_cast<IMP> (yes), types);
            objc_registerClassPair (c);
            return c;
        }();

        using Send = id (*) (id, SEL);
        const auto send = reinterpret_cast<Send> (objc_msgSend);
        return send (send ((id) viewClass, sel_registerName ("alloc")), sel_registerName ("init"));
        JUCE_END_IGNORE_WARNINGS_GCC_LIKE
    }

    struct ParentView final : public juce::NSViewComponent
    {
        ParentView()
        {
            auto* view = createParentNSView();
            setView (view);   // retains it
            reinterpret_cast<void (*) (id, SEL)> (objc_msgSend) ((id) view, sel_registerName ("release"));
        }

        /** Sets the NSView frame before gui.set_parent() so plug-ins inspecting parent bounds
            before the window peer attaches see the queried size instead of CGRectZero. */
        void setInitialFrame (int w, int h)
        {
            if (auto* v = reinterpret_cast<id> (getView()))
            {
                struct CGRectPod { double x, y, w, h; };
                const CGRectPod r { 0.0, 0.0, (double) juce::jmax (1, w), (double) juce::jmax (1, h) };
                reinterpret_cast<void (*) (id, SEL, CGRectPod)> (objc_msgSend) (v, sel_registerName ("setFrame:"), r);
            }
        }

        clap_window_t getWindow() const
        {
            clap_window_t w {};
            w.api = windowApi;
            w.cocoa = getView();
            return w;
        }
    };
   #elif JUCE_WINDOWS
    constexpr const char* windowApi = CLAP_WINDOW_API_WIN32;
    constexpr bool windowInPixels = true;

    /** As JUCE's LV2 host does: a child HWND of our own, which the plug-in's window goes inside. */
    struct ParentView final : public juce::HWNDComponent
    {
        ParentView()
        {
            setOpaque (true);
            inner.addToDesktop (0);
            if (auto* peer = inner.getPeer())
                setHWND (peer->getNativeHandle());
        }

        void setInitialFrame (int, int) {}
        void paint (juce::Graphics& g) override { g.fillAll (juce::Colours::black); }

        clap_window_t getWindow() const
        {
            clap_window_t w {};
            w.api = windowApi;
            w.win32 = getHWND();
            return w;
        }

    private:
        struct Inner final : public juce::Component
        {
            Inner() { setOpaque (true); }
            void paint (juce::Graphics& g) override { g.fillAll (juce::Colours::black); }
        };

        Inner inner;
    };
   #elif JUCE_LINUX || JUCE_BSD
    constexpr const char* windowApi = CLAP_WINDOW_API_X11;
    constexpr bool windowInPixels = true;

    struct ParentView final : public juce::XEmbedComponent
    {
        ParentView() : XEmbedComponent (true, false) { setOpaque (true); }
        ~ParentView() override { removeClient(); }

        void setInitialFrame (int, int) {}

        clap_window_t getWindow()
        {
            clap_window_t w {};
            w.api = windowApi;
            w.x11 = getHostWindowID();
            return w;
        }
    };
   #else
    constexpr const char* windowApi = nullptr;
    constexpr bool windowInPixels = false;
    struct ParentView final : public juce::Component
    {
        void setInitialFrame (int, int) {}
        clap_window_t getWindow() const { return {}; }
    };
   #endif

    //==========================================================================
    /** A CLAP plug-in's own window, embedded (never floating) in the editor's native view.
        Sizes cross in the plug-in's units: points on macOS, physical pixels on Windows and Linux. */
    class ClapEditor final : public juce::AudioProcessorEditor
    {
    public:
        /** Null when the plug-in has no embeddable window for this platform, or refuses to make one. */
        static std::unique_ptr<ClapEditor> create (ClapPluginInstance& owner, const clap_plugin_t* plugin, const clap_plugin_gui_t* gui)
        {
            if constexpr (windowApi == nullptr)
                return nullptr;

            if (plugin == nullptr || gui == nullptr || gui->is_api_supported == nullptr
                || gui->create == nullptr || gui->destroy == nullptr || gui->set_parent == nullptr)
                return nullptr;

            if (! gui->is_api_supported (plugin, windowApi, false) || ! gui->create (plugin, windowApi, false))
                return nullptr;

            auto editor = std::make_unique<ClapEditor> (owner, plugin, *gui);
            if (! editor->attach())
                return nullptr;   // its destructor destroys the plug-in's window
            return editor;
        }

        ClapEditor (ClapPluginInstance& owner, const clap_plugin_t* p, const clap_plugin_gui_t& g)
            : AudioProcessorEditor (owner), plugin (p), gui (g)
        {
            setOpaque (true);
            addAndMakeVisible (view);

            if constexpr (windowInPixels)
            {
                if (const auto* display = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay())
                    scale = juce::jmax (1.0, display->scale);
                if (gui.set_scale != nullptr)
                    gui.set_scale (plugin, scale);
            }

            uint32_t w = 0, h = 0;
            if (gui.get_size != nullptr && gui.get_size (plugin, &w, &h) && w > 0 && h > 0)
                setSize (toLogical (w), toLogical (h));
            else
                setSize (400, 300);

            view.setInitialFrame (getWidth(), getHeight());
            editorResizeHintsChanged();
        }

        ~ClapEditor() override
        {
            if (shown && gui.hide != nullptr)
                gui.hide (plugin);
            gui.destroy (plugin);
        }

        void paint (juce::Graphics& g) override { g.fillAll (juce::Colours::black); }

        void resized() override
        {
            view.setBounds (getLocalBounds());

            if (! attached || followingPlugin || ! canResize || gui.set_size == nullptr)
                return;

            // The host resized the window: the plug-in may round the size to one it can take.
            auto w = toPlugin (getWidth()), h = toPlugin (getHeight());
            if (gui.adjust_size != nullptr)
                gui.adjust_size (plugin, &w, &h);
            gui.set_size (plugin, w, h);

            const auto lw = toLogical (w), lh = toLogical (h);
            if (lw != getWidth() || lh != getHeight())
            {
                const juce::ScopedValueSetter<bool> following (followingPlugin, true);
                setSize (lw, lh);
            }
        }

        /** clap_host_gui::request_resize, on the message thread. */
        void editorResizeRequested (uint32_t w, uint32_t h)
        {
            {
                const juce::ScopedValueSetter<bool> following (followingPlugin, true);
                setSize (toLogical (w), toLogical (h));
            }
            // Per CLAP ext/gui.h, gui.set_size() is only valid when can_resize() is true.
            if (canResize && gui.set_size != nullptr)
                gui.set_size (plugin, w, h);
        }

        /** clap_host_gui::resize_hints_changed, on the message thread (and once at the start). */
        void editorResizeHintsChanged()
        {
            canResize = gui.can_resize != nullptr && gui.can_resize (plugin);
            setResizable (canResize, false);
        }

    private:
        const clap_plugin_t* plugin;
        const clap_plugin_gui_t& gui;
        ParentView view;
        double scale = 1.0;   // the plug-in's pixels per JUCE pixel
        bool attached = false, shown = false, canResize = false, followingPlugin = false;

        int toLogical (uint32_t v) const noexcept { return juce::jmax (1, juce::roundToInt ((double) v / scale)); }
        uint32_t toPlugin (int v) const noexcept  { return (uint32_t) juce::jmax (1, juce::roundToInt ((double) v * scale)); }

        bool attach()
        {
            const auto window = view.getWindow();
            if (! gui.set_parent (plugin, &window))
                return false;
            attached = true;
            shown = gui.show == nullptr || gui.show (plugin);
            return true;
        }

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ClapEditor)
    };

    juce::AudioProcessorEditor* ClapPluginInstance::createEditor()
    {
        if (auto editor = ClapEditor::create (*this, plugin, extGui))
            return editor.release();
        return new juce::GenericAudioProcessorEditor (*this);
    }

    void ClapPluginInstance::editorResizeRequested (uint32_t width, uint32_t height)
    {
        if (auto* editor = dynamic_cast<ClapEditor*> (getActiveEditor()))
            editor->editorResizeRequested (width, height);
    }

    void ClapPluginInstance::editorResizeHintsChanged()
    {
        if (auto* editor = dynamic_cast<ClapEditor*> (getActiveEditor()))
            editor->editorResizeHintsChanged();
    }

    std::unique_ptr<juce::AudioPluginInstance> instantiateFromFactory (std::shared_ptr<LoadedModule> mod,
                                                                       const clap_plugin_factory_t* factory,
                                                                       const juce::File& file,
                                                                       const juce::String& wantedId,
                                                                       double sampleRate, int blockSize,
                                                                       juce::String& error)
    {
        if (factory == nullptr || factory->get_plugin_count == nullptr || factory->get_plugin_descriptor == nullptr || factory->create_plugin == nullptr)
        {
            error = "CLAP factory missing required callbacks.";
            return nullptr;
        }

        const auto count = factory->get_plugin_count (factory);
        const clap_plugin_descriptor_t* chosen = nullptr;

        for (uint32_t i = 0; i < count; ++i)
        {
            const auto* d = factory->get_plugin_descriptor (factory, i);
            if (d == nullptr || d->id == nullptr)
                continue;
            if (wantedId.isEmpty() || wantedId == juce::String::fromUTF8 (d->id))
            {
                chosen = d;
                break;
            }
        }

        if (chosen == nullptr)
        {
            error = "CLAP plug-in ID not found: " + wantedId;
            return nullptr;
        }

        auto bridge = std::make_unique<HostBridge>();
        const auto* plugin = factory->create_plugin (factory, bridge->getHost(), chosen->id);
        if (plugin == nullptr)
        {
            error = "CLAP factory failed to create plug-in " + juce::String::fromUTF8 (chosen->id);
            return nullptr;
        }

        bridge->attachPlugin (plugin);

        if (plugin->init != nullptr && ! plugin->init (plugin))
        {
            if (plugin->destroy != nullptr)
                plugin->destroy (plugin);
            bridge->detach();
            error = "CLAP plugin::init() failed for " + juce::String::fromUTF8 (chosen->id);
            return nullptr;
        }

        auto inst = std::make_unique<ClapPluginInstance> (std::move (mod), std::move (bridge), plugin, makeDescription (file, chosen));
        inst->setRateAndBufferSizeDetails (sampleRate, blockSize);
        return inst;
    }

    //==========================================================================
    class ClapPluginFormat final : public juce::AudioPluginFormat
    {
    public:
        juce::String getName() const override { return formatName; }

        void findAllTypesForFile (juce::OwnedArray<juce::PluginDescription>& results, const juce::String& fileOrId) override
        {
            const auto [path, wantedId] = decodeIdentifier (fileOrId);
            const juce::File f (path);
            juce::String err;
            auto mod = loadModule (f, err);
            if (mod == nullptr || mod->entry == nullptr || mod->entry->get_factory == nullptr)
                return;

            const auto* factory = static_cast<const clap_plugin_factory_t*> (mod->entry->get_factory (CLAP_PLUGIN_FACTORY_ID));
            if (factory == nullptr || factory->get_plugin_count == nullptr || factory->get_plugin_descriptor == nullptr)
                return;

            const auto count = factory->get_plugin_count (factory);
            for (uint32_t i = 0; i < count; ++i)
            {
                const auto* desc = factory->get_plugin_descriptor (factory, i);
                if (desc == nullptr)
                    continue;
                if (wantedId.isEmpty() || (desc->id != nullptr && wantedId == juce::String::fromUTF8 (desc->id)))
                    results.add (new juce::PluginDescription (makeDescription (f, desc)));
            }
        }

        bool fileMightContainThisPluginType (const juce::String& fileOrId) override
        {
            const auto [path, _] = decodeIdentifier (fileOrId);
            const juce::File f (path);
            return f.hasFileExtension (".clap") && f.exists();
        }

        juce::String getNameOfPluginFromIdentifier (const juce::String& fileOrId) override
        {
            const auto [path, pid] = decodeIdentifier (fileOrId);
            return pid.isNotEmpty() ? pid : juce::File (path).getFileNameWithoutExtension();
        }

        bool pluginNeedsRescanning (const juce::PluginDescription&) override { return false; }

        bool doesPluginStillExist (const juce::PluginDescription& d) override
        {
            const auto [path, _] = decodeIdentifier (d.fileOrIdentifier);
            return juce::File (path).exists();
        }

        bool canScanForPlugins() const override { return true; }
        bool isTrivialToScan() const override   { return false; }

        juce::StringArray searchPathsForPlugins (const juce::FileSearchPath& dirs, bool recursive, bool) override
        {
            juce::StringArray found;
            for (int i = 0; i < dirs.getNumPaths(); ++i)
            {
                const auto dir = dirs[i];
                if (! dir.isDirectory())
                    continue;
                // On macOS .clap is a bundle directory; on Windows/Linux it's a file.
                const int what = juce::File::findFilesAndDirectories;
                for (const auto& entry : dir.findChildFiles (what, recursive, "*.clap"))
                    found.addIfNotAlreadyThere (entry.getFullPathName());
            }
            return found;
        }

        juce::FileSearchPath getDefaultLocationsToSearch() override { return defaultSearchPaths(); }
        bool requiresUnblockedMessageThreadDuringCreation (const juce::PluginDescription&) const override { return false; }

    protected:
        void createPluginInstance (const juce::PluginDescription& d, double sampleRate, int blockSize, PluginCreationCallback done) override
        {
            const auto [path, wantedId] = decodeIdentifier (d.fileOrIdentifier);
            const juce::File f (path);
            juce::String err;
            auto mod = loadModule (f, err);
            if (mod == nullptr)
            {
                done (nullptr, err);
                return;
            }

            const auto* factory = mod->entry->get_factory != nullptr
                ? static_cast<const clap_plugin_factory_t*> (mod->entry->get_factory (CLAP_PLUGIN_FACTORY_ID))
                : nullptr;
            auto inst = instantiateFromFactory (std::move (mod), factory, f, wantedId, sampleRate, blockSize, err);
            done (std::move (inst), err);
        }
    };
}

std::unique_ptr<juce::AudioPluginFormat> createFormat()
{
    return std::make_unique<ClapPluginFormat>();
}

juce::FileSearchPath defaultSearchPaths()
{
    juce::FileSearchPath paths;
   #if JUCE_MAC
    paths.add (juce::File ("/Library/Audio/Plug-Ins/CLAP"));
    paths.add (juce::File::getSpecialLocation (juce::File::userHomeDirectory).getChildFile ("Library/Audio/Plug-Ins/CLAP"));
   #elif JUCE_WINDOWS
    const auto common = juce::SystemStats::getEnvironmentVariable ("CommonProgramFiles", "C:\\Program Files\\Common Files");
    paths.add (juce::File (common).getChildFile ("CLAP"));
    const auto local = juce::SystemStats::getEnvironmentVariable ("LOCALAPPDATA", {});
    if (local.isNotEmpty())
        paths.add (juce::File (local).getChildFile ("Programs\\Common\\CLAP"));
   #else
    paths.add (juce::File ("/usr/lib/clap"));
    paths.add (juce::File ("/usr/local/lib/clap"));
    paths.add (juce::File::getSpecialLocation (juce::File::userHomeDirectory).getChildFile (".clap"));
   #endif

    const auto env = juce::SystemStats::getEnvironmentVariable ("CLAP_PATH", {});
    if (env.isNotEmpty())
    {
        const auto sep =
           #if JUCE_WINDOWS
            ";";
           #else
            ":";
           #endif
        for (const auto& p : juce::StringArray::fromTokens (env, sep, {}))
            if (p.trim().isNotEmpty())
                paths.addIfNotAlreadyThere (juce::File (p.trim()));
    }
    return paths;
}

std::unique_ptr<juce::AudioPluginInstance> createFromEntry (const clap_plugin_entry_t* entry,
                                                            const juce::String& pluginId,
                                                            double sampleRate, int maxBlockSize,
                                                            juce::String& error)
{
    if (entry == nullptr || entry->get_factory == nullptr)
    {
        error = "Invalid CLAP entry point.";
        return nullptr;
    }

    auto mod = std::make_shared<LoadedModule>();
    mod->entry = entry;
    mod->ownsEntry = false;
    const auto* factory = static_cast<const clap_plugin_factory_t*> (entry->get_factory (CLAP_PLUGIN_FACTORY_ID));
    return instantiateFromFactory (std::move (mod), factory, juce::File(), pluginId, sampleRate, maxBlockSize, error);
}
}
