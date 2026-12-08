#include "ClapHost.h"
#include <atomic>
#include <cstring>
#include <mutex>

namespace ClapHost
{
namespace
{
    /** Resolves the native shared-library path inside a .clap bundle (macOS) or file (Windows/Linux). */
    torq::File resolveModuleBinary (const torq::File& clapPath)
    {
       #if TORQ_MAC
        if (clapPath.isDirectory())
        {
            const auto macosDir = clapPath.getChildFile ("Contents/MacOS");
            if (macosDir.isDirectory())
            {
                const auto plist = clapPath.getChildFile ("Contents/Info.plist");
                if (plist.existsAsFile())
                {
                    if (const auto xml = torq::parseXML (plist))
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
                auto files = macosDir.findChildFiles (torq::File::findFiles, false);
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
        torq::DynamicLibrary library;
        const clap_plugin_entry_t* entry = nullptr;
        bool initialized = false;
        bool ownsEntry = true;

        ~LoadedModule()
        {
            if (ownsEntry && initialized && entry != nullptr && entry->deinit != nullptr)
                entry->deinit();
        }
    };

    struct ClapModuleCache
    {
        std::mutex mutex;
        std::map<std::string, std::weak_ptr<LoadedModule>> modules;
    };

    ClapModuleCache& clapModuleCache()
    {
        static auto& cache = *new ClapModuleCache();
        return cache;
    }

    std::shared_ptr<LoadedModule> loadModule (const torq::File& clapPath, torq::String& error)
    {
        const auto bin = resolveModuleBinary (clapPath);
        if (! bin.existsAsFile())
        {
            error = "CLAP binary not found at " + clapPath.getFullPathName();
            return nullptr;
        }

        const std::string key = bin.getFullPathName().toStdString();
        auto& cache = clapModuleCache();
        std::lock_guard<std::mutex> lock (cache.mutex);
        if (auto it = cache.modules.find (key); it != cache.modules.end())
            if (auto existing = it->second.lock())
                return existing;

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

        cache.modules[key] = mod;
        return mod;
    }

    torq::String encodeIdentifier (const torq::String& filePath, const torq::String& pluginId)
    {
        return filePath + "|" + pluginId;
    }

    std::pair<torq::String, torq::String> decodeIdentifier (const torq::String& id)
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

    torq::PluginDescription makeDescription (const torq::File& file, const clap_plugin_descriptor_t* desc)
    {
        torq::PluginDescription d;
        d.pluginFormatName = formatName;
        d.name = d.descriptiveName = (desc != nullptr && desc->name != nullptr) ? torq::String::fromUTF8 (desc->name) : file.getFileNameWithoutExtension();
        d.manufacturerName = (desc != nullptr && desc->vendor != nullptr && desc->vendor[0] != '\0') ? torq::String::fromUTF8 (desc->vendor) : "Unknown";
        d.version = (desc != nullptr && desc->version != nullptr) ? torq::String::fromUTF8 (desc->version) : "1.0";
        const auto clapId = (desc != nullptr && desc->id != nullptr) ? torq::String::fromUTF8 (desc->id) : d.name;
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

        std::vector<AnyEvent> events;

        void clear() { events.clear(); }

        void addNote (uint16_t type, uint32_t sampleOffset, int16_t channel, int16_t key, double velocity)
        {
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

        void addRawMidi (uint32_t sampleOffset, const uint8_t* bytes, int size)
        {
            if (size <= 0 || size > 3)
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

        void addParamValue (uint32_t sampleOffset, clap_id paramId, void* cookie, double plainValue)
        {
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
            AnyEvent copy {};
            std::memcpy (&copy, ev, ev->size);
            q->events.push_back (copy);
            return true;
        }

        clap_input_events_t asInput() noexcept   { return { this, &inSize, &inGet }; }
        clap_output_events_t asOutput() noexcept { return { this, &outPush }; }
    };

    /** Per-instance CLAP host context (outlives clap_plugin_t::destroy). */
    struct ClapHostContext
    {
        clap_host_t host {};
        clap_host_gui_t hostGui {};
        clap_host_params_t hostParams {};
        clap_host_latency_t hostLatency {};
        std::atomic<bool> alive { true };
        const clap_plugin_t* plugin = nullptr;
        std::mutex resizeMutex;
        std::function<void (int, int)> onResize;
        std::function<void()> onParamsFlush;
        std::function<void()> onParamsRescan;
        std::function<void()> onLatencyChanged;

        ClapHostContext()
        {
            hostGui.resize_hints_changed = [] (const clap_host_t*) {};
            hostGui.request_resize = [] (const clap_host_t* h, uint32_t w, uint32_t hgt) -> bool
            {
                auto* ctx = h ? static_cast<ClapHostContext*> (h->host_data) : nullptr;
                if (! ctx || ! ctx->alive.load() || w == 0 || hgt == 0)
                    return false;
                std::function<void (int, int)> cb;
                {
                    std::lock_guard<std::mutex> lk (ctx->resizeMutex);
                    cb = ctx->onResize;
                }
                if (! cb)
                    return false;
                const int iw = (int) w;
                const int ih = (int) hgt;
                torq::MessageManager::callAsync ([cb = std::move (cb), iw, ih]() { cb (iw, ih); });
                return true;
            };
            hostGui.request_show = [] (const clap_host_t*) -> bool { return true; };
            hostGui.request_hide = [] (const clap_host_t*) -> bool { return true; };
            hostGui.closed = [] (const clap_host_t*, bool) {};

            hostParams.rescan = [] (const clap_host_t* h, clap_param_rescan_flags)
            {
                auto* ctx = h ? static_cast<ClapHostContext*> (h->host_data) : nullptr;
                if (! ctx || ! ctx->alive.load()) return;
                torq::MessageManager::callAsync ([ctx]() {
                    if (ctx->alive.load() && ctx->onParamsRescan) ctx->onParamsRescan();
                });
            };
            hostParams.clear = [] (const clap_host_t*, clap_id, clap_param_clear_flags) {};
            hostParams.request_flush = [] (const clap_host_t* h)
            {
                auto* ctx = h ? static_cast<ClapHostContext*> (h->host_data) : nullptr;
                if (! ctx || ! ctx->alive.load()) return;
                torq::MessageManager::callAsync ([ctx]() {
                    if (ctx->alive.load() && ctx->onParamsFlush) ctx->onParamsFlush();
                });
            };

            hostLatency.changed = [] (const clap_host_t* h)
            {
                auto* ctx = h ? static_cast<ClapHostContext*> (h->host_data) : nullptr;
                if (! ctx || ! ctx->alive.load()) return;
                torq::MessageManager::callAsync ([ctx]() {
                    if (ctx->alive.load() && ctx->onLatencyChanged) ctx->onLatencyChanged();
                });
            };

            host.clap_version = CLAP_VERSION;
            host.host_data = this;
            host.name = "Torqwave";
            host.vendor = "Torqwave";
            host.url = "https://bobclawblaw.github.io/torqwave/";
            host.version = "0.25.0";
            host.get_extension = [] (const clap_host_t* h, const char* id) -> const void*
            {
                auto* ctx = h ? static_cast<ClapHostContext*> (h->host_data) : nullptr;
                if (! ctx || ! id) return nullptr;
                if (std::strcmp (id, CLAP_EXT_GUI) == 0)     return &ctx->hostGui;
                if (std::strcmp (id, CLAP_EXT_PARAMS) == 0)  return &ctx->hostParams;
                if (std::strcmp (id, CLAP_EXT_LATENCY) == 0) return &ctx->hostLatency;
                return nullptr;
            };
            host.request_restart = [] (const clap_host_t*) {};
            host.request_process = [] (const clap_host_t*) {};
            host.request_callback = [] (const clap_host_t* h)
            {
                auto* ctx = h ? static_cast<ClapHostContext*> (h->host_data) : nullptr;
                if (! ctx || ! ctx->alive.load()) return;
                torq::MessageManager::callAsync ([ctx]()
                {
                    if (ctx->alive.load() && ctx->plugin != nullptr && ctx->plugin->on_main_thread != nullptr)
                        ctx->plugin->on_main_thread (ctx->plugin);
                });
            };
        }
    };

    /** Lightweight tq::AudioProcessor bridge so TorqCore's native Cocoa/platform host embeds CLAP GUIs. */
    class ClapNativeGuiBridge final : public tq::AudioProcessor
    {
    public:
        ClapNativeGuiBridge (const clap_plugin_t* p, const clap_plugin_gui_t* g, ClapHostContext* ctx)
            : plugin (p), extGui (g), hostCtx (ctx) {}

        ~ClapNativeGuiBridge() override { destroyNativeEditorView (nullptr); }

        std::string getName() const override { return "CLAP GUI"; }
        void prepareToPlay (double, int) override {}
        void processBlock (tq::AudioBuffer<float>&, tq::MidiBuffer&) override {}

        bool hasNativeEditor() const noexcept override
        {
            if (plugin == nullptr || extGui == nullptr || extGui->is_api_supported == nullptr
                || extGui->create == nullptr || extGui->set_parent == nullptr)
                return false;
           #if TORQ_MAC
            return extGui->is_api_supported (plugin, CLAP_WINDOW_API_COCOA, false);
           #elif TORQ_IOS
            return false;
           #elif TORQ_WINDOWS
            return extGui->is_api_supported (plugin, CLAP_WINDOW_API_WIN32, false);
           #else
            return extGui->is_api_supported (plugin, CLAP_WINDOW_API_X11, false);
           #endif
        }

        void* createNativeEditorView (void* parentNativeView, int& widthOut, int& heightOut) override
        {
           #if TORQ_IOS
            torq::ignoreUnused (parentNativeView, widthOut, heightOut);
            return nullptr;
           #else
            if (! hasNativeEditor() || parentNativeView == nullptr)
                return nullptr;
            destroyNativeEditorView (nullptr);

           #if TORQ_MAC
            const char* api = CLAP_WINDOW_API_COCOA;
           #elif TORQ_WINDOWS
            const char* api = CLAP_WINDOW_API_WIN32;
           #else
            const char* api = CLAP_WINDOW_API_X11;
           #endif

            if (! extGui->create (plugin, api, false))
                return nullptr;

            uint32_t w = 640, h = 420;
            if (extGui->get_size != nullptr && extGui->get_size (plugin, &w, &h))
            {
                widthOut  = torq::jmax (120, (int) w);
                heightOut = torq::jmax (100, (int) h);
            }

            clap_window_t win {};
            win.api = api;
           #if TORQ_MAC
            win.cocoa = parentNativeView;
           #elif TORQ_WINDOWS
            win.win32 = parentNativeView;
           #else
            win.x11 = reinterpret_cast<clap_xwnd> (parentNativeView);
           #endif

            if (! extGui->set_parent (plugin, &win))
            {
                if (extGui->destroy != nullptr)
                    extGui->destroy (plugin);
                return nullptr;
            }
            if (extGui->show != nullptr)
                extGui->show (plugin);

            // Re-query size after attach/show in case the plug-in adjusted it.
            if (extGui->get_size != nullptr && extGui->get_size (plugin, &w, &h) && w >= 120 && h >= 100)
            {
                widthOut  = (int) w;
                heightOut = (int) h;
            }

            guiOpen = true;
            return parentNativeView;
           #endif
        }

        void resizeNativeEditorView (int width, int height) override
        {
            if (! guiOpen || plugin == nullptr || extGui == nullptr || width <= 0 || height <= 0)
                return;
            if (extGui->can_resize != nullptr && ! extGui->can_resize (plugin))
                return;
            uint32_t w = (uint32_t) width;
            uint32_t h = (uint32_t) height;
            if (extGui->adjust_size != nullptr)
                extGui->adjust_size (plugin, &w, &h);
            if (extGui->set_size != nullptr)
                extGui->set_size (plugin, w, h);
        }

        void setNativeEditorResizeCallback (std::function<void (int, int)> cb) override
        {
            if (! hostCtx) return;
            std::lock_guard<std::mutex> lk (hostCtx->resizeMutex);
            hostCtx->onResize = std::move (cb);
        }

        void destroyNativeEditorView (void*) override
        {
            if (hostCtx)
            {
                std::lock_guard<std::mutex> lk (hostCtx->resizeMutex);
                hostCtx->onResize = nullptr;
            }
            if (guiOpen && plugin != nullptr && extGui != nullptr)
            {
                if (extGui->hide != nullptr)
                    extGui->hide (plugin);
                if (extGui->destroy != nullptr)
                    extGui->destroy (plugin);
                guiOpen = false;
            }
        }

    private:
        const clap_plugin_t* plugin = nullptr;
        const clap_plugin_gui_t* extGui = nullptr;
        ClapHostContext* hostCtx = nullptr;
        bool guiOpen = false;
    };

    //==========================================================================
    class ClapPluginInstance final : public torq::AudioPluginInstance
    {
    public:
        class ClapParameter final : public torq::AudioProcessorParameterWithID
        {
        public:
            ClapParameter (ClapPluginInstance& o, const clap_param_info_t& info)
                : AudioProcessorParameterWithID (torq::ParameterID { torq::String ((torq::int64) info.id), 1 },
                                                 torq::String::fromUTF8 (info.name)),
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
                return (float) torq::jlimit (0.0, 1.0, (currentPlain.load (std::memory_order_relaxed) - minVal) / span);
            }

            void setValue (float newValue) override
            {
                const auto span = maxVal - minVal;
                auto plain = minVal + (double) torq::jlimit (0.0f, 1.0f, newValue) * span;
                if (stepped)
                    plain = std::round (plain);
                currentPlain.store (plain, std::memory_order_relaxed);
                owner.queueParamChange (clapId, cookie, plain);
            }

            float getDefaultValue() const override
            {
                const auto span = maxVal - minVal;
                return span > 0.0 ? (float) torq::jlimit (0.0, 1.0, (defVal - minVal) / span) : 0.0f;
            }

            torq::String getText (float v, int) const override
            {
                const auto plain = minVal + (double) v * (maxVal - minVal);
                if (owner.extParams != nullptr && owner.extParams->value_to_text != nullptr && owner.plugin != nullptr)
                {
                    char buf[128] {};
                    if (owner.extParams->value_to_text (owner.plugin, clapId, plain, buf, sizeof (buf)))
                        return torq::String::fromUTF8 (buf);
                }
                return torq::String (plain, stepped ? 0 : 2);
            }

            float getValueForText (const torq::String& text) const override
            {
                const auto span = maxVal - minVal;
                if (span <= 0.0)
                    return 0.0f;
                return (float) torq::jlimit (0.0, 1.0, (text.getDoubleValue() - minVal) / span);
            }

            void syncPlainFromPlugin (double plain) noexcept
            {
                currentPlain.store (torq::jlimit (minVal, maxVal, plain), std::memory_order_relaxed);
            }

            void syncAndNotifyPlainFromPlugin (double plain)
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

        static BusesProperties probeClapBuses (const clap_plugin_t* p, const torq::PluginDescription& d)
        {
            if (p != nullptr && p->get_extension != nullptr)
            {
                if (const auto* ports = static_cast<const clap_plugin_audio_ports_t*> (p->get_extension (p, CLAP_EXT_AUDIO_PORTS));
                    ports != nullptr && ports->count != nullptr && ports->get != nullptr)
                {
                    BusesProperties bp;
                    const uint32_t nIn = ports->count (p, true);
                    for (uint32_t i = 0; i < nIn; ++i)
                    {
                        clap_audio_port_info_t info {};
                        if (ports->get (p, i, true, &info) && info.channel_count > 0)
                            bp = bp.withInput (info.name[0] ? torq::String::fromUTF8 (info.name) : (i == 0 ? torq::String ("Input") : torq::String ("Sidechain")),
                                               torq::AudioChannelSet::canonicalChannelSet ((int) info.channel_count), true);
                    }
                    const uint32_t nOut = ports->count (p, false);
                    for (uint32_t i = 0; i < nOut; ++i)
                    {
                        clap_audio_port_info_t info {};
                        if (ports->get (p, i, false, &info) && info.channel_count > 0)
                            bp = bp.withOutput (info.name[0] ? torq::String::fromUTF8 (info.name) : torq::String ("Output"),
                                                torq::AudioChannelSet::canonicalChannelSet ((int) info.channel_count), true);
                    }
                    if (nOut > 0)
                        return bp;
                }
            }
            return d.isInstrument
                ? BusesProperties().withOutput ("Output", torq::AudioChannelSet::stereo())
                : BusesProperties().withInput ("Input", torq::AudioChannelSet::stereo())
                                   .withOutput ("Output", torq::AudioChannelSet::stereo());
        }

        ClapPluginInstance (std::shared_ptr<LoadedModule> mod, std::shared_ptr<ClapHostContext> ctx,
                            const clap_plugin_t* p, const torq::PluginDescription& d)
            : AudioPluginInstance (probeClapBuses (p, d)),
              module (std::move (mod)), hostCtx (std::move (ctx)), plugin (p), desc (d)
        {
            if (plugin != nullptr && plugin->get_extension != nullptr)
            {
                extParams     = static_cast<const clap_plugin_params_t*>      (plugin->get_extension (plugin, CLAP_EXT_PARAMS));
                extState      = static_cast<const clap_plugin_state_t*>       (plugin->get_extension (plugin, CLAP_EXT_STATE));
                extLatency    = static_cast<const clap_plugin_latency_t*>     (plugin->get_extension (plugin, CLAP_EXT_LATENCY));
                extTail       = static_cast<const clap_plugin_tail_t*>        (plugin->get_extension (plugin, CLAP_EXT_TAIL));
                extGui        = static_cast<const clap_plugin_gui_t*>         (plugin->get_extension (plugin, CLAP_EXT_GUI));
                extAudioPorts = static_cast<const clap_plugin_audio_ports_t*> (plugin->get_extension (plugin, CLAP_EXT_AUDIO_PORTS));
            }
            hasSidechainInput = (getBusCount (true) > 1 && getChannelCountOfBus (true, 1) > 0);
            if (hostCtx)
            {
                hostCtx->onLatencyChanged = [this] {
                    if (extLatency && extLatency->get && plugin)
                        setLatencySamples ((int) extLatency->get (plugin));
                };
                hostCtx->onParamsRescan = [this] {
                    if (! extParams || ! extParams->get_value || ! plugin) return;
                    for (auto& [pid, cp] : paramMap)
                    {
                        double cur = 0.0;
                        if (extParams->get_value (plugin, pid, &cur))
                            cp->syncAndNotifyPlainFromPlugin (cur);
                    }
                };
                hostCtx->onParamsFlush = [this] {
                    if (! extParams || ! extParams->flush || ! plugin || processing) return;
                    EventQueue flushIn, flushOut;
                    {
                        const torq::SpinLock::ScopedLockType sl (pendingParamLock);
                        for (const auto& pc : pendingParams)
                            flushIn.addParamValue (0, pc.id, pc.cookie, pc.plain);
                        pendingParams.clear();
                    }
                    auto inL = flushIn.asInput();
                    auto outL = flushOut.asOutput();
                    extParams->flush (plugin, &inL, &outL);
                    for (const auto& ev : flushOut.events)
                        if (ev.header.space_id == CLAP_CORE_EVENT_SPACE_ID && ev.header.type == CLAP_EVENT_PARAM_VALUE)
                            if (auto it = paramMap.find (ev.paramValue.param_id); it != paramMap.end())
                                it->second->syncAndNotifyPlainFromPlugin (ev.paramValue.value);
                };
            }

            if (plugin != nullptr && extGui != nullptr)
                guiBridge = std::make_unique<ClapNativeGuiBridge> (plugin, extGui, hostCtx.get());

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
            if (hostCtx)
                hostCtx->alive.store (false);
            guiBridge.reset();
            if (plugin != nullptr)
            {
                if (processing)
                {
                    plugin->stop_processing (plugin);
                    processing = false;
                }
                if (activated)
                {
                    plugin->deactivate (plugin);
                    activated = false;
                }
                plugin->destroy (plugin);
                plugin = nullptr;
            }
            if (hostCtx)
                hostCtx->plugin = nullptr;
        }

        void fillInPluginDescription (torq::PluginDescription& d) const override { d = desc; }
        const torq::String getName() const override { return desc.name; }
        bool acceptsMidi() const override  { return desc.isInstrument || desc.category == "MIDI FX"; }
        bool producesMidi() const override { return desc.category == "MIDI FX"; }
        bool isMidiEffect() const override { return ! desc.isInstrument && desc.category == "MIDI FX"; }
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
                return layout.getMainInputChannelSet().isDisabled() && (out == torq::AudioChannelSet::mono() || out == torq::AudioChannelSet::stereo());
            const auto in = layout.getMainInputChannelSet();
            return in == out && (in == torq::AudioChannelSet::mono() || in == torq::AudioChannelSet::stereo());
        }

        void prepareToPlay (double sampleRate, int maxBlockSize) override
        {
            if (plugin == nullptr)
                return;

            currentRate = torq::jmax (8000.0, sampleRate);
            const auto block = (uint32_t) torq::jmax (1, maxBlockSize);

            if (processing) { plugin->stop_processing (plugin); processing = false; }
            if (activated)  { plugin->deactivate (plugin); activated = false; }

            if (plugin->activate (plugin, currentRate, 1, block))
            {
                activated = true;
                processing = plugin->start_processing (plugin);
            }

            if (extLatency != nullptr && extLatency->get != nullptr)
                setLatencySamples ((int) extLatency->get (plugin));

            inCopy.setSize (2, (int) block);
            sidechainCopy.setSize (2, (int) block);
            outCopy.setSize (2, (int) block);
        }

        void releaseResources() override
        {
            if (plugin != nullptr)
            {
                if (processing) { plugin->stop_processing (plugin); processing = false; }
                if (activated)  { plugin->deactivate (plugin); activated = false; }
            }
        }

        void reset() override
        {
            if (plugin != nullptr && plugin->reset != nullptr && activated)
                plugin->reset (plugin);
        }

        void processBlock (torq::AudioBuffer<float>& buffer, torq::MidiBuffer& midi) override
        {
            const auto numSamples = buffer.getNumSamples();
            if (plugin == nullptr || ! activated || numSamples <= 0)
                return;

            if (! processing)
                processing = plugin->start_processing (plugin);

            if (inCopy.getNumSamples() < numSamples)
            {
                inCopy.setSize (2, numSamples, false, false, true);
                sidechainCopy.setSize (2, numSamples, false, false, true);
                outCopy.setSize (2, numSamples, false, false, true);
            }

            const auto numCh = torq::jmin (2, buffer.getNumChannels());
            inCopy.clear();
            sidechainCopy.clear();
            outCopy.clear();
            for (int c = 0; c < numCh; ++c)
                inCopy.copyFrom (c, 0, buffer, c, 0, numSamples);
            if (numCh == 1)
                inCopy.copyFrom (1, 0, buffer, 0, 0, numSamples);
            if (hasSidechainInput && buffer.getNumChannels() > 2)
            {
                const int scCh = torq::jmin (2, buffer.getNumChannels() - 2);
                for (int c = 0; c < scCh; ++c)
                    sidechainCopy.copyFrom (c, 0, buffer, 2 + c, 0, numSamples);
                if (scCh == 1)
                    sidechainCopy.copyFrom (1, 0, buffer, 2, 0, numSamples);
            }

            inEvents.clear();
            outEvents.clear();

            // Flush queued host parameter changes
            {
                const torq::SpinLock::ScopedLockType sl (pendingParamLock);
                for (const auto& pc : pendingParams)
                    inEvents.addParamValue (0, pc.id, pc.cookie, pc.plain);
                pendingParams.clear();
            }

            // Convert incoming JUCE MIDI to CLAP events
            for (const auto meta : midi)
            {
                const auto msg = meta.getMessage();
                const auto pos = (uint32_t) torq::jlimit (0, numSamples - 1, meta.samplePosition);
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
            float* scPtrs[2] = { sidechainCopy.getWritePointer (0), sidechainCopy.getWritePointer (1) };
            float* outPtrs[2] = { outCopy.getWritePointer (0), outCopy.getWritePointer (1) };

            clap_audio_buffer_t inAudios[2] {};
            inAudios[0].data32 = inPtrs;
            inAudios[0].channel_count = 2;
            inAudios[1].data32 = scPtrs;
            inAudios[1].channel_count = 2;

            clap_audio_buffer_t outAudio {};
            outAudio.data32 = outPtrs;
            outAudio.channel_count = 2;

            auto inList = inEvents.asInput();
            auto outList = outEvents.asOutput();

            const uint32_t inBusCount = desc.isInstrument ? 0u : (hasSidechainInput ? 2u : 1u);
            clap_process_t proc {};
            proc.steady_time = steadyTime;
            proc.frames_count = (uint32_t) numSamples;
            proc.transport = &transport;
            proc.audio_inputs = inBusCount > 0u ? inAudios : nullptr;
            proc.audio_inputs_count = inBusCount;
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
                    if (ev.header.type == CLAP_EVENT_PARAM_VALUE)
                    {
                        if (const auto it = paramMap.find (ev.paramValue.param_id); it != paramMap.end())
                            it->second->syncAndNotifyPlainFromPlugin (ev.paramValue.value);
                    }
                    else if (ev.header.type == CLAP_EVENT_PARAM_GESTURE_BEGIN)
                    {
                        if (const auto it = paramMap.find (ev.gesture.param_id); it != paramMap.end())
                            it->second->beginChangeGesture();
                    }
                    else if (ev.header.type == CLAP_EVENT_PARAM_GESTURE_END)
                    {
                        if (const auto it = paramMap.find (ev.gesture.param_id); it != paramMap.end())
                            it->second->endChangeGesture();
                    }
                    else if (producesMidi())
                    {
                        const auto pos = (int) torq::jlimit (0u, (uint32_t) (numSamples - 1), ev.header.time);
                        if (ev.header.type == CLAP_EVENT_NOTE_ON)
                            midi.addEvent (torq::MidiMessage::noteOn (ev.note.channel + 1, ev.note.key, (float) ev.note.velocity), pos);
                        else if (ev.header.type == CLAP_EVENT_NOTE_OFF)
                            midi.addEvent (torq::MidiMessage::noteOff (ev.note.channel + 1, ev.note.key, (float) ev.note.velocity), pos);
                        else if (ev.header.type == CLAP_EVENT_MIDI)
                        {
                            const uint8_t st = ev.midi.data[0];
                            int mlen = 3;
                            if (st >= 0xf8u || st == 0xf6u) mlen = 1;
                            else if ((st & 0xf0u) == 0xc0u || (st & 0xf0u) == 0xd0u || st == 0xf1u || st == 0xf3u) mlen = 2;
                            midi.addEvent (ev.midi.data, mlen, pos);
                        }
                    }
                }
            }
        }

        torq::AudioProcessorEditor* createEditor() override
        {
            if (guiBridge != nullptr && guiBridge->hasNativeEditor())
                if (auto* native = torq::createNativeHostedPluginEditor (*this, *guiBridge))
                    return native;
            return new torq::GenericAudioProcessorEditor (*this);
        }
        bool hasEditor() const override { return true; }

        int getNumPrograms() override { return 1; }
        int getCurrentProgram() override { return 0; }
        void setCurrentProgram (int) override {}
        const torq::String getProgramName (int) override { return {}; }
        void changeProgramName (int, const torq::String&) override {}

        void getStateInformation (torq::MemoryBlock& dest) override
        {
            if (extState == nullptr || extState->save == nullptr || plugin == nullptr)
                return;

            struct Writer { torq::MemoryBlock* out; };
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
            const torq::SpinLock::ScopedLockType sl (pendingParamLock);
            pendingParams.push_back ({ id, cookie, plain });
        }

    private:
        struct ParamChange { clap_id id; void* cookie; double plain; };

        std::shared_ptr<LoadedModule> module;
        std::shared_ptr<ClapHostContext> hostCtx;
        const clap_plugin_t* plugin = nullptr;
        torq::PluginDescription desc;

        const clap_plugin_params_t*  extParams  = nullptr;
        const clap_plugin_state_t*   extState   = nullptr;
        const clap_plugin_latency_t* extLatency = nullptr;
        const clap_plugin_tail_t*    extTail    = nullptr;
        const clap_plugin_gui_t*          extGui        = nullptr;
        const clap_plugin_audio_ports_t*  extAudioPorts = nullptr;
        std::unique_ptr<ClapNativeGuiBridge> guiBridge;

        bool activated = false, processing = false, hasSidechainInput = false;
        double currentRate = 48000.0;
        int64_t steadyTime = 0;

        torq::AudioBuffer<float> inCopy, sidechainCopy, outCopy;
        EventQueue inEvents, outEvents;
        std::map<clap_id, ClapParameter*> paramMap;
        torq::SpinLock pendingParamLock;
        std::vector<ParamChange> pendingParams;

        TORQ_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ClapPluginInstance)
    };

    std::unique_ptr<torq::AudioPluginInstance> instantiateFromFactory (std::shared_ptr<LoadedModule> mod,
                                                                       const clap_plugin_factory_t* factory,
                                                                       const torq::File& file,
                                                                       const torq::String& wantedId,
                                                                       double sampleRate, int blockSize,
                                                                       torq::String& error)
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
            if (wantedId.isEmpty() || wantedId == torq::String::fromUTF8 (d->id))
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

        auto hostCtx = std::make_shared<ClapHostContext>();
        const auto* plugin = factory->create_plugin (factory, &hostCtx->host, chosen->id);
        if (plugin == nullptr)
        {
            error = "CLAP factory failed to create plug-in " + torq::String::fromUTF8 (chosen->id);
            return nullptr;
        }
        hostCtx->plugin = plugin;

        if (plugin->init != nullptr && ! plugin->init (plugin))
        {
            if (plugin->destroy != nullptr)
                plugin->destroy (plugin);
            hostCtx->plugin = nullptr;
            error = "CLAP plugin::init() failed for " + torq::String::fromUTF8 (chosen->id);
            return nullptr;
        }

        auto inst = std::make_unique<ClapPluginInstance> (std::move (mod), std::move (hostCtx), plugin, makeDescription (file, chosen));
        inst->setRateAndBufferSizeDetails (sampleRate, blockSize);
        return inst;
    }

    //==========================================================================
    class ClapPluginFormat final : public torq::AudioPluginFormat
    {
    public:
        torq::String getName() const override { return formatName; }

        void findAllTypesForFile (torq::OwnedArray<torq::PluginDescription>& results, const torq::String& fileOrId) override
        {
            const auto [path, wantedId] = decodeIdentifier (fileOrId);
            const torq::File f (path);
            torq::String err;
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
                if (wantedId.isEmpty() || (desc->id != nullptr && wantedId == torq::String::fromUTF8 (desc->id)))
                    results.add (new torq::PluginDescription (makeDescription (f, desc)));
            }
        }

        bool fileMightContainThisPluginType (const torq::String& fileOrId) override
        {
            const auto [path, _] = decodeIdentifier (fileOrId);
            const torq::File f (path);
            return f.hasFileExtension (".clap") && f.exists();
        }

        torq::String getNameOfPluginFromIdentifier (const torq::String& fileOrId) override
        {
            const auto [path, pid] = decodeIdentifier (fileOrId);
            return pid.isNotEmpty() ? pid : torq::File (path).getFileNameWithoutExtension();
        }

        bool pluginNeedsRescanning (const torq::PluginDescription&) override { return false; }

        bool doesPluginStillExist (const torq::PluginDescription& d) override
        {
            const auto [path, _] = decodeIdentifier (d.fileOrIdentifier);
            return torq::File (path).exists();
        }

        bool canScanForPlugins() const override { return true; }
        bool isTrivialToScan() const override   { return false; }

        torq::StringArray searchPathsForPlugins (const torq::FileSearchPath& dirs, bool recursive, bool) override
        {
            torq::StringArray found;
            for (int i = 0; i < dirs.getNumPaths(); ++i)
            {
                const auto dir = dirs[i];
                if (! dir.isDirectory())
                    continue;
                // On macOS .clap is a bundle directory; on Windows/Linux it's a file.
                const int what = torq::File::findFilesAndDirectories;
                for (const auto& entry : dir.findChildFiles (what, recursive, "*.clap"))
                    found.addIfNotAlreadyThere (entry.getFullPathName());
            }
            return found;
        }

        torq::FileSearchPath getDefaultLocationsToSearch() override { return defaultSearchPaths(); }
        bool requiresUnblockedMessageThreadDuringCreation (const torq::PluginDescription&) const override { return false; }

    protected:
        void createPluginInstance (const torq::PluginDescription& d, double sampleRate, int blockSize, PluginCreationCallback done) override
        {
            const auto [path, wantedId] = decodeIdentifier (d.fileOrIdentifier);
            const torq::File f (path);
            torq::String err;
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

std::unique_ptr<torq::AudioPluginFormat> createFormat()
{
    return std::make_unique<ClapPluginFormat>();
}

torq::FileSearchPath defaultSearchPaths()
{
    torq::FileSearchPath paths;
   #if TORQ_MAC
    paths.add (torq::File ("/Library/Audio/Plug-Ins/CLAP"));
    paths.add (torq::File::getSpecialLocation (torq::File::userHomeDirectory).getChildFile ("Library/Audio/Plug-Ins/CLAP"));
   #elif TORQ_IOS
    // iPadOS hosts sandboxed AUv3 plug-ins rather than third-party CLAP bundles.
   #elif TORQ_WINDOWS
    const auto common = torq::SystemStats::getEnvironmentVariable ("CommonProgramFiles", "C:\\Program Files\\Common Files");
    paths.add (torq::File (common).getChildFile ("CLAP"));
    const auto local = torq::SystemStats::getEnvironmentVariable ("LOCALAPPDATA", {});
    if (local.isNotEmpty())
        paths.add (torq::File (local).getChildFile ("Programs\\Common\\CLAP"));
   #else
    paths.add (torq::File ("/usr/lib/clap"));
    paths.add (torq::File ("/usr/local/lib/clap"));
    paths.add (torq::File::getSpecialLocation (torq::File::userHomeDirectory).getChildFile (".clap"));
   #endif

    const auto env = torq::SystemStats::getEnvironmentVariable ("CLAP_PATH", {});
    if (env.isNotEmpty())
    {
        const auto sep =
           #if TORQ_WINDOWS
            ";";
           #else
            ":";
           #endif
        for (const auto& p : torq::StringArray::fromTokens (env, sep, {}))
            if (p.trim().isNotEmpty())
                paths.addIfNotAlreadyThere (torq::File (p.trim()));
    }
    return paths;
}

std::unique_ptr<torq::AudioPluginInstance> createFromEntry (const clap_plugin_entry_t* entry,
                                                            const torq::String& pluginId,
                                                            double sampleRate, int maxBlockSize,
                                                            torq::String& error)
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
    return instantiateFromFactory (std::move (mod), factory, torq::File(), pluginId, sampleRate, maxBlockSize, error);
}
}
