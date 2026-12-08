#include "torq/TorqHeader.h"
#include "tq/AudioGraph.h"
#include "tq/Font.h"

#include <algorithm>
#include <cctype>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>
#include <mutex>
#include <sstream>

#if defined(_WIN32)
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #define WIN32_LEAN_AND_MEAN
 #include <windows.h>
 #include <windowsx.h>
 #include <shellapi.h>
 #include <commdlg.h>
 #include <shlobj.h>
#else
 #include <fcntl.h>
 #include <signal.h>
 #include <sys/wait.h>
 #include <unistd.h>
 #if !defined(__APPLE__)
  #include <X11/Xlib.h>
  #include <X11/Xutil.h>
  #include <X11/keysym.h>
  #include <X11/cursorfont.h>
  #undef None
  #undef Status
  #undef Success
  #undef True
  #undef False
  #undef KeyPress
  #undef KeyRelease
  #undef Font
  #undef Time
 #endif
#endif

namespace torq
{
namespace
{
    std::string fourCC (uint32_t v)
    {
        char s[5] {
            static_cast<char> ((v >> 24) & 0xff),
            static_cast<char> ((v >> 16) & 0xff),
            static_cast<char> ((v >> 8) & 0xff),
            static_cast<char> (v & 0xff),
            '\0'
        };
        return std::string (s);
    }

    uint32_t parseFourCC (const String& s)
    {
        const String p = s.paddedRight (' ', 4);
        const auto* c = reinterpret_cast<const uint8_t*> (p.toRawUTF8());
        if (p.getNumBytesAsUTF8() < 4) return 0;
        return (static_cast<uint32_t> (c[0]) << 24)
             | (static_cast<uint32_t> (c[1]) << 16)
             | (static_cast<uint32_t> (c[2]) << 8)
             | static_cast<uint32_t> (c[3]);
    }

    int hashUid (const std::string& s) noexcept
    {
        uint32_t h = 2166136261u;
        for (unsigned char c : s) { h ^= c; h *= 16777619u; }
        return static_cast<int> (h);
    }

    //==========================================================================
    // Clean-room wrapper adapting any tq::AudioProcessor (VST3/AU/LV2) into torq::AudioPluginInstance
    class HostedTqParam final : public AudioProcessorParameterWithID
    {
    public:
        explicit HostedTqParam (tq::AudioParameter& p)
            : AudioProcessorParameterWithID (String (p.id()), String (p.name())), param (p) {}

        [[nodiscard]] float getValue() const override        { return param.getNormalized(); }
        void setValue (float norm) override                  { param.setNormalized (norm); }
        [[nodiscard]] float getDefaultValue() const override { return param.getDefaultNormalized(); }
        [[nodiscard]] String getText (float norm, int) const override { return String (param.formatValue (norm)); }
        void notifyHostValueChanged (float norm) { sendValueChangedMessageToListeners (norm); }
    private:
        tq::AudioParameter& param;
    };

    class HostedTqPluginInstance final : public AudioPluginInstance
    {
    public:
        static BusesProperties makeBuses (const tq::AudioProcessor& proc)
        {
            auto b = BusesProperties()
                         .withInput ("Input", AudioChannelSet::canonicalChannelSet (proc.getNumInputChannels()), proc.getNumInputChannels() > 0)
                         .withOutput ("Output", AudioChannelSet::canonicalChannelSet (jmax (1, proc.getNumOutputChannels())), true);
            if (const int sc = proc.getSidechainInputChannels(); sc > 0)
                b = b.withInput ("Sidechain", AudioChannelSet::canonicalChannelSet (sc), true);
            return b;
        }

        HostedTqPluginInstance (std::unique_ptr<tq::AudioProcessor> proc, PluginDescription desc)
            : AudioPluginInstance (makeBuses (*proc)),
              inner (std::move (proc)), description (std::move (desc))
        {
            for (const auto& p : inner->parameters())
                addParameter (new HostedTqParam (*p));
            inner->onParameterValueChanged = [this] (int idx, float norm)
            {
                const auto& plist = getParameters();
                if (isPositiveAndBelow (idx, plist.size()))
                    if (auto* hp = dynamic_cast<HostedTqParam*> (plist[idx]))
                        hp->notifyHostValueChanged (norm);
            };
            inner->onParameterGestureChanged = [this] (int idx, bool starting)
            {
                const auto& plist = getParameters();
                if (isPositiveAndBelow (idx, plist.size()))
                {
                    if (starting) plist[idx]->beginChangeGesture();
                    else          plist[idx]->endChangeGesture();
                }
            };
            inner->onLatencyChanged = [this] (int newLatency)
            {
                setLatencySamples (newLatency);
            };
        }

        ~HostedTqPluginInstance() override
        {
            if (inner)
            {
                inner->onParameterValueChanged = nullptr;
                inner->onParameterGestureChanged = nullptr;
                inner->onLatencyChanged = nullptr;
            }
        }

        const String getName() const override { return description.name.isNotEmpty() ? description.name : String (inner->getName()); }
        void fillInPluginDescription (PluginDescription& d) const override { d = description; }
        bool acceptsMidi() const override  { return description.isInstrument || (inner && inner->acceptsMidi()); }
        bool producesMidi() const override { return inner && inner->producesMidi(); }
        bool isMidiEffect() const override { return ! description.isInstrument && inner && inner->isMidiEffect(); }
        bool hasEditor() const override { return true; }
        AudioProcessorEditor* createEditor() override
        {
            if (inner && inner->hasNativeEditor())
                if (auto* native = createNativeHostedPluginEditor (*this, *inner))
                    return native;
            return new GenericAudioProcessorEditor (*this);
        }

        void prepareToPlay (double sr, int blk) override
        {
            setRateAndBufferSizeDetails (sr, blk);
            if (inner)
            {
                inner->prepareToPlay (sr, blk);
                setLatencySamples (inner->getLatencySamples());
            }
        }
        void releaseResources() override { if (inner) inner->releaseResources(); }
        void reset() override { if (inner) inner->reset(); }

        void processBlock (AudioBuffer<float>& audio, MidiBuffer& midi) override
        {
            if (! inner) return;
            if (auto* ph = getPlayHead())
            {
                if (auto pos = ph->getPosition())
                {
                    tq::PlayHeadInfo info;
                    if (auto bpm = pos->getBpm()) info.bpm = *bpm;
                    if (auto ts = pos->getTimeSignature()) { info.timeSigNumerator = ts->numerator; info.timeSigDenominator = ts->denominator; }
                    if (auto smp = pos->getTimeInSamples()) info.samplePosition = *smp;
                    if (auto ppq = pos->getPpqPosition()) info.ppqPosition = *ppq;
                    if (auto bar = pos->getPpqPositionOfLastBarStart()) { info.barPositionMusic = *bar; info.hasBarPosition = true; }
                    if (auto lp = pos->getLoopPoints()) { info.cycleStartMusic = lp->ppqStart; info.cycleEndMusic = lp->ppqEnd; info.hasCyclePoints = true; }
                    info.isPlaying = pos->getIsPlaying();
                    info.isLooping = pos->getIsLooping();
                    inner->setPlayHeadInfo (info);
                }
            }
            inner->processBlock (audio, midi);
        }

        void getStateInformation (MemoryBlock& dest) override
        {
            if (! inner) return;
            const auto st = inner->getState();
            dest.replaceAll (st.data(), st.size());
        }

        void setStateInformation (const void* data, int sizeInBytes) override
        {
            if (! inner || ! data || sizeInBytes <= 0) return;
            inner->setState (std::span<const uint8_t> (static_cast<const uint8_t*> (data), static_cast<size_t> (sizeInBytes)));
        }

    private:
        std::unique_ptr<tq::AudioProcessor> inner;
        PluginDescription description;
    };

    //==========================================================================
    // Clean-room VST3 AudioPluginFormat (backed by tq::scanVst3Bundle / instantiateVst3Plugin)
    class Vst3PluginFormat final : public AudioPluginFormat
    {
    public:
        String getName() const override { return "VST3"; }
        bool canScanForPlugins() const override { return true; }

        bool fileMightContainThisPluginType (const String& id) override
        {
            const File f (id);
            return f.exists() && f.hasFileExtension ("vst3");
        }
        String getNameOfPluginFromIdentifier (const String& id) override { return File (id).getFileNameWithoutExtension(); }
        bool pluginNeedsRescanning (const PluginDescription& d) override
        {
            return File (d.fileOrIdentifier).getLastModificationTime() != d.lastFileModTime;
        }
        bool doesPluginStillExist (const PluginDescription& d) override { return File (d.fileOrIdentifier).exists(); }

        FileSearchPath getDefaultLocationsToSearch() override
        {
            FileSearchPath p;
           #if TORQ_MAC
            p.add (File ("/Library/Audio/Plug-Ins/VST3"));
            p.add (File::getSpecialLocation (File::userHomeDirectory).getChildFile ("Library/Audio/Plug-Ins/VST3"));
           #elif TORQ_WINDOWS
            p.add (File ("C:\\Program Files\\Common Files\\VST3"));
           #else
            p.add (File ("/usr/lib/vst3"));
            p.add (File ("/usr/local/lib/vst3"));
            p.add (File::getSpecialLocation (File::userHomeDirectory).getChildFile (".vst3"));
           #endif
            return p;
        }

        StringArray searchPathsForPlugins (const FileSearchPath& dirs, bool recursive, bool) override
        {
            StringArray out;
            auto walk = [&] (auto&& self, const File& dir) -> void
            {
                if (! dir.isDirectory()) return;
                for (const auto& child : dir.findChildFiles (File::findFilesAndDirectories, false, "*"))
                {
                    if (child.hasFileExtension ("vst3"))
                    {
                        // Never recurse inside a .vst3 bundle directory (macOS/Linux/Windows bundle layout)
                        out.addIfNotAlreadyThere (child.getFullPathName());
                    }
                    else if (recursive && child.isDirectory())
                    {
                        self (self, child);
                    }
                }
            };
            for (int i = 0; i < dirs.getNumPaths(); ++i)
                walk (walk, dirs[i]);
            return out;
        }

        void findAllTypesForFile (OwnedArray<PluginDescription>& results, const String& fileOrId) override
        {
            const File f (fileOrId);
            std::string err;
            for (const auto& info : tq::scanVst3Bundle (f.nativePath(), &err))
            {
                auto* d = new PluginDescription();
                d->name = String (info.name);
                d->descriptiveName = d->name;
                d->pluginFormatName = "VST3";
                d->category = String (info.subCategories.empty() ? info.category : info.subCategories);
                d->manufacturerName = String (info.vendor);
                d->fileOrIdentifier = fileOrId;
                d->uniqueId = hashUid (std::string (reinterpret_cast<const char*> (info.classId), 16));
                d->isInstrument = d->category.containsIgnoreCase ("Instrument") || d->category.containsIgnoreCase ("Synth");
                d->numInputChannels = d->isInstrument ? 0 : 2;
                d->numOutputChannels = 2;
                d->lastFileModTime = f.getLastModificationTime();
                d->lastInfoUpdateTime = Time::getCurrentTime();
                results.add (d);
            }
        }

        void createPluginInstance (const PluginDescription& desc, double sr, int blk, PluginCreationCallback cb) override
        {
            std::string err;
            const auto found = tq::scanVst3Bundle (File (desc.fileOrIdentifier).nativePath(), &err);
            for (const auto& info : found)
            {
                if (desc.name.isEmpty() || info.name == desc.name.toStdString() || found.size() == 1)
                {
                    if (auto proc = tq::instantiateVst3Plugin (info, sr, blk, &err))
                    {
                        PluginDescription fullDesc = desc;
                        const String subCat (info.subCategories.empty() ? info.category : info.subCategories);
                        if (fullDesc.category.isEmpty()) fullDesc.category = subCat;
                        if (! fullDesc.isInstrument && (subCat.containsIgnoreCase ("Instrument") || subCat.containsIgnoreCase ("Synth")))
                            fullDesc.isInstrument = true;
                        fullDesc.numInputChannels  = proc->getNumInputChannels();
                        fullDesc.numOutputChannels = proc->getNumOutputChannels();
                        cb (std::make_unique<HostedTqPluginInstance> (std::move (proc), std::move (fullDesc)), {});
                        return;
                    }
                }
            }
            cb (nullptr, String (err.empty() ? "Could not instantiate VST3 plugin" : err));
        }
    };

    //==========================================================================
    // Clean-room 64-bit VST2 AudioPluginFormat (backed by tq::scanVst2Plugin / instantiateVst2Plugin)
    class Vst2PluginFormat final : public AudioPluginFormat
    {
    public:
        static std::pair<String, int32_t> decodeIdentifier (const String& id)
        {
            const int bar = id.lastIndexOfChar ('|');
            if (bar > 0)
            {
                const String tail = id.substring (bar + 1);
                if (tail.containsOnly ("-0123456789"))
                    return { id.substring (0, bar), tail.getIntValue() };
            }
            return { id, 0 };
        }

        String getName() const override { return "VST2"; }
        bool canScanForPlugins() const override { return true; }

        bool fileMightContainThisPluginType (const String& id) override
        {
            const auto [path, _] = decodeIdentifier (id);
            const File f (path);
           #if TORQ_MAC
            return f.exists() && (f.hasFileExtension ("vst") || f.hasFileExtension ("dylib"));
           #elif TORQ_WINDOWS
            return f.existsAsFile() && f.hasFileExtension ("dll");
           #else
            return f.existsAsFile() && f.hasFileExtension ("so");
           #endif
        }

        String getNameOfPluginFromIdentifier (const String& id) override
        {
            const auto [path, _] = decodeIdentifier (id);
            return File (path).getFileNameWithoutExtension();
        }

        bool pluginNeedsRescanning (const PluginDescription& d) override
        {
            const auto [path, _] = decodeIdentifier (d.fileOrIdentifier);
            return File (path).getLastModificationTime() != d.lastFileModTime;
        }

        bool doesPluginStillExist (const PluginDescription& d) override
        {
            const auto [path, _] = decodeIdentifier (d.fileOrIdentifier);
            return File (path).exists();
        }

        FileSearchPath getDefaultLocationsToSearch() override
        {
            FileSearchPath p;
           #if TORQ_MAC
            p.add (File ("/Library/Audio/Plug-Ins/VST"));
            p.add (File::getSpecialLocation (File::userHomeDirectory).getChildFile ("Library/Audio/Plug-Ins/VST"));
           #elif TORQ_WINDOWS
            const String pf = SystemStats::getEnvironmentVariable ("ProgramFiles", "C:\\Program Files");
            const String cpf = SystemStats::getEnvironmentVariable ("CommonProgramFiles", "C:\\Program Files\\Common Files");
            p.add (File (pf).getChildFile ("VSTPlugins"));
            p.add (File (pf).getChildFile ("Steinberg\\VSTPlugins"));
            p.add (File (cpf).getChildFile ("VST2"));
            p.add (File (pf).getChildFile ("VstPlugins"));
           #else
            p.add (File ("/usr/lib/lxvst"));
            p.add (File ("/usr/local/lib/lxvst"));
            p.add (File ("/usr/lib/vst"));
            p.add (File ("/usr/local/lib/vst"));
            p.add (File::getSpecialLocation (File::userHomeDirectory).getChildFile (".vst"));
            p.add (File::getSpecialLocation (File::userHomeDirectory).getChildFile (".lxvst"));
           #endif

            const String env = SystemStats::getEnvironmentVariable ("VST_PATH", {});
            if (env.isNotEmpty())
            {
               #if TORQ_WINDOWS
                const char* sep = ";";
               #else
                const char* sep = ":";
               #endif
                for (const auto& dir : StringArray::fromTokens (env, sep, {}))
                    if (dir.trim().isNotEmpty())
                        p.addIfNotAlreadyThere (File (dir.trim()));
            }
            return p;
        }

        StringArray searchPathsForPlugins (const FileSearchPath& dirs, bool recursive, bool) override
        {
            StringArray out;
            auto walk = [&] (auto&& self, const File& dir) -> void
            {
                if (! dir.isDirectory()) return;
                for (const auto& child : dir.findChildFiles (File::findFilesAndDirectories, false, "*"))
                {
                   #if TORQ_MAC
                    if (child.hasFileExtension ("vst"))
                    {
                        // Never recurse inside a .vst bundle directory on macOS
                        out.addIfNotAlreadyThere (child.getFullPathName());
                    }
                    else if (recursive && child.isDirectory() && ! child.hasFileExtension ("vst3")
                             && ! child.hasFileExtension ("component") && ! child.hasFileExtension ("clap"))
                    {
                        self (self, child);
                    }
                   #elif TORQ_WINDOWS
                    if (child.existsAsFile() && child.hasFileExtension ("dll"))
                    {
                        out.addIfNotAlreadyThere (child.getFullPathName());
                    }
                    else if (recursive && child.isDirectory() && ! child.hasFileExtension ("vst3"))
                    {
                        self (self, child);
                    }
                   #else
                    if (child.existsAsFile() && child.hasFileExtension ("so"))
                    {
                        out.addIfNotAlreadyThere (child.getFullPathName());
                    }
                    else if (recursive && child.isDirectory() && ! child.hasFileExtension ("vst3") && ! child.hasFileExtension ("lv2"))
                    {
                        self (self, child);
                    }
                   #endif
                }
            };
            for (int i = 0; i < dirs.getNumPaths(); ++i)
                walk (walk, dirs[i]);
            return out;
        }

        void findAllTypesForFile (OwnedArray<PluginDescription>& results, const String& fileOrId) override
        {
            const auto [path, wantedShellId] = decodeIdentifier (fileOrId);
            const File f (path);
            std::string err;
            for (const auto& info : tq::scanVst2Plugin (f.nativePath(), &err))
            {
                if (wantedShellId != 0 && info.shellPluginId != wantedShellId)
                    continue;

                auto* d = new PluginDescription();
                d->name = String (info.name);
                d->descriptiveName = d->name;
                d->pluginFormatName = "VST2";
                d->category = String (info.category);
                d->manufacturerName = String (info.vendor);
                d->version = info.version > 0 ? String (info.version) : String();
                d->fileOrIdentifier = info.shellPluginId != 0
                                        ? (path + "|" + String (info.shellPluginId))
                                        : path;
                d->uniqueId = info.uniqueId != 0 ? info.uniqueId : hashUid (info.name + "|" + path.toStdString());
                d->isInstrument = info.isInstrument;
                d->numInputChannels = info.numInputs;
                d->numOutputChannels = info.numOutputs;
                d->lastFileModTime = f.getLastModificationTime();
                d->lastInfoUpdateTime = Time::getCurrentTime();
                results.add (d);
            }
        }

        void createPluginInstance (const PluginDescription& desc, double sr, int blk, PluginCreationCallback cb) override
        {
            const auto [path, shellId] = decodeIdentifier (desc.fileOrIdentifier);
            tq::Vst2PluginInfo info;
            info.binaryPath = File (path).nativePath();
            info.shellPluginId = shellId;
            info.uniqueId = desc.uniqueId;
            info.name = desc.name.toStdString();
            info.vendor = desc.manufacturerName.toStdString();
            info.isInstrument = desc.isInstrument;

            std::string err;
            if (auto proc = tq::instantiateVst2Plugin (info, sr, blk, &err))
            {
                PluginDescription fullDesc = desc;
                fullDesc.pluginFormatName = "VST2";
                if (fullDesc.name.isEmpty()) fullDesc.name = String (proc->getName());
                if (fullDesc.descriptiveName.isEmpty()) fullDesc.descriptiveName = fullDesc.name;
                fullDesc.numInputChannels = proc->getNumInputChannels();
                fullDesc.numOutputChannels = proc->getNumOutputChannels();
                cb (std::make_unique<HostedTqPluginInstance> (std::move (proc), std::move (fullDesc)), {});
                return;
            }
            cb (nullptr, String (err.empty() ? "Could not instantiate VST2 plugin" : err));
        }
    };

    //==========================================================================
    // Clean-room LV2 AudioPluginFormat (backed by tq::scanLv2Bundle / instantiateLv2Plugin)
    class Lv2PluginFormat final : public AudioPluginFormat
    {
    public:
        String getName() const override { return "LV2"; }
        bool canScanForPlugins() const override { return true; }

        bool fileMightContainThisPluginType (const String& id) override
        {
            const File f (id);
            return f.isDirectory() && f.hasFileExtension ("lv2");
        }
        String getNameOfPluginFromIdentifier (const String& id) override { return File (id).getFileNameWithoutExtension(); }
        bool pluginNeedsRescanning (const PluginDescription& d) override { return ! doesPluginStillExist (d); }
        bool doesPluginStillExist (const PluginDescription& d) override
        {
            const File f (d.fileOrIdentifier);
            return f.exists() || ! d.fileOrIdentifier.isEmpty();
        }

        FileSearchPath getDefaultLocationsToSearch() override
        {
            FileSearchPath p;
           #if TORQ_MAC
            p.add (File ("/Library/Audio/Plug-Ins/LV2"));
            p.add (File::getSpecialLocation (File::userHomeDirectory).getChildFile ("Library/Audio/Plug-Ins/LV2"));
           #else
            p.add (File ("/usr/lib/lv2"));
            p.add (File ("/usr/local/lib/lv2"));
            p.add (File::getSpecialLocation (File::userHomeDirectory).getChildFile (".lv2"));
           #endif
            return p;
        }

        StringArray searchPathsForPlugins (const FileSearchPath& dirs, bool recursive, bool) override
        {
            StringArray out;
            auto walk = [&] (auto&& self, const File& dir) -> void
            {
                if (! dir.isDirectory()) return;
                for (const auto& child : dir.findChildFiles (File::findDirectories, false, "*"))
                {
                    if (child.hasFileExtension ("lv2"))
                        out.addIfNotAlreadyThere (child.getFullPathName());
                    else if (recursive)
                        self (self, child);
                }
            };
            for (int i = 0; i < dirs.getNumPaths(); ++i)
                walk (walk, dirs[i]);
            return out;
        }

        void findAllTypesForFile (OwnedArray<PluginDescription>& results, const String& fileOrId) override
        {
            const File f (fileOrId);
            std::string err;
            for (const auto& info : tq::scanLv2Bundle (f.nativePath(), &err))
            {
                {
                    std::lock_guard<std::mutex> lk (uriMapLock);
                    uriToBundle[info.uri] = f.nativePath().string();
                }
                auto* d = new PluginDescription();
                d->name = String (info.name.empty() ? info.uri : info.name);
                d->descriptiveName = d->name;
                d->pluginFormatName = "LV2";
                d->category = "Effect";
                d->fileOrIdentifier = String (info.uri.empty() ? fileOrId.toStdString() : info.uri);
                d->uniqueId = hashUid (info.uri);
                int inCh = 0, outCh = 0;
                for (const auto& pt : info.ports)
                {
                    if (pt.isAudio && pt.isInput) ++inCh;
                    if (pt.isAudio && pt.isOutput) ++outCh;
                }
                d->numInputChannels = inCh;
                d->numOutputChannels = outCh;
                d->isInstrument = (inCh == 0 && outCh > 0);
                d->lastFileModTime = f.getLastModificationTime();
                d->lastInfoUpdateTime = Time::getCurrentTime();
                results.add (d);
            }
        }

        void createPluginInstance (const PluginDescription& desc, double sr, int, PluginCreationCallback cb) override
        {
            std::string bundlePath = File (desc.fileOrIdentifier).nativePath().string();
            {
                std::lock_guard<std::mutex> lk (uriMapLock);
                if (auto it = uriToBundle.find (desc.fileOrIdentifier.toStdString()); it != uriToBundle.end())
                    bundlePath = it->second;
            }
            // If loading from a saved session/cache after restart, uriToBundle is empty: resolve URI by scanning default LV2 paths.
            if (! File (String (bundlePath)).exists())
            {
                const auto bundles = searchPathsForPlugins (getDefaultLocationsToSearch(), true, false);
                for (const auto& bp : bundles)
                {
                    std::string scanErr;
                    for (const auto& info : tq::scanLv2Bundle (File (bp).nativePath(), &scanErr))
                    {
                        std::lock_guard<std::mutex> lk (uriMapLock);
                        uriToBundle[info.uri] = File (bp).nativePath().string();
                    }
                }
                std::lock_guard<std::mutex> lk (uriMapLock);
                if (auto it = uriToBundle.find (desc.fileOrIdentifier.toStdString()); it != uriToBundle.end())
                    bundlePath = it->second;
            }
            std::string err;
            const auto found = tq::scanLv2Bundle (bundlePath, &err);
            for (const auto& info : found)
            {
                if (info.uri == desc.fileOrIdentifier.toStdString() || desc.name.isEmpty()
                    || info.name == desc.name.toStdString() || info.uri == desc.name.toStdString() || found.size() == 1)
                {
                    if (auto proc = tq::instantiateLv2Plugin (info, sr, &err))
                    {
                        cb (std::make_unique<HostedTqPluginInstance> (std::move (proc), desc), {});
                        return;
                    }
                }
            }
            cb (nullptr, String (err.empty() ? "Could not instantiate LV2 plugin" : err));
        }

    private:
        std::mutex uriMapLock;
        std::map<std::string, std::string> uriToBundle;
    };

   #if TORQ_APPLE
    //==========================================================================
    // Clean-room Apple AudioUnit AudioPluginFormat (macOS AUv2/v3 & iPadOS AUv3)
    class AudioUnitPluginFormat final : public AudioPluginFormat
    {
    public:
        String getName() const override { return "AudioUnit"; }
        bool canScanForPlugins() const override { return true; }

        static String makeIdentifier (const tq::AuPluginInfo& a)
        {
            String kind = "Effects";
            if (a.componentType == 0x61756d75u) kind = "Synths";            // 'aumu'
            else if (a.componentType == 0x61756d66u) kind = "MusicEffects"; // 'aumf'
            return "AudioUnit:" + kind + "/" + String (fourCC (a.componentType)) + ","
                   + String (fourCC (a.componentSubType)) + "," + String (fourCC (a.componentManufacturer));
        }

        bool fileMightContainThisPluginType (const String& id) override { return id.startsWith ("AudioUnit:"); }
        String getNameOfPluginFromIdentifier (const String& id) override
        {
            for (const auto& a : tq::enumerateAudioUnits())
                if (makeIdentifier (a) == id) return String (a.name);
            return id;
        }
        bool pluginNeedsRescanning (const PluginDescription&) override { return false; }
        bool doesPluginStillExist (const PluginDescription& d) override
        {
            for (const auto& a : tq::enumerateAudioUnits())
                if (makeIdentifier (a) == d.fileOrIdentifier || a.name == d.name.toStdString()) return true;
            return false;
        }
        FileSearchPath getDefaultLocationsToSearch() override { return {}; }

        StringArray searchPathsForPlugins (const FileSearchPath&, bool, bool) override
        {
            StringArray out;
            for (const auto& a : tq::enumerateAudioUnits())
                out.add (makeIdentifier (a));
            return out;
        }

        void findAllTypesForFile (OwnedArray<PluginDescription>& results, const String& fileOrId) override
        {
            const auto codes = StringArray::fromTokens (fileOrId.fromLastOccurrenceOf ("/", false, false), ",", {});
            for (const auto& a : tq::enumerateAudioUnits())
            {
                const bool matchId = (makeIdentifier (a) == fileOrId)
                    || (codes.size() == 3 && a.componentType == parseFourCC (codes[0])
                        && a.componentSubType == parseFourCC (codes[1])
                        && a.componentManufacturer == parseFourCC (codes[2]));
                if (! matchId) continue;

                auto* d = new PluginDescription();
                d->name = String (a.name);
                d->descriptiveName = d->name;
                d->pluginFormatName = "AudioUnit";
                d->manufacturerName = String (a.manufacturer);
                d->fileOrIdentifier = makeIdentifier (a);
                d->uniqueId = static_cast<int> (a.componentSubType ^ (a.componentManufacturer << 1));
                d->isInstrument = (a.componentType == 0x61756d75u);
                d->category = d->isInstrument ? "Synth" : "Effect";
                d->numInputChannels = d->isInstrument ? 0 : 2;
                d->numOutputChannels = 2;
                d->lastInfoUpdateTime = Time::getCurrentTime();
                results.add (d);
                break;
            }
        }

        bool requiresUnblockedMessageThreadDuringCreation (const PluginDescription&) const override { return true; }

        void createPluginInstanceAsync (const PluginDescription& desc, double sr, int blk, PluginCreationCallback cb) override
        {
            const auto codes = StringArray::fromTokens (desc.fileOrIdentifier.fromLastOccurrenceOf ("/", false, false), ",", {});
            for (const auto& a : tq::enumerateAudioUnits())
            {
                const bool match = (makeIdentifier (a) == desc.fileOrIdentifier)
                    || (codes.size() == 3 && a.componentType == parseFourCC (codes[0])
                        && a.componentSubType == parseFourCC (codes[1])
                        && a.componentManufacturer == parseFourCC (codes[2]))
                    || (a.name == desc.name.toStdString() && (desc.manufacturerName.isEmpty() || a.manufacturer == desc.manufacturerName.toStdString()));
                if (! match) continue;

                tq::instantiateAudioUnitAsync (a, sr, blk, [desc, a, cb = std::move (cb)] (std::unique_ptr<tq::AudioProcessor> proc, std::string err) mutable
                {
                    if (! cb) return;
                    if (proc)
                    {
                        PluginDescription fullDesc = desc;
                        if (fullDesc.name.isEmpty()) fullDesc.name = String (a.name);
                        if (fullDesc.descriptiveName.isEmpty()) fullDesc.descriptiveName = fullDesc.name;
                        fullDesc.pluginFormatName = "AudioUnit";
                        if (fullDesc.manufacturerName.isEmpty()) fullDesc.manufacturerName = String (a.manufacturer);
                        fullDesc.fileOrIdentifier = makeIdentifier (a);
                        fullDesc.uniqueId = static_cast<int> (a.componentSubType ^ (a.componentManufacturer << 1));
                        fullDesc.isInstrument = (a.componentType == 0x61756d75u);
                        if (fullDesc.category.isEmpty()) fullDesc.category = fullDesc.isInstrument ? "Synth" : "Effect";
                        fullDesc.numInputChannels  = proc->getNumInputChannels();
                        fullDesc.numOutputChannels = proc->getNumOutputChannels();
                        cb (std::make_unique<HostedTqPluginInstance> (std::move (proc), std::move (fullDesc)), {});
                    }
                    else
                    {
                        cb (nullptr, String (err.empty() ? "Could not instantiate Audio Unit" : err));
                    }
                });
                return;
            }
            MessageManager::callAsync ([cb = std::move (cb), name = desc.name] () mutable {
               #if TORQ_IOS
                if (cb) cb (nullptr, "Not installed on this iPad (macOS Audio Units require an iPadOS AUv3 version)");
               #else
                if (cb) cb (nullptr, "Audio Unit not found: " + name);
               #endif
            });
        }

        void createPluginInstance (const PluginDescription& desc, double sr, int blk, PluginCreationCallback cb) override
        {
            const auto codes = StringArray::fromTokens (desc.fileOrIdentifier.fromLastOccurrenceOf ("/", false, false), ",", {});
            for (const auto& a : tq::enumerateAudioUnits())
            {
                const bool match = (makeIdentifier (a) == desc.fileOrIdentifier)
                    || (codes.size() == 3 && a.componentType == parseFourCC (codes[0])
                        && a.componentSubType == parseFourCC (codes[1])
                        && a.componentManufacturer == parseFourCC (codes[2]))
                    || (a.name == desc.name.toStdString() && (desc.manufacturerName.isEmpty() || a.manufacturer == desc.manufacturerName.toStdString()));
                if (! match) continue;

                std::string err;
                if (auto proc = tq::instantiateAudioUnit (a, sr, blk, &err))
                {
                    PluginDescription fullDesc = desc;
                    if (fullDesc.name.isEmpty()) fullDesc.name = String (a.name);
                    if (fullDesc.descriptiveName.isEmpty()) fullDesc.descriptiveName = fullDesc.name;
                    fullDesc.pluginFormatName = "AudioUnit";
                    if (fullDesc.manufacturerName.isEmpty()) fullDesc.manufacturerName = String (a.manufacturer);
                    fullDesc.fileOrIdentifier = makeIdentifier (a);
                    fullDesc.uniqueId = static_cast<int> (a.componentSubType ^ (a.componentManufacturer << 1));
                    fullDesc.isInstrument = (a.componentType == 0x61756d75u);
                    if (fullDesc.category.isEmpty()) fullDesc.category = fullDesc.isInstrument ? "Synth" : "Effect";
                    fullDesc.numInputChannels  = proc->getNumInputChannels();
                    fullDesc.numOutputChannels = proc->getNumOutputChannels();
                    cb (std::make_unique<HostedTqPluginInstance> (std::move (proc), std::move (fullDesc)), {});
                    return;
                }
                cb (nullptr, String (err.empty() ? "Could not instantiate Audio Unit" : err));
                return;
            }
           #if TORQ_IOS
            cb (nullptr, "Not installed on this iPad (macOS Audio Units require an iPadOS AUv3 version)");
           #else
            cb (nullptr, "Audio Unit not found: " + desc.name);
           #endif
        }
    };
   #endif

    SystemStats::CrashHandlerFunction gCrashHandler = nullptr;
    void crashSignalDispatcher (int)
    {
        if (gCrashHandler) gCrashHandler (nullptr);
        std::_Exit (1);
    }
}

//==============================================================================
void addDefaultFormatsToManager (AudioPluginFormatManager& manager)
{
   #if TORQ_IOS
    manager.addFormat (std::make_unique<AudioUnitPluginFormat>());
   #else
    manager.addFormat (std::make_unique<Vst3PluginFormat>());
    manager.addFormat (std::make_unique<Vst2PluginFormat>());
   #if TORQ_MAC
    manager.addFormat (std::make_unique<AudioUnitPluginFormat>());
   #endif
   #if TORQ_PLUGINHOST_LV2
    manager.addFormat (std::make_unique<Lv2PluginFormat>());
   #endif
   #endif
}

//==============================================================================
// Default system TrueType font cache (Regular, Bold, Italic, BoldItalic, Mono, MonoBold)
#if TORQ_IOS
// Implemented in TorqFrameworkIos.mm using CoreText to locate real on-device system fonts (.ttf / .ttc).
std::string resolveIosSystemFontPath (int role, int& faceIndexOut);
#endif

namespace
{
    std::unique_ptr<tq::FontFace> loadFirstFont (std::initializer_list<const char*> paths)
    {
        for (const char* p : paths)
        {
            if (p && std::filesystem::exists (p))
            {
                auto loaded = std::make_unique<tq::FontFace>();
                if (loaded->loadFromFile (p))
                    return loaded;
            }
        }
        return nullptr;
    }

   #if TORQ_IOS
    std::unique_ptr<tq::FontFace> loadIosFont (int role, std::initializer_list<const char*> fallbacks)
    {
        int faceIdx = 0;
        const std::string resolved = torq::resolveIosSystemFontPath (role, faceIdx);
        if (! resolved.empty() && std::filesystem::exists (resolved))
        {
            auto loaded = std::make_unique<tq::FontFace>();
            if (loaded->loadFromFile (resolved, faceIdx))
                return loaded;
        }
        return loadFirstFont (fallbacks);
    }
   #endif

    struct FontFaceCache
    {
        std::unique_ptr<tq::FontFace> regular, bold, italic, boldItalic, mono, monoBold;
        std::unique_ptr<tq::FontFace> symbols, sfns, dingbats;

        FontFaceCache()
        {
           #if TORQ_IOS
            regular    = loadIosFont (0, { "/System/Library/Fonts/Core/HelveticaNeue.ttc", "/System/Library/Fonts/Core/Helvetica.ttc", "/System/Library/Fonts/CoreUI/SFUI.ttf" });
            bold       = loadIosFont (1, { "/System/Library/Fonts/Core/HelveticaNeue.ttc", "/System/Library/Fonts/Core/Helvetica.ttc" });
            italic     = loadIosFont (2, { "/System/Library/Fonts/Core/HelveticaNeue.ttc", "/System/Library/Fonts/Core/Helvetica.ttc" });
            boldItalic = loadIosFont (3, { "/System/Library/Fonts/Core/HelveticaNeue.ttc", "/System/Library/Fonts/Core/Helvetica.ttc" });
            mono       = loadIosFont (4, { "/System/Library/Fonts/Core/Menlo.ttc", "/System/Library/Fonts/Core/Courier.ttc" });
            monoBold   = loadIosFont (5, { "/System/Library/Fonts/Core/Menlo.ttc", "/System/Library/Fonts/Core/Courier.ttc" });
            symbols    = loadIosFont (6, { "/System/Library/Fonts/Core/AppleSymbols.ttf", "/System/Library/Fonts/CoreAddition/AppleSymbols.ttf" });
            sfns       = loadIosFont (7, { "/System/Library/Fonts/CoreUI/SFUI.ttf", "/System/Library/Fonts/Core/SFNS.ttf" });
            dingbats   = loadIosFont (8, { "/System/Library/Fonts/Core/ZapfDingbats.ttf" });
           #elif TORQ_MAC
            regular    = loadFirstFont ({ "/System/Library/Fonts/Supplemental/Arial.ttf", "/System/Library/Fonts/SFNS.ttf", "/Library/Fonts/Arial.ttf" });
            bold       = loadFirstFont ({ "/System/Library/Fonts/Supplemental/Arial Bold.ttf", "/Library/Fonts/Arial Bold.ttf" });
            italic     = loadFirstFont ({ "/System/Library/Fonts/Supplemental/Arial Italic.ttf", "/Library/Fonts/Arial Italic.ttf" });
            boldItalic = loadFirstFont ({ "/System/Library/Fonts/Supplemental/Arial Bold Italic.ttf" });
            mono       = loadFirstFont ({ "/System/Library/Fonts/Supplemental/Andale Mono.ttf", "/System/Library/Fonts/Supplemental/Courier New.ttf" });
            monoBold   = loadFirstFont ({ "/System/Library/Fonts/Supplemental/Courier New Bold.ttf", "/System/Library/Fonts/Supplemental/Andale Mono.ttf" });
            symbols    = loadFirstFont ({ "/System/Library/Fonts/Apple Symbols.ttf" });
            sfns       = loadFirstFont ({ "/System/Library/Fonts/SFNS.ttf", "/System/Library/Fonts/Supplemental/Arial Unicode.ttf" });
            dingbats   = loadFirstFont ({ "/System/Library/Fonts/ZapfDingbats.ttf" });
           #elif TORQ_WINDOWS
            regular    = loadFirstFont ({ "C:\\Windows\\Fonts\\segoeui.ttf", "C:\\Windows\\Fonts\\arial.ttf" });
            bold       = loadFirstFont ({ "C:\\Windows\\Fonts\\segoeuib.ttf", "C:\\Windows\\Fonts\\arialbd.ttf" });
            italic     = loadFirstFont ({ "C:\\Windows\\Fonts\\segoeuii.ttf", "C:\\Windows\\Fonts\\ariali.ttf" });
            boldItalic = loadFirstFont ({ "C:\\Windows\\Fonts\\segoeuiz.ttf", "C:\\Windows\\Fonts\\arialbi.ttf" });
            mono       = loadFirstFont ({ "C:\\Windows\\Fonts\\consola.ttf", "C:\\Windows\\Fonts\\cour.ttf" });
            monoBold   = loadFirstFont ({ "C:\\Windows\\Fonts\\consolab.ttf", "C:\\Windows\\Fonts\\courbd.ttf" });
            symbols    = loadFirstFont ({ "C:\\Windows\\Fonts\\seguisym.ttf", "C:\\Windows\\Fonts\\arialuni.ttf" });
           #else
            regular    = loadFirstFont ({ "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", "/usr/share/fonts/TTF/DejaVuSans.ttf", "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf" });
            bold       = loadFirstFont ({ "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf", "/usr/share/fonts/TTF/DejaVuSans-Bold.ttf", "/usr/share/fonts/truetype/liberation/LiberationSans-Bold.ttf" });
            italic     = loadFirstFont ({ "/usr/share/fonts/truetype/dejavu/DejaVuSans-Oblique.ttf", "/usr/share/fonts/truetype/liberation/LiberationSans-Italic.ttf" });
            boldItalic = loadFirstFont ({ "/usr/share/fonts/truetype/dejavu/DejaVuSans-BoldOblique.ttf", "/usr/share/fonts/truetype/liberation/LiberationSans-BoldItalic.ttf" });
            mono       = loadFirstFont ({ "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf", "/usr/share/fonts/TTF/DejaVuSansMono.ttf", "/usr/share/fonts/truetype/liberation/LiberationMono-Regular.ttf" });
            monoBold   = loadFirstFont ({ "/usr/share/fonts/truetype/dejavu/DejaVuSansMono-Bold.ttf", "/usr/share/fonts/TTF/DejaVuSansMono-Bold.ttf", "/usr/share/fonts/truetype/liberation/LiberationMono-Bold.ttf" });
            symbols    = loadFirstFont ({ "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", "/usr/share/fonts/truetype/ancient-scripts/Symbola_hint.ttf" });
           #endif

            for (tq::FontFace* f : { regular.get(), bold.get(), italic.get(), boldItalic.get(), mono.get(), monoBold.get() })
            {
                if (! f) continue;
                if (symbols)  f->addFallback (symbols.get());
                if (sfns)     f->addFallback (sfns.get());
                if (dingbats) f->addFallback (dingbats.get());
            }
        }
    };

    const FontFaceCache& fontCache()
    {
        static FontFaceCache cache;
        return cache;
    }
}

const tq::FontFace* Graphics::defaultFontFace()
{
    return fontCache().regular.get();
}

const tq::FontFace* Graphics::fontFaceFor (const Font& f)
{
    const auto& c = fontCache();
    const auto name = f.getTypefaceName();
    const bool isMono = name.containsIgnoreCase ("mono") || name.containsIgnoreCase ("courier") || name.containsIgnoreCase ("menlo") || name.containsIgnoreCase ("consolas");
    if (isMono)
    {
        if (f.isBold() && c.monoBold) return c.monoBold.get();
        if (c.mono) return c.mono.get();
    }
    if (f.isBold() && f.isItalic() && c.boldItalic) return c.boldItalic.get();
    if (f.isBold() && c.bold)                       return c.bold.get();
    if (f.isItalic() && c.italic)                   return c.italic.get();
    return c.regular.get();
}

//==============================================================================
// Clean-room OS ChildProcess implementation
struct ChildProcess::Impl
{
   #if defined(_WIN32)
    HANDLE procHandle = nullptr;
    HANDLE readPipe = nullptr;
    DWORD exitCode = 0;
    bool finished = false;
   #else
    pid_t pid = -1;
    int readFd = -1;
    int exitCode = 0;
    bool finished = false;
   #endif

    void closeHandles()
    {
       #if defined(_WIN32)
        if (readPipe) { CloseHandle (readPipe); readPipe = nullptr; }
        if (procHandle) { CloseHandle (procHandle); procHandle = nullptr; }
       #else
        if (readFd >= 0) { ::close (readFd); readFd = -1; }
       #endif
    }

    ~Impl() { closeHandles(); }
};

ChildProcess::ChildProcess() : impl (std::make_unique<Impl>()) {}
ChildProcess::~ChildProcess() = default;

bool ChildProcess::start (const String& commandLine, int streamFlags)
{
    return start (StringArray::fromTokens (commandLine, true), streamFlags);
}

bool ChildProcess::start (const StringArray& arguments, int streamFlags)
{
    if (arguments.isEmpty()) return false;
    impl->closeHandles();
    impl->finished = false;
    impl->exitCode = 0;

   #if defined(_WIN32)
    SECURITY_ATTRIBUTES sa { sizeof (SECURITY_ATTRIBUTES), nullptr, TRUE };
    HANDLE rPipe = nullptr, wPipe = nullptr;
    if (! CreatePipe (&rPipe, &wPipe, &sa, 0)) return false;
    SetHandleInformation (rPipe, HANDLE_FLAG_INHERIT, 0);

    std::string cmd;
    for (int i = 0; i < arguments.size(); ++i)
    {
        if (i > 0) cmd.push_back (' ');
        const String arg = arguments[i].unquoted();
        if (arg.containsChar (' ') || arg.isEmpty()) cmd += "\"" + arg.toStdString() + "\"";
        else cmd += arg.toStdString();
    }
    STARTUPINFOW si {};
    si.cb = sizeof (si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = (streamFlags & wantStdOut) ? wPipe : GetStdHandle (STD_OUTPUT_HANDLE);
    si.hStdError  = (streamFlags & wantStdErr) ? wPipe : GetStdHandle (STD_ERROR_HANDLE);
    PROCESS_INFORMATION pi {};
    const int wideLen = MultiByteToWideChar (CP_UTF8, 0, cmd.data(), static_cast<int> (cmd.size()), nullptr, 0);
    if (wideLen <= 0) { CloseHandle (wPipe); CloseHandle (rPipe); return false; }
    std::vector<wchar_t> wideCmd (static_cast<size_t> (wideLen) + 1, L'\0');
    MultiByteToWideChar (CP_UTF8, 0, cmd.data(), static_cast<int> (cmd.size()), wideCmd.data(), wideLen);
    const BOOL ok = CreateProcessW (nullptr, wideCmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    CloseHandle (wPipe);
    if (! ok) { CloseHandle (rPipe); return false; }
    CloseHandle (pi.hThread);
    impl->procHandle = pi.hProcess;
    impl->readPipe = rPipe;
    return true;
   #else
    int pipefd[2] { -1, -1 };
    if (::pipe (pipefd) != 0) return false;

    const pid_t pid = ::fork();
    if (pid < 0) { ::close (pipefd[0]); ::close (pipefd[1]); return false; }
    if (pid == 0)
    {
        ::close (pipefd[0]);
        if (streamFlags & wantStdOut) ::dup2 (pipefd[1], STDOUT_FILENO);
        if (streamFlags & wantStdErr) ::dup2 (pipefd[1], STDERR_FILENO);
        ::close (pipefd[1]);

        std::vector<std::string> storage;
        storage.reserve (static_cast<size_t> (arguments.size()));
        std::vector<char*> argv;
        argv.reserve (static_cast<size_t> (arguments.size()) + 1);
        for (const auto& a : arguments) storage.push_back (a.toStdString());
        for (auto& s : storage) argv.push_back (s.data());
        argv.push_back (nullptr);
        ::execvp (argv[0], argv.data());
        ::_exit (127);
    }

    ::close (pipefd[1]);
    impl->pid = pid;
    impl->readFd = pipefd[0];
    return true;
   #endif
}

bool ChildProcess::isRunning() const
{
   #if defined(_WIN32)
    if (! impl->procHandle || impl->finished) return false;
    DWORD code = 0;
    if (GetExitCodeProcess (impl->procHandle, &code) && code == STILL_ACTIVE) return true;
    impl->exitCode = code;
    impl->finished = true;
    return false;
   #else
    if (impl->pid <= 0 || impl->finished) return false;
    int status = 0;
    const pid_t r = ::waitpid (impl->pid, &status, WNOHANG);
    if (r == 0) return true;
    if (r == impl->pid)
    {
        impl->exitCode = WIFEXITED (status) ? WEXITSTATUS (status) : (WIFSIGNALED (status) ? (128 + WTERMSIG (status)) : 1);
        impl->finished = true;
        return false;
    }
    impl->finished = true;
    return false;
   #endif
}

int ChildProcess::readProcessOutput (void* destBuffer, int numBytesToRead)
{
    if (! destBuffer || numBytesToRead <= 0) return 0;
   #if defined(_WIN32)
    if (! impl->readPipe) return 0;
    DWORD got = 0;
    if (! ReadFile (impl->readPipe, destBuffer, static_cast<DWORD> (numBytesToRead), &got, nullptr))
        return 0;
    return static_cast<int> (got);
   #else
    if (impl->readFd < 0) return 0;
    for (;;)
    {
        const ssize_t n = ::read (impl->readFd, destBuffer, static_cast<size_t> (numBytesToRead));
        if (n < 0 && errno == EINTR) continue;
        return n > 0 ? static_cast<int> (n) : 0;
    }
   #endif
}

String ChildProcess::readAllProcessOutput()
{
    MemoryOutputStream out;
    char buf[4096];
    for (;;)
    {
        const int n = readProcessOutput (buf, sizeof (buf));
        if (n > 0) { out.write (buf, static_cast<size_t> (n)); continue; }
        if (! isRunning())
        {
            while (const int tail = readProcessOutput (buf, sizeof (buf)))
                out.write (buf, static_cast<size_t> (tail));
            break;
        }
        Thread::sleep (5);
    }
    return out.toString();
}

bool ChildProcess::waitForProcessToFinish (int timeoutMs) const
{
    const auto startMs = Time::currentTimeMillis();
    while (isRunning())
    {
        if (timeoutMs >= 0 && (Time::currentTimeMillis() - startMs) >= timeoutMs) return false;
        Thread::sleep (5);
    }
    return true;
}

uint32 ChildProcess::getExitCode() const
{
    (void) isRunning();
    return static_cast<uint32> (impl->exitCode);
}

bool ChildProcess::kill()
{
   #if defined(_WIN32)
    if (! impl->procHandle) return false;
    TerminateProcess (impl->procHandle, 1);
    impl->finished = true;
    impl->exitCode = 1;
    return true;
   #else
    if (impl->pid <= 0) return false;
    ::kill (impl->pid, SIGKILL);
    int st = 0;
    ::waitpid (impl->pid, &st, 0);
    impl->finished = true;
    impl->exitCode = 1;
    return true;
   #endif
}

//==============================================================================
void SystemStats::setApplicationCrashHandler (CrashHandlerFunction handler)
{
    gCrashHandler = handler;
    if (handler)
    {
        std::signal (SIGSEGV, crashSignalDispatcher);
        std::signal (SIGABRT, crashSignalDispatcher);
        std::signal (SIGILL,  crashSignalDispatcher);
        std::signal (SIGFPE,  crashSignalDispatcher);
    }
}

#if !defined(__APPLE__)
namespace
{
    bool& nonMacDesktopActive() noexcept { static bool active = false; return active; }

    MouseCursor effectiveCursorFor (Component* c) noexcept
    {
        if (c == nullptr)
            return MouseCursor::NormalCursor;

        if (dynamic_cast<Slider*> (c) != nullptr || dynamic_cast<Button*> (c) != nullptr
            || dynamic_cast<ComboBox*> (c) != nullptr || dynamic_cast<TextEditor*> (c) != nullptr
            || dynamic_cast<ScrollBar*> (c) != nullptr)
        {
            return c->getMouseCursor();
        }

        for (auto* p = c; p != nullptr; p = p->getParentComponent())
        {
            const auto cur = p->getMouseCursor();
            if (cur.custom || cur.type != MouseCursor::NormalCursor)
                return cur;
        }
        return MouseCursor::NormalCursor;
    }

   #if defined(_WIN32)
    std::wstring utf8ToWide (const String& s)
    {
        const auto raw = s.toStdString();
        if (raw.empty()) return {};
        const int n = MultiByteToWideChar (CP_UTF8, 0, raw.data(), static_cast<int> (raw.size()), nullptr, 0);
        if (n <= 0) return {};
        std::wstring out (static_cast<size_t> (n), L'\0');
        MultiByteToWideChar (CP_UTF8, 0, raw.data(), static_cast<int> (raw.size()), out.data(), n);
        return out;
    }
    String wideToUtf8 (const std::wstring& w)
    {
        if (w.empty()) return {};
        const int n = WideCharToMultiByte (CP_UTF8, 0, w.data(), static_cast<int> (w.size()), nullptr, 0, nullptr, nullptr);
        if (n <= 0) return {};
        std::string out (static_cast<size_t> (n), '\0');
        WideCharToMultiByte (CP_UTF8, 0, w.data(), static_cast<int> (w.size()), out.data(), n, nullptr, nullptr);
        return String::fromUTF8 (out.c_str());
    }

    ModifierKeys winMods (bool left = false, bool right = false, bool mid = false) noexcept
    {
        int b = 0;
        if (GetKeyState (VK_SHIFT)   < 0) b |= ModifierKeys::shiftModifier;
        if (GetKeyState (VK_CONTROL) < 0) b |= ModifierKeys::ctrlModifier | ModifierKeys::commandModifier;
        if (GetKeyState (VK_MENU)    < 0) b |= ModifierKeys::altModifier;
        if (left  || GetKeyState (VK_LBUTTON) < 0) b |= ModifierKeys::leftButtonModifier;
        if (right || GetKeyState (VK_RBUTTON) < 0) b |= ModifierKeys::rightButtonModifier;
        if (mid   || GetKeyState (VK_MBUTTON) < 0) b |= ModifierKeys::middleButtonModifier;
        return ModifierKeys (b);
    }

    int winVkToTorqKey (WPARAM vk) noexcept
    {
        switch (vk)
        {
            case VK_RETURN: return KeyPress::returnKey;
            case VK_ESCAPE: return KeyPress::escapeKey;
            case VK_TAB:    return KeyPress::tabKey;
            case VK_SPACE:  return KeyPress::spaceKey;
            case VK_BACK:   return KeyPress::backspaceKey;
            case VK_DELETE: return KeyPress::deleteKey;
            case VK_LEFT:   return KeyPress::leftKey;
            case VK_RIGHT:  return KeyPress::rightKey;
            case VK_UP:     return KeyPress::upKey;
            case VK_DOWN:   return KeyPress::downKey;
            case VK_HOME:   return KeyPress::homeKey;
            case VK_END:    return KeyPress::endKey;
            case VK_PRIOR:  return KeyPress::pageUpKey;
            case VK_NEXT:   return KeyPress::pageDownKey;
            case VK_F1:     return KeyPress::F1Key;
            case VK_F2:     return KeyPress::F2Key;
            case VK_F3:     return KeyPress::F3Key;
            case VK_F4:     return KeyPress::F4Key;
            case VK_F5:     return KeyPress::F5Key;
            case VK_F6:     return KeyPress::F6Key;
            case VK_F7:     return KeyPress::F7Key;
            case VK_F8:     return KeyPress::F8Key;
            case VK_F9:     return KeyPress::F9Key;
            case VK_F10:    return KeyPress::F10Key;
            case VK_F11:    return KeyPress::F11Key;
            case VK_F12:    return KeyPress::F12Key;
            default:
                if (vk >= '0' && vk <= 'Z') return static_cast<int> (vk);
                return static_cast<int> (MapVirtualKeyW (static_cast<UINT> (vk), MAPVK_VK_TO_CHAR) & 0xffffu);
        }
    }

    class Win32ComponentPeer final : public ComponentPeer
    {
    public:
        Win32ComponentPeer (Component& owner_, int styleFlags) : owner (&owner_)
        {
            static const wchar_t* kCls = L"TorqwaveWin32PeerClass";
            static bool registered = false;
            if (! registered)
            {
                WNDCLASSEXW wc {};
                wc.cbSize = sizeof (wc);
                wc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
                wc.lpfnWndProc = &Win32ComponentPeer::wndProc;
                wc.hInstance = GetModuleHandleW (nullptr);
                wc.hCursor = LoadCursor (nullptr, IDC_ARROW);
                wc.lpszClassName = kCls;
                RegisterClassExW (&wc);
                registered = true;
            }
            DWORD style = WS_POPUP;
            DWORD exStyle = 0;
            if ((styleFlags & windowHasTitleBar) != 0)
            {
                style = WS_OVERLAPPED | WS_CAPTION | WS_THICKFRAME | WS_SYSMENU;
                if ((styleFlags & windowHasMinimiseButton) != 0) style |= WS_MINIMIZEBOX;
                if ((styleFlags & windowHasMaximiseButton) != 0) style |= WS_MAXIMIZEBOX;
            }
            if ((styleFlags & windowIgnoresMouseClicks) != 0)
                exStyle |= WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_NOACTIVATE;

            const auto b = owner->getBounds();
            RECT wr { b.getX(), b.getY(), b.getX() + jmax (200, b.getWidth()), b.getY() + jmax (120, b.getHeight()) };
            AdjustWindowRectEx (&wr, style, FALSE, exStyle);
            const auto wTitle = utf8ToWide (owner->getName());
            hwnd = CreateWindowExW (exStyle, kCls, wTitle.c_str(), style,
                                    wr.left, wr.top, wr.right - wr.left, wr.bottom - wr.top,
                                    nullptr, nullptr, GetModuleHandleW (nullptr), this);
            setNativeHandle (hwnd);
        }

        ~Win32ComponentPeer() override
        {
            if (hwnd)
            {
                SetWindowLongPtrW (hwnd, GWLP_USERDATA, 0);
                DestroyWindow (hwnd);
                hwnd = nullptr;
            }
        }

        void setTitle (const String& t) override { if (hwnd) SetWindowTextW (hwnd, utf8ToWide (t).c_str()); }
        void setVisible (bool v) override
        {
            if (! hwnd) return;
            ShowWindow (hwnd, v ? SW_SHOW : SW_HIDE);
            if (v) InvalidateRect (hwnd, nullptr, FALSE);
        }
        void setBounds (Rectangle<int> r) override
        {
            if (! hwnd || inNativeMove) return;
            RECT wr { r.getX(), r.getY(), r.getRight(), r.getBottom() };
            AdjustWindowRectEx (&wr, static_cast<DWORD> (GetWindowLongW (hwnd, GWL_STYLE)), FALSE,
                                static_cast<DWORD> (GetWindowLongW (hwnd, GWL_EXSTYLE)));
            inNativeMove = true;
            SetWindowPos (hwnd, nullptr, wr.left, wr.top, wr.right - wr.left, wr.bottom - wr.top, SWP_NOZORDER | SWP_NOACTIVATE);
            inNativeMove = false;
        }
        void repaint() override { if (hwnd) InvalidateRect (hwnd, nullptr, FALSE); }
        void toFront (bool focus) override
        {
            if (! hwnd) return;
            SetWindowPos (hwnd, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | (focus ? 0 : SWP_NOACTIVATE));
            if (focus) SetForegroundWindow (hwnd);
        }
        void setAlwaysOnTop (bool onTop) override
        {
            if (hwnd) SetWindowPos (hwnd, onTop ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        }
        void setMouseCursor (const MouseCursor& c) override
        {
            LPCTSTR id = IDC_ARROW;
            switch (c.type)
            {
                case MouseCursor::IBeamCursor: id = IDC_IBEAM; break;
                case MouseCursor::CrosshairCursor: id = IDC_CROSS; break;
                case MouseCursor::PointingHandCursor: id = IDC_HAND; break;
                case MouseCursor::LeftRightResizeCursor:
                case MouseCursor::LeftEdgeResizeCursor:
                case MouseCursor::RightEdgeResizeCursor: id = IDC_SIZEWE; break;
                case MouseCursor::UpDownResizeCursor:
                case MouseCursor::TopEdgeResizeCursor:
                case MouseCursor::BottomEdgeResizeCursor: id = IDC_SIZENS; break;
                case MouseCursor::TopLeftCornerResizeCursor:
                case MouseCursor::BottomRightCornerResizeCursor: id = IDC_SIZENWSE; break;
                case MouseCursor::TopRightCornerResizeCursor:
                case MouseCursor::BottomLeftCornerResizeCursor: id = IDC_SIZENESW; break;
                case MouseCursor::UpDownLeftRightResizeCursor: id = IDC_SIZEALL; break;
                case MouseCursor::WaitCursor: id = IDC_WAIT; break;
                default: break;
            }
            SetCursor (LoadCursor (nullptr, id));
        }
        void setMinimised (bool b) override { if (hwnd) ShowWindow (hwnd, b ? SW_MINIMIZE : SW_RESTORE); }
        bool isMinimised() const override { return hwnd && IsIconic (hwnd) != 0; }
        bool isFocused() const override { return hwnd && GetForegroundWindow() == hwnd; }

    private:
        MouseEvent makeMouse (Component* tgt, float rx, float ry, const ModifierKeys& m, int clicks = 1)
        {
            MouseInputSource src;
            POINT sp {};
            GetCursorPos (&sp);
            src.screenPos = { static_cast<float> (sp.x), static_cast<float> (sp.y) };
            Desktop::getInstance().setMainMousePosition (src.screenPos);
            const Point<float> rp { rx, ry };
            const auto lp = tgt ? tgt->getLocalPoint (owner, rp) : rp;
            const auto ld = tgt ? tgt->getLocalPoint (owner, downPos) : downPos;
            return MouseEvent (src, lp, m, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, tgt, tgt, Time::getCurrentTime(), ld, downTime, clicks, dragged);
        }

        static LRESULT CALLBACK wndProc (HWND h, UINT msg, WPARAM wp, LPARAM lp)
        {
            if (msg == WM_NCCREATE)
            {
                auto* cs = reinterpret_cast<CREATESTRUCTW*> (lp);
                SetWindowLongPtrW (h, GWLP_USERDATA, reinterpret_cast<LONG_PTR> (cs->lpCreateParams));
                return DefWindowProcW (h, msg, wp, lp);
            }
            auto* self = reinterpret_cast<Win32ComponentPeer*> (GetWindowLongPtrW (h, GWLP_USERDATA));
            if (! self || ! self->owner) return DefWindowProcW (h, msg, wp, lp);

            switch (msg)
            {
                case WM_PAINT:
                {
                    PAINTSTRUCT ps {};
                    HDC hdc = BeginPaint (h, &ps);
                    RECT cr {};
                    GetClientRect (h, &cr);
                    const int w = jmax (1, static_cast<int> (cr.right - cr.left));
                    const int hh = jmax (1, static_cast<int> (cr.bottom - cr.top));
                    if (! self->fb.isValid() || self->fb.getWidth() != w || self->fb.getHeight() != hh)
                        self->fb = Image (Image::ARGB, w, hh, true);
                    {
                        Graphics g (self->fb);
                        self->owner->paintEntireComponent (g, true);
                    }
                    if (const auto* buf = self->fb.rawBuffer(); buf && buf->isValid())
                    {
                        self->bgra.resize (buf->rgba.size());
                        for (size_t i = 0; i + 3 < buf->rgba.size(); i += 4)
                        {
                            self->bgra[i + 0] = buf->rgba[i + 2];
                            self->bgra[i + 1] = buf->rgba[i + 1];
                            self->bgra[i + 2] = buf->rgba[i + 0];
                            self->bgra[i + 3] = 255;
                        }
                        BITMAPINFO bmi {};
                        bmi.bmiHeader.biSize = sizeof (BITMAPINFOHEADER);
                        bmi.bmiHeader.biWidth = w;
                        bmi.bmiHeader.biHeight = -hh;
                        bmi.bmiHeader.biPlanes = 1;
                        bmi.bmiHeader.biBitCount = 32;
                        bmi.bmiHeader.biCompression = BI_RGB;
                        StretchDIBits (hdc, 0, 0, w, hh, 0, 0, w, hh, self->bgra.data(), &bmi, DIB_RGB_COLORS, SRCCOPY);
                    }
                    EndPaint (h, &ps);
                    return 0;
                }
                case WM_SIZE:
                {
                    if (! self->inNativeMove)
                    {
                        RECT cr {};
                        GetClientRect (h, &cr);
                        POINT tl { 0, 0 };
                        ClientToScreen (h, &tl);
                        self->inNativeMove = true;
                        self->owner->setBounds (tl.x, tl.y, jmax (1, static_cast<int> (cr.right)), jmax (1, static_cast<int> (cr.bottom)));
                        self->inNativeMove = false;
                        InvalidateRect (h, nullptr, FALSE);
                    }
                    return 0;
                }
                case WM_CLOSE:
                {
                    if (auto* dw = dynamic_cast<DocumentWindow*> (self->owner))
                        dw->closeButtonPressed();
                    else if (self->owner->isCurrentlyModal())
                        self->owner->exitModalState (0);
                    else
                        self->owner->setVisible (false);
                    return 0;
                }
                case WM_LBUTTONDOWN: case WM_RBUTTONDOWN: case WM_MBUTTONDOWN:
                case WM_LBUTTONDBLCLK:
                {
                    SetCapture (h);
                    const float rx = static_cast<float> (GET_X_LPARAM (lp));
                    const float ry = static_cast<float> (GET_Y_LPARAM (lp));
                    auto* hit = self->owner->getComponentAt (static_cast<int> (rx), static_cast<int> (ry));
                    self->mouseGrab = hit;
                    self->downPos = { rx, ry };
                    self->downTime = Time::getCurrentTime();
                    self->dragged = false;
                    Component::pressedComponent() = hit;
                    if (hit)
                    {
                        Component* ft = nullptr;
                        for (auto* p = hit; p != nullptr; p = p->getParentComponent())
                            if (p->getWantsKeyboardFocus()) { ft = p; break; }
                        if (ft) { if (ft->getMouseClickGrabsKeyboardFocus()) ft->grabKeyboardFocus(); }
                        else if (auto* pf = Component::getCurrentlyFocusedComponent()) pf->giveAwayKeyboardFocus();
                        const int clicks = (msg == WM_LBUTTONDBLCLK) ? 2 : 1;
                        auto me = self->makeMouse (hit, rx, ry, winMods (msg == WM_LBUTTONDOWN || msg == WM_LBUTTONDBLCLK, msg == WM_RBUTTONDOWN, msg == WM_MBUTTONDOWN), clicks);
                        Component::SafePointer<Component> sh (hit);
                        hit->mouseDown (me);
                        if (sh.getComponent()) Component::notifyMouseListeners (sh.getComponent(), Component::MouseListenerOp::down, me);
                        if (clicks >= 2 && sh.getComponent()) { sh->mouseDoubleClick (me); if (sh.getComponent()) Component::notifyMouseListeners (sh.getComponent(), Component::MouseListenerOp::doubleClick, me); }
                    }
                    return 0;
                }
                case WM_MOUSEMOVE:
                {
                    const float rx = static_cast<float> (GET_X_LPARAM (lp));
                    const float ry = static_cast<float> (GET_Y_LPARAM (lp));
                    if (auto* grab = self->mouseGrab.getComponent())
                    {
                        if (Point<float> (rx, ry).getDistanceFrom (self->downPos) >= 3.0f) self->dragged = true;
                        auto me = self->makeMouse (grab, rx, ry, winMods(), 1);
                        grab->mouseDrag (me);
                        Component::notifyMouseListeners (grab, Component::MouseListenerOp::drag, me);
                        if (auto* dnd = DragAndDropContainer::activeContainer(); dnd && dnd->isDragAndDropActive())
                            dnd->updateDragOver (self->owner, { rx, ry });
                    }
                    else
                    {
                        Component::SafePointer<Component> safeHit (self->owner->getComponentAt (static_cast<int> (rx), static_cast<int> (ry)));
                        Component::SafePointer<Component> safePrev (self->hovered.getComponent());
                        if (safePrev.getComponent() != safeHit.getComponent())
                        {
                            Component::hoveredComponent() = safeHit.getComponent();
                            if (safePrev.getComponent())
                            {
                                auto mePrev = self->makeMouse (safePrev.getComponent(), rx, ry, winMods(), 0);
                                safePrev->mouseExit (mePrev);
                                if (safePrev.getComponent())
                                    Component::notifyMouseListeners (safePrev.getComponent(), Component::MouseListenerOp::exit, mePrev);
                            }
                            self->hovered = safeHit.getComponent();
                            if (safeHit.getComponent())
                            {
                                auto meHit = self->makeMouse (safeHit.getComponent(), rx, ry, winMods(), 0);
                                safeHit->mouseEnter (meHit);
                                if (safeHit.getComponent())
                                    Component::notifyMouseListeners (safeHit.getComponent(), Component::MouseListenerOp::enter, meHit);
                            }
                        }
                        if (safeHit.getComponent())
                        {
                            auto me = self->makeMouse (safeHit.getComponent(), rx, ry, winMods(), 0);
                            safeHit->mouseMove (me);
                            if (safeHit.getComponent())
                                Component::notifyMouseListeners (safeHit.getComponent(), Component::MouseListenerOp::move, me);
                        }
                        self->setMouseCursor (effectiveCursorFor (safeHit.getComponent()));
                    }
                    return 0;
                }
                case WM_LBUTTONUP: case WM_RBUTTONUP: case WM_MBUTTONUP:
                {
                    ReleaseCapture();
                    const float rx = static_cast<float> (GET_X_LPARAM (lp));
                    const float ry = static_cast<float> (GET_Y_LPARAM (lp));
                    if (auto* dnd = DragAndDropContainer::activeContainer(); dnd && dnd->isDragAndDropActive())
                        dnd->finishDrag (self->owner, { rx, ry });
                    Component::SafePointer<Component> st (self->mouseGrab.getComponent());
                    self->mouseGrab = nullptr;
                    Component::pressedComponent() = nullptr;
                    if (st.getComponent())
                    {
                        auto me = self->makeMouse (st.getComponent(), rx, ry, winMods(), 1);
                        st->mouseUp (me);
                        if (st.getComponent()) Component::notifyMouseListeners (st.getComponent(), Component::MouseListenerOp::up, me);
                    }
                    return 0;
                }
                case WM_MOUSEWHEEL: case WM_MOUSEHWHEEL:
                {
                    POINT pt { GET_X_LPARAM (lp), GET_Y_LPARAM (lp) };
                    ScreenToClient (h, &pt);
                    auto* hit = self->owner->getComponentAt (pt.x, pt.y);
                    if (! hit) hit = self->owner;
                    MouseWheelDetails wd;
                    const float step = static_cast<float> (GET_WHEEL_DELTA_WPARAM (wp)) / 120.0f * 0.25f;
                    if (msg == WM_MOUSEWHEEL) wd.deltaY = step; else wd.deltaX = -step;
                    TooltipWindow::hideAllTooltips();
                    auto me = self->makeMouse (hit, static_cast<float> (pt.x), static_cast<float> (pt.y), winMods(), 0);
                    Component::SafePointer<Component> safeHit (hit);
                    hit->mouseWheelMove (me, wd);
                    if (safeHit.getComponent())
                        Component::notifyMouseListeners (safeHit.getComponent(), Component::MouseListenerOp::wheel, me, &wd);
                    if (safeHit.getComponent())
                        self->setMouseCursor (effectiveCursorFor (safeHit.getComponent()));
                    return 0;
                }
                case WM_KEYDOWN: case WM_SYSKEYDOWN:
                {
                    const int kc = winVkToTorqKey (wp);
                    if (kc != 0)
                    {
                        const auto mods = winMods();
                        torq_wchar ch = 0;
                        if (kc >= 32 && kc < 127 && ! mods.isCommandDown())
                            ch = static_cast<torq_wchar> (mods.isShiftDown() ? kc : std::tolower (kc));
                        Component::dispatchKeyPressedToTree (self->owner, KeyPress (kc, mods, ch));
                    }
                    return 0;
                }
                default: break;
            }
            return DefWindowProcW (h, msg, wp, lp);
        }

        Component* owner = nullptr;
        HWND hwnd = nullptr;
        bool inNativeMove = false, dragged = false;
        Component::SafePointer<Component> mouseGrab;
        Component::SafePointer<Component> hovered;
        Point<float> downPos;
        Time downTime;
        Image fb;
        std::vector<uint8_t> bgra;
    };

    void pumpWin32Events()
    {
        MSG msg {};
        while (PeekMessageW (&msg, nullptr, 0, 0, PM_REMOVE))
        {
            TranslateMessage (&msg);
            DispatchMessageW (&msg);
        }
    }
   #else
    ::Display*& sharedX11Display() noexcept { static ::Display* d = nullptr; return d; }

    ::Display* openSharedX11Display()
    {
        if (! sharedX11Display()) sharedX11Display() = XOpenDisplay (nullptr);
        return sharedX11Display();
    }

    class X11ComponentPeer;
    std::map<::Window, X11ComponentPeer*>& x11PeerMap()
    {
        static std::map<::Window, X11ComponentPeer*> m;
        return m;
    }

    ModifierKeys x11Mods (unsigned int state) noexcept
    {
        int b = 0;
        if (state & ShiftMask)   b |= ModifierKeys::shiftModifier;
        if (state & ControlMask) b |= ModifierKeys::ctrlModifier | ModifierKeys::commandModifier;
        if (state & Mod1Mask)    b |= ModifierKeys::altModifier;
        if (state & Button1Mask) b |= ModifierKeys::leftButtonModifier;
        if (state & Button3Mask) b |= ModifierKeys::rightButtonModifier;
        if (state & Button2Mask) b |= ModifierKeys::middleButtonModifier;
        return ModifierKeys (b);
    }

    int x11KeySymToTorq (KeySym sym, torq_wchar& outCh) noexcept
    {
        outCh = 0;
        switch (sym)
        {
            case XK_Return: case XK_KP_Enter: return KeyPress::returnKey;
            case XK_Escape: return KeyPress::escapeKey;
            case XK_Tab:    return KeyPress::tabKey;
            case XK_space:  outCh = ' '; return KeyPress::spaceKey;
            case XK_BackSpace: return KeyPress::backspaceKey;
            case XK_Delete: return KeyPress::deleteKey;
            case XK_Left:   return KeyPress::leftKey;
            case XK_Right:  return KeyPress::rightKey;
            case XK_Up:     return KeyPress::upKey;
            case XK_Down:   return KeyPress::downKey;
            case XK_Home:   return KeyPress::homeKey;
            case XK_End:    return KeyPress::endKey;
            case XK_Page_Up: return KeyPress::pageUpKey;
            case XK_Page_Down: return KeyPress::pageDownKey;
            default:
                if (sym >= 32 && sym < 127)
                {
                    outCh = static_cast<torq_wchar> (sym);
                    return static_cast<int> (std::toupper (static_cast<unsigned char> (sym)));
                }
                return 0;
        }
    }

    class X11ComponentPeer final : public ComponentPeer
    {
    public:
        X11ComponentPeer (Component& owner_, int styleFlags) : owner (&owner_)
        {
            display = openSharedX11Display();
            if (! display) return;
            const int scr = DefaultScreen (display);
            const auto b = owner->getBounds();
            w = jmax (200, b.getWidth());
            h = jmax (120, b.getHeight());
            win = XCreateSimpleWindow (display, RootWindow (display, scr), b.getX(), b.getY(),
                                       static_cast<unsigned int> (w), static_cast<unsigned int> (h), 0, 0, 0);
            if ((styleFlags & windowHasTitleBar) == 0)
            {
                XSetWindowAttributes swa {};
                swa.override_redirect = 1;
                XChangeWindowAttributes (display, win, CWOverrideRedirect, &swa);
            }
            if (owner->getName().isNotEmpty())
                XStoreName (display, win, owner->getName().toRawUTF8());
            XSelectInput (display, win, ExposureMask | StructureNotifyMask | KeyPressMask | KeyReleaseMask
                                        | ButtonPressMask | ButtonReleaseMask | PointerMotionMask | LeaveWindowMask);
            wmDelete = XInternAtom (display, "WM_DELETE_WINDOW", 0);
            XSetWMProtocols (display, win, &wmDelete, 1);
            gc = XCreateGC (display, win, 0, nullptr);
            x11PeerMap()[win] = this;
            setNativeHandle (reinterpret_cast<void*> (static_cast<uintptr_t> (win)));
        }

        ~X11ComponentPeer() override
        {
            if (win)
            {
                x11PeerMap().erase (win);
                if (display)
                {
                    if (gc) XFreeGC (display, gc);
                    XDestroyWindow (display, win);
                    XFlush (display);
                }
                win = 0;
            }
        }

        void setTitle (const String& t) override { if (display && win) { XStoreName (display, win, t.toRawUTF8()); XFlush (display); } }
        void setVisible (bool v) override
        {
            if (! display || ! win) return;
            if (v) { XMapRaised (display, win); needsPaint = true; }
            else   XUnmapWindow (display, win);
            XFlush (display);
        }
        void setBounds (Rectangle<int> r) override
        {
            if (! display || ! win || inNativeMove) return;
            w = jmax (1, r.getWidth());
            h = jmax (1, r.getHeight());
            XMoveResizeWindow (display, win, r.getX(), r.getY(), static_cast<unsigned int> (w), static_cast<unsigned int> (h));
            needsPaint = true;
            XFlush (display);
        }
        void repaint() override { needsPaint = true; }
        void toFront (bool) override { if (display && win) { XRaiseWindow (display, win); XFlush (display); } }
        void setMouseCursor (const MouseCursor& c) override
        {
            if (! display || ! win) return;
            unsigned int shape = XC_left_ptr;
            switch (c.type)
            {
                case MouseCursor::IBeamCursor: shape = XC_xterm; break;
                case MouseCursor::CrosshairCursor: shape = XC_crosshair; break;
                case MouseCursor::PointingHandCursor: shape = XC_hand2; break;
                case MouseCursor::LeftRightResizeCursor:
                case MouseCursor::LeftEdgeResizeCursor:
                case MouseCursor::RightEdgeResizeCursor: shape = XC_sb_h_double_arrow; break;
                case MouseCursor::UpDownResizeCursor:
                case MouseCursor::TopEdgeResizeCursor:
                case MouseCursor::BottomEdgeResizeCursor: shape = XC_sb_v_double_arrow; break;
                case MouseCursor::UpDownLeftRightResizeCursor: shape = XC_fleur; break;
                default: break;
            }
            ::Cursor cur = XCreateFontCursor (display, shape);
            XDefineCursor (display, win, cur);
            XFreeCursor (display, cur);
        }

        void blitIfNeeded()
        {
            if (! needsPaint || ! display || ! win || ! gc || ! owner || ! owner->isVisible()) return;
            needsPaint = false;
            if (! fb.isValid() || fb.getWidth() != w || fb.getHeight() != h)
                fb = Image (Image::ARGB, w, h, true);
            {
                Graphics g (fb);
                owner->paintEntireComponent (g, true);
            }
            if (const auto* buf = fb.rawBuffer(); buf && buf->isValid())
            {
                bgra.resize (buf->rgba.size());
                for (size_t i = 0; i + 3 < buf->rgba.size(); i += 4)
                {
                    bgra[i + 0] = buf->rgba[i + 2];
                    bgra[i + 1] = buf->rgba[i + 1];
                    bgra[i + 2] = buf->rgba[i + 0];
                    bgra[i + 3] = 255;
                }
                const int scr = DefaultScreen (display);
                XImage* xi = XCreateImage (display, DefaultVisual (display, scr),
                                           static_cast<unsigned int> (DefaultDepth (display, scr)), ZPixmap, 0,
                                           reinterpret_cast<char*> (bgra.data()),
                                           static_cast<unsigned int> (w), static_cast<unsigned int> (h), 32, w * 4);
                if (xi)
                {
                    XPutImage (display, win, gc, xi, 0, 0, 0, 0, static_cast<unsigned int> (w), static_cast<unsigned int> (h));
                    xi->data = nullptr;
                    XDestroyImage (xi);
                    XFlush (display);
                }
            }
        }

        void handleEvent (const XEvent& ev)
        {
            if (! owner) return;
            auto mkMouse = [&] (Component* tgt, float rx, float ry, const ModifierKeys& m, int clicks) {
                MouseInputSource src;
                src.screenPos = owner->localPointToGlobal ({ static_cast<int> (rx), static_cast<int> (ry) }).toFloat();
                Desktop::getInstance().setMainMousePosition (src.screenPos);
                const Point<float> rp { rx, ry };
                return MouseEvent (src, tgt ? tgt->getLocalPoint (owner, rp) : rp, m, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                   tgt, tgt, Time::getCurrentTime(), tgt ? tgt->getLocalPoint (owner, downPos) : downPos, downTime, clicks, dragged);
            };
            switch (ev.type)
            {
                case Expose:
                    needsPaint = true;
                    break;
                case ConfigureNotify:
                    if (ev.xconfigure.width != w || ev.xconfigure.height != h)
                    {
                        w = jmax (1, ev.xconfigure.width);
                        h = jmax (1, ev.xconfigure.height);
                        inNativeMove = true;
                        owner->setBounds (ev.xconfigure.x, ev.xconfigure.y, w, h);
                        inNativeMove = false;
                        needsPaint = true;
                    }
                    break;
                case ClientMessage:
                    if (static_cast<Atom> (ev.xclient.data.l[0]) == wmDelete)
                    {
                        if (auto* dw = dynamic_cast<DocumentWindow*> (owner)) dw->closeButtonPressed();
                        else if (owner->isCurrentlyModal()) owner->exitModalState (0);
                        else owner->setVisible (false);
                    }
                    break;
                case ButtonPress:
                {
                    const float rx = static_cast<float> (ev.xbutton.x);
                    const float ry = static_cast<float> (ev.xbutton.y);
                    if (ev.xbutton.button >= 4 && ev.xbutton.button <= 7)
                    {
                        auto* hit = owner->getComponentAt (ev.xbutton.x, ev.xbutton.y);
                        if (! hit) hit = owner;
                        MouseWheelDetails wd;
                        if (ev.xbutton.button == 4) wd.deltaY = 0.25f;
                        else if (ev.xbutton.button == 5) wd.deltaY = -0.25f;
                        else if (ev.xbutton.button == 6) wd.deltaX = 0.25f;
                        else if (ev.xbutton.button == 7) wd.deltaX = -0.25f;
                        TooltipWindow::hideAllTooltips();
                        auto me = mkMouse (hit, rx, ry, x11Mods (ev.xbutton.state), 0);
                        Component::SafePointer<Component> safeHit (hit);
                        hit->mouseWheelMove (me, wd);
                        if (safeHit.getComponent())
                            Component::notifyMouseListeners (safeHit.getComponent(), Component::MouseListenerOp::wheel, me, &wd);
                        if (safeHit.getComponent())
                            setMouseCursor (effectiveCursorFor (safeHit.getComponent()));
                        break;
                    }
                    auto* hit = owner->getComponentAt (ev.xbutton.x, ev.xbutton.y);
                    mouseGrab = hit;
                    downPos = { rx, ry };
                    downTime = Time::getCurrentTime();
                    dragged = false;
                    Component::pressedComponent() = hit;
                    if (hit)
                    {
                        Component* ft = nullptr;
                        for (auto* p = hit; p != nullptr; p = p->getParentComponent())
                            if (p->getWantsKeyboardFocus()) { ft = p; break; }
                        if (ft) { if (ft->getMouseClickGrabsKeyboardFocus()) ft->grabKeyboardFocus(); }
                        else if (auto* pf = Component::getCurrentlyFocusedComponent()) pf->giveAwayKeyboardFocus();
                        auto me = mkMouse (hit, rx, ry, x11Mods (ev.xbutton.state), 1);
                        Component::SafePointer<Component> sh (hit);
                        hit->mouseDown (me);
                        if (sh.getComponent()) Component::notifyMouseListeners (sh.getComponent(), Component::MouseListenerOp::down, me);
                    }
                    needsPaint = true;
                    break;
                }
                case MotionNotify:
                {
                    const float rx = static_cast<float> (ev.xmotion.x);
                    const float ry = static_cast<float> (ev.xmotion.y);
                    if (auto* grab = mouseGrab.getComponent())
                    {
                        if (Point<float> (rx, ry).getDistanceFrom (downPos) >= 3.0f) dragged = true;
                        auto me = mkMouse (grab, rx, ry, x11Mods (ev.xmotion.state), 1);
                        grab->mouseDrag (me);
                        Component::notifyMouseListeners (grab, Component::MouseListenerOp::drag, me);
                        if (auto* dnd = DragAndDropContainer::activeContainer(); dnd && dnd->isDragAndDropActive())
                            dnd->updateDragOver (owner, { rx, ry });
                    }
                    else
                    {
                        Component::SafePointer<Component> safeHit (owner->getComponentAt (ev.xmotion.x, ev.xmotion.y));
                        Component::SafePointer<Component> safePrev (hovered.getComponent());
                        if (safePrev.getComponent() != safeHit.getComponent())
                        {
                            Component::hoveredComponent() = safeHit.getComponent();
                            if (safePrev.getComponent())
                            {
                                auto mePrev = mkMouse (safePrev.getComponent(), rx, ry, x11Mods (ev.xmotion.state), 0);
                                safePrev->mouseExit (mePrev);
                                if (safePrev.getComponent())
                                    Component::notifyMouseListeners (safePrev.getComponent(), Component::MouseListenerOp::exit, mePrev);
                            }
                            hovered = safeHit.getComponent();
                            if (safeHit.getComponent())
                            {
                                auto meHit = mkMouse (safeHit.getComponent(), rx, ry, x11Mods (ev.xmotion.state), 0);
                                safeHit->mouseEnter (meHit);
                                if (safeHit.getComponent())
                                    Component::notifyMouseListeners (safeHit.getComponent(), Component::MouseListenerOp::enter, meHit);
                            }
                        }
                        if (safeHit.getComponent())
                        {
                            auto me = mkMouse (safeHit.getComponent(), rx, ry, x11Mods (ev.xmotion.state), 0);
                            safeHit->mouseMove (me);
                            if (safeHit.getComponent())
                                Component::notifyMouseListeners (safeHit.getComponent(), Component::MouseListenerOp::move, me);
                        }
                        setMouseCursor (effectiveCursorFor (safeHit.getComponent()));
                    }
                    break;
                }
                case ButtonRelease:
                {
                    if (ev.xbutton.button >= 4 && ev.xbutton.button <= 7) break;
                    const float rx = static_cast<float> (ev.xbutton.x);
                    const float ry = static_cast<float> (ev.xbutton.y);
                    if (auto* dnd = DragAndDropContainer::activeContainer(); dnd && dnd->isDragAndDropActive())
                        dnd->finishDrag (owner, { rx, ry });
                    Component::SafePointer<Component> st (mouseGrab.getComponent());
                    mouseGrab = nullptr;
                    Component::pressedComponent() = nullptr;
                    if (st.getComponent())
                    {
                        auto me = mkMouse (st.getComponent(), rx, ry, x11Mods (ev.xbutton.state), 1);
                        st->mouseUp (me);
                        if (st.getComponent()) Component::notifyMouseListeners (st.getComponent(), Component::MouseListenerOp::up, me);
                    }
                    needsPaint = true;
                    break;
                }
                case 2: // KeyPress
                {
                    XKeyEvent kev = ev.xkey;
                    KeySym sym = XLookupKeysym (&kev, (ev.xkey.state & ShiftMask) ? 1 : 0);
                    torq_wchar ch = 0;
                    const int kc = x11KeySymToTorq (sym, ch);
                    if (kc != 0)
                        Component::dispatchKeyPressedToTree (owner, KeyPress (kc, x11Mods (ev.xkey.state), ch));
                    needsPaint = true;
                    break;
                }
                default: break;
            }
        }

    private:
        Component* owner = nullptr;
        ::Display* display = nullptr;
        ::Window win = 0;
        GC gc = nullptr;
        Atom wmDelete = 0;
        int w = 800, h = 600;
        bool needsPaint = true, inNativeMove = false, dragged = false;
        Component::SafePointer<Component> mouseGrab;
        Component::SafePointer<Component> hovered;
        Point<float> downPos;
        Time downTime;
        Image fb;
        std::vector<uint8_t> bgra;
    };

    void pumpX11Events()
    {
        ::Display* d = sharedX11Display();
        if (! d) return;
        while (XPending (d) > 0)
        {
            XEvent ev {};
            XNextEvent (d, &ev);
            if (auto it = x11PeerMap().find (ev.xany.window); it != x11PeerMap().end() && it->second)
                it->second->handleEvent (ev);
        }
        for (auto& [w, p] : x11PeerMap())
            if (p) p->blitIfNeeded();
    }
   #endif

    class NonMacNativePluginEditor final : public AudioProcessorEditor, private Timer
    {
    public:
        NonMacNativePluginEditor (AudioPluginInstance& inst, tq::AudioProcessor& proc)
            : AudioProcessorEditor (inst), inner (proc)
        {
            setSize (640, 420);
            Component::SafePointer<NonMacNativePluginEditor> safe (this);
            inner.setNativeEditorResizeCallback ([safe] (int nw, int nh)
            {
                if (safe == nullptr || nw <= 0 || nh <= 0) return;
                safe->setSize (jmax (100, nw), jmax (80, nh));
                if (auto* top = safe->getTopLevelComponent(); top != nullptr && top != safe.getComponent())
                    top->setSize (jmax (100, nw), jmax (80, nh));
            });
            startTimerHz (30);
        }
        ~NonMacNativePluginEditor() override
        {
            stopTimer();
            inner.setNativeEditorResizeCallback (nullptr);
            if (nativeView) { inner.destroyNativeEditorView (nativeView); nativeView = nullptr; }
        }
        void parentHierarchyChanged() override
        {
            if (attached) return;
            auto* top = getTopLevelComponent();
            if (! top || ! top->getPeer() || ! top->getPeer()->getNativeHandle()) return;
            int w = getWidth(), h = getHeight();
            nativeView = inner.createNativeEditorView (top->getPeer()->getNativeHandle(), w, h);
            if (nativeView)
            {
                attached = true;
                setSize (jmax (100, w), jmax (80, h));
            }
        }
        void resized() override
        {
            if (attached) inner.resizeNativeEditorView (getWidth(), getHeight());
        }
        void timerCallback() override
        {
            if (attached) inner.idleNativeEditor();
        }
    private:
        tq::AudioProcessor& inner;
        void* nativeView = nullptr;
        bool attached = false;
    };
}

int TorqApplication::runMain (int argc, char** argv, std::function<std::unique_ptr<TorqApplication>()> factory)
{
    MessageManager::getInstance()->setCurrentThreadAsMessageThread();
    String cmd;
    for (int i = 1; i < argc; ++i)
    {
        if (i > 1) cmd += " ";
        const String a (argv[i]);
        cmd += a.containsChar (' ') ? a.quoted() : a;
    }
    activeCmdLine() = cmd;

    const bool isWorker = cmd.contains ("torqwave-plugin-scanner");
    auto app = factory();
    if (! app) return 1;
    activeInstance() = app.get();

   #if defined(_WIN32)
    nonMacDesktopActive() = ! isWorker;
   #else
    nonMacDesktopActive() = ! isWorker && (std::getenv ("DISPLAY") != nullptr || std::getenv ("WAYLAND_DISPLAY") != nullptr);
   #endif

    app->initialise (cmd);
    while (! tq::MessageLoop::instance().quitRequested())
    {
       #if defined(_WIN32)
        if (nonMacDesktopActive()) pumpWin32Events();
       #else
        if (nonMacDesktopActive()) pumpX11Events();
       #endif
        tq::MessageLoop::instance().dispatchPending (false);
        tq::MessageLoop::instance().runUntil (16);
    }
    app->shutdown();
    tq::shutdownVst3Modules();
    tq::shutdownVst2Modules();
    nonMacDesktopActive() = false;
    activeInstance() = nullptr;
    return 0;
}

bool ComponentPeer::isDesktopGuiRunning() noexcept { return nonMacDesktopActive(); }
void ComponentPeer::setDesktopGuiEnabledForTesting (bool enabled) { nonMacDesktopActive() = enabled; }
void ComponentPeer::pumpNativeEventLoop (int milliseconds)
{
   #if defined(_WIN32)
    if (nonMacDesktopActive()) pumpWin32Events();
   #else
    if (nonMacDesktopActive()) pumpX11Events();
   #endif
    tq::MessageLoop::instance().runUntil (jmax (1, milliseconds));
}
bool DragAndDropContainer::performExternalDragDropOfFiles (const StringArray&, bool, Component*, std::function<void()>) { return false; }
void NSViewComponent::syncPlatformView() {}
void NSViewComponent::detachPlatformView() {}
void NSViewComponent::resizeToFitView() {}
AudioProcessorEditor* createNativeHostedPluginEditor (AudioPluginInstance& inst, tq::AudioProcessor& proc)
{
    if (! nonMacDesktopActive() || ! proc.hasNativeEditor()) return nullptr;
    return new NonMacNativePluginEditor (inst, proc);
}

std::unique_ptr<ComponentPeer> ComponentPeer::createPlatformPeer (Component& owner, int styleFlags, void*)
{
    if (! nonMacDesktopActive()) return nullptr;
   #if defined(_WIN32)
    return std::make_unique<Win32ComponentPeer> (owner, styleFlags);
   #else
    return std::make_unique<X11ComponentPeer> (owner, styleFlags);
   #endif
}

void Desktop::refreshPlatformDisplays()
{
   #if defined(_WIN32)
    if (! nonMacDesktopActive()) return;
    Array<Display> found;
    EnumDisplayMonitors (nullptr, nullptr,
        [] (HMONITOR hMon, HDC, LPRECT, LPARAM data) -> BOOL {
            auto* out = reinterpret_cast<Array<Display>*> (data);
            MONITORINFO mi {};
            mi.cbSize = sizeof (mi);
            if (GetMonitorInfoW (hMon, &mi))
            {
                Display d;
                d.totalArea = { mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right - mi.rcMonitor.left, mi.rcMonitor.bottom - mi.rcMonitor.top };
                d.userArea = { mi.rcWork.left, mi.rcWork.top, mi.rcWork.right - mi.rcWork.left, mi.rcWork.bottom - mi.rcWork.top };
                d.userBounds = d.userArea;
                d.isMain = (mi.dwFlags & MONITORINFOF_PRIMARY) != 0;
                if (d.isMain) out->insert (0, d);
                else          out->add (d);
            }
            return TRUE;
        }, reinterpret_cast<LPARAM> (&found));
    if (! found.isEmpty()) disp.displays = std::move (found);
   #else
    if (! nonMacDesktopActive()) return;
    if (::Display* dpy = openSharedX11Display())
    {
        const int scr = DefaultScreen (dpy);
        Display d;
        d.totalArea = { 0, 0, DisplayWidth (dpy, scr), DisplayHeight (dpy, scr) };
        d.userArea = d.totalArea;
        d.userBounds = d.totalArea;
        d.isMain = true;
        disp.displays.clear();
        disp.displays.add (d);
    }
   #endif
}

void PopupMenu::showMenuAsync (const Options& opts, std::function<void (int)> cb) const
{
   #if defined(_WIN32)
    if (nonMacDesktopActive())
    {
        std::function<HMENU (const PopupMenu&)> buildMenu = [&] (const PopupMenu& pm) -> HMENU {
            HMENU hm = CreatePopupMenu();
            for (const auto& item : pm.getItems())
            {
                if (item.isSeparator) { AppendMenuW (hm, MF_SEPARATOR, 0, nullptr); continue; }
                const auto wtxt = utf8ToWide (item.text);
                UINT flags = MF_STRING | (item.isEnabled ? MF_ENABLED : MF_GRAYED) | (item.isTicked ? MF_CHECKED : MF_UNCHECKED);
                if (item.subMenu)
                {
                    HMENU sub = buildMenu (*item.subMenu);
                    AppendMenuW (hm, flags | MF_POPUP, reinterpret_cast<UINT_PTR> (sub), wtxt.c_str());
                }
                else
                {
                    AppendMenuW (hm, flags, static_cast<UINT_PTR> (item.itemID), wtxt.c_str());
                }
            }
            return hm;
        };
        HMENU root = buildMenu (*this);
        POINT pt {};
        if (! opts.useMousePos && ! opts.targetArea.isEmpty()) { pt.x = opts.targetArea.getX(); pt.y = opts.targetArea.getBottom(); }
        else GetCursorPos (&pt);
        HWND hwnd = GetActiveWindow();
        const int chosen = static_cast<int> (TrackPopupMenuEx (root, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN, pt.x, pt.y, hwnd ? hwnd : GetDesktopWindow(), nullptr));
        DestroyMenu (root);
        if (cb) cb (chosen);
        return;
    }
   #else
    (void) opts;
   #endif
    if (cb) cb (0);
}

void MenuBarModel::menuItemsChanged() {}
void MenuBarModel::setMacMainMenu (MenuBarModel*, const PopupMenu*, const String&) {}

void AlertWindow::showMessageBoxAsync (MessageBoxIconType icon, const String& title, const String& msg, const String&, Component*, ModalCallbackFunction::Callback* cb)
{
   #if defined(_WIN32)
    if (nonMacDesktopActive())
    {
        const UINT ico = (icon == MessageBoxIconType::WarningIcon) ? MB_ICONWARNING : MB_ICONINFORMATION;
        MessageBoxW (GetActiveWindow(), utf8ToWide (msg).c_str(), utf8ToWide (title).c_str(), MB_OK | ico);
    }
   #else
    if (nonMacDesktopActive())
    {
        ChildProcess cp;
        cp.start (StringArray { "zenity", (icon == MessageBoxIconType::WarningIcon ? "--warning" : "--info"),
                                "--title", title, "--text", msg });
        cp.waitForProcessToFinish (60000);
    }
   #endif
    if (cb) { cb->modalStateFinished (0); delete cb; }
}

void AlertWindow::showOkCancelBox (MessageBoxIconType icon, const String& title, const String& msg, const String& okText, const String& cancelText, Component*, ModalCallbackFunction::Callback* cb)
{
    int res = 0;
   #if defined(_WIN32)
    (void) okText; (void) cancelText;
    if (nonMacDesktopActive())
    {
        const UINT ico = (icon == MessageBoxIconType::WarningIcon) ? MB_ICONWARNING : MB_ICONQUESTION;
        res = (MessageBoxW (GetActiveWindow(), utf8ToWide (msg).c_str(), utf8ToWide (title).c_str(), MB_OKCANCEL | ico) == IDOK) ? 1 : 0;
    }
   #else
    (void) icon;
    if (nonMacDesktopActive())
    {
        StringArray args { "zenity", "--question", "--title", title, "--text", msg };
        if (okText.isNotEmpty())     { args.add ("--ok-label");     args.add (okText); }
        if (cancelText.isNotEmpty()) { args.add ("--cancel-label"); args.add (cancelText); }
        ChildProcess cp;
        if (cp.start (args) && cp.waitForProcessToFinish (60000))
            res = (cp.getExitCode() == 0) ? 1 : 0;
    }
   #endif
    if (cb) { cb->modalStateFinished (res); delete cb; }
}

void AlertWindow::showYesNoCancelBox (MessageBoxIconType icon, const String& title, const String& msg, const String& yesText, const String& noText, const String& cancelText, Component*, ModalCallbackFunction::Callback* cb)
{
    int res = 0;
   #if defined(_WIN32)
    (void) yesText; (void) noText; (void) cancelText;
    if (nonMacDesktopActive())
    {
        const UINT ico = (icon == MessageBoxIconType::WarningIcon) ? MB_ICONWARNING : MB_ICONQUESTION;
        const int r = MessageBoxW (GetActiveWindow(), utf8ToWide (msg).c_str(), utf8ToWide (title).c_str(), MB_YESNOCANCEL | ico);
        res = (r == IDYES) ? 1 : ((r == IDNO) ? 2 : 0);
    }
   #else
    (void) icon;
    if (nonMacDesktopActive())
    {
        StringArray args { "zenity", "--question", "--title", title, "--text", msg,
                           "--ok-label", yesText.isNotEmpty() ? yesText : String ("Yes"),
                           "--cancel-label", cancelText.isNotEmpty() ? cancelText : String ("Cancel"),
                           "--extra-button", noText.isNotEmpty() ? noText : String ("No") };
        ChildProcess cp;
        if (cp.start (args))
        {
            const String out = cp.readAllProcessOutput().trim();
            const int code = cp.getExitCode();
            if (code == 0) res = 1;
            else if (out == (noText.isNotEmpty() ? noText : String ("No"))) res = 2;
            else res = 0;
        }
    }
   #endif
    if (cb) { cb->modalStateFinished (res); delete cb; }
}

void AlertWindow::showAsync (const MessageBoxOptions& opts, std::function<void (int)> cb)
{
    int res = 0;
    const int nBtns = opts.button3.isNotEmpty() ? 3 : (opts.button2.isNotEmpty() ? 2 : 1);
   #if defined(_WIN32)
    if (nonMacDesktopActive())
    {
        const UINT flags = (nBtns == 3) ? MB_YESNOCANCEL : ((nBtns == 2) ? MB_OKCANCEL : MB_OK);
        const int r = MessageBoxW (GetActiveWindow(), utf8ToWide (opts.message).c_str(), utf8ToWide (opts.title).c_str(), flags);
        if (nBtns == 1)      res = 0;
        else if (nBtns == 2) res = (r == IDOK) ? 1 : 0;
        else                 res = (r == IDYES) ? 1 : ((r == IDNO) ? 2 : 0);
    }
   #else
    if (nonMacDesktopActive())
    {
        if (nBtns == 1)
        {
            ChildProcess cp;
            cp.start (StringArray { "zenity", "--info", "--title", opts.title, "--text", opts.message });
            cp.waitForProcessToFinish (60000);
            res = 0;
        }
        else if (nBtns == 2)
        {
            StringArray args { "zenity", "--question", "--title", opts.title, "--text", opts.message,
                               "--ok-label", opts.button1, "--cancel-label", opts.button2 };
            ChildProcess cp;
            if (cp.start (args) && cp.waitForProcessToFinish (60000))
                res = (cp.getExitCode() == 0) ? 1 : 0;
        }
        else
        {
            StringArray args { "zenity", "--question", "--title", opts.title, "--text", opts.message,
                               "--ok-label", opts.button1, "--cancel-label", opts.button3, "--extra-button", opts.button2 };
            ChildProcess cp;
            if (cp.start (args))
            {
                const String out = cp.readAllProcessOutput().trim();
                const int code = cp.getExitCode();
                res = (code == 0) ? 1 : ((out == opts.button2) ? 2 : 0);
            }
        }
    }
   #endif
    if (cb) cb (res);
}

void Process::setDockIconVisible (bool) {}
bool Process::isRunningUnderDebugger() noexcept
{
   #if defined(_WIN32)
    return IsDebuggerPresent() != 0;
   #else
    const String status = File ("/proc/self/status").loadFileAsString();
    const int idx = status.indexOf ("TracerPid:");
    if (idx >= 0) return status.substring (idx + 10).trimStart().getIntValue() > 0;
    return false;
   #endif
}

bool Process::openDocument (const String& docUrl, const String&)
{
   #if defined(_WIN32)
    return reinterpret_cast<intptr_t> (ShellExecuteA (nullptr, "open", docUrl.toRawUTF8(), nullptr, nullptr, SW_SHOWNORMAL)) > 32;
   #else
    ChildProcess cp;
    return cp.start (StringArray { "xdg-open", docUrl });
   #endif
}

void File::revealToUser() const { Process::openDocument (getParentDirectory().getFullPathName()); }
bool File::startAsProcess (const String& params) const { return Process::openDocument (getFullPathName(), params); }
bool URL::launchInDefaultBrowser() const { return Process::openDocument (urlStr); }

namespace SystemClipboard
{
    static String gClip;
    void copyTextToClipboard (const String& t)
    {
        gClip = t;
       #if defined(_WIN32)
        if (OpenClipboard (nullptr))
        {
            EmptyClipboard();
            const auto w = utf8ToWide (t);
            if (HGLOBAL h = GlobalAlloc (GMEM_MOVEABLE, (w.size() + 1) * sizeof (wchar_t)))
            {
                std::memcpy (GlobalLock (h), w.c_str(), (w.size() + 1) * sizeof (wchar_t));
                GlobalUnlock (h);
                SetClipboardData (CF_UNICODETEXT, h);
            }
            CloseClipboard();
        }
       #else
        if (nonMacDesktopActive())
        {
            if (FILE* pipe = popen ("xclip -selection clipboard 2>/dev/null || wl-copy 2>/dev/null", "w"))
            {
                const auto s = t.toStdString();
                if (! s.empty()) std::fwrite (s.data(), 1, s.size(), pipe);
                pclose (pipe);
            }
        }
       #endif
    }
    String getTextFromClipboard()
    {
       #if defined(_WIN32)
        if (OpenClipboard (nullptr))
        {
            String res;
            if (HANDLE h = GetClipboardData (CF_UNICODETEXT))
                if (const auto* w = static_cast<const wchar_t*> (GlobalLock (h)))
                {
                    res = wideToUtf8 (w);
                    GlobalUnlock (h);
                }
            CloseClipboard();
            if (res.isNotEmpty()) return res;
        }
       #else
        if (nonMacDesktopActive())
        {
            if (FILE* pipe = popen ("xclip -o -selection clipboard 2>/dev/null || wl-paste -n 2>/dev/null", "r"))
            {
                std::string out;
                char buf[512];
                while (const size_t n = std::fread (buf, 1, sizeof (buf), pipe))
                    out.append (buf, n);
                pclose (pipe);
                if (! out.empty()) return String::fromUTF8 (out.c_str());
            }
        }
       #endif
        return gClip;
    }
}

void FileChooser::launchAsync (int flags, std::function<void (const FileChooser&)> cb, FilePreviewComponent*)
{
    results.clear();
   #if defined(_WIN32)
    if (nonMacDesktopActive())
    {
        const bool isSave = (flags & FileBrowserComponent::saveMode) != 0;
        const bool canMulti = (flags & FileBrowserComponent::canSelectMultipleItems) != 0 && ! isSave;
        const bool warnOverwrite = (flags & FileBrowserComponent::warnAboutOverwriting) != 0;
        const bool canDirs = (flags & FileBrowserComponent::canSelectDirectories) != 0 && (flags & FileBrowserComponent::canSelectFiles) == 0;
        if (canDirs)
        {
            BROWSEINFOW bi {};
            const auto wTitle = utf8ToWide (dialogTitle);
            bi.lpszTitle = wTitle.c_str();
            bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
            if (LPITEMIDLIST pidl = SHBrowseForFolderW (&bi))
            {
                wchar_t buf[MAX_PATH] {};
                if (SHGetPathFromIDListW (pidl, buf))
                    results.emplace_back (wideToUtf8 (buf));
                CoTaskMemFree (pidl);
            }
        }
        else
        {
            std::vector<wchar_t> fileBuf (32768, L'\0');
            const auto initName = initialFile.isDirectory() ? String() : initialFile.getFileName();
            if (initName.isNotEmpty())
            {
                const auto wn = utf8ToWide (initName);
                const size_t n = std::min (wn.size(), fileBuf.size() - 1);
                std::copy_n (wn.data(), n, fileBuf.data());
                fileBuf[n] = L'\0';
            }
            const auto initDir = utf8ToWide (initialFile.isDirectory() ? initialFile.getFullPathName() : initialFile.getParentDirectory().getFullPathName());
            const auto wTitle = utf8ToWide (dialogTitle);
            std::wstring wFilter;
            if (filePatterns.isNotEmpty() && filePatterns != "*" && filePatterns != "*.*")
            {
                const auto pats = utf8ToWide (filePatterns);
                wFilter = L"Supported Files (" + pats + L")";
                wFilter.push_back (L'\0');
                wFilter += pats;
                wFilter.push_back (L'\0');
            }
            wFilter += L"All Files (*.*)";
            wFilter.push_back (L'\0');
            wFilter += L"*.*";
            wFilter.push_back (L'\0');
            wFilter.push_back (L'\0');
            OPENFILENAMEW ofn {};
            ofn.lStructSize = sizeof (ofn);
            ofn.lpstrFile = fileBuf.data();
            ofn.nMaxFile = static_cast<DWORD> (fileBuf.size());
            ofn.lpstrFilter = wFilter.c_str();
            ofn.nFilterIndex = 1;
            ofn.lpstrInitialDir = initDir.empty() ? nullptr : initDir.c_str();
            ofn.lpstrTitle = wTitle.empty() ? nullptr : wTitle.c_str();
            ofn.Flags = OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_EXPLORER
                      | (isSave ? (warnOverwrite ? OFN_OVERWRITEPROMPT : 0) : (OFN_FILEMUSTEXIST | (canMulti ? OFN_ALLOWMULTISELECT : 0)));
            const BOOL ok = isSave ? GetSaveFileNameW (&ofn) : GetOpenFileNameW (&ofn);
            if (ok && fileBuf[0] != 0)
            {
                const wchar_t* p = fileBuf.data();
                const std::wstring first (p);
                p += first.size() + 1;
                if (canMulti && *p != 0)
                {
                    const File dir (wideToUtf8 (first));
                    while (*p != 0)
                    {
                        const std::wstring name (p);
                        results.emplace_back (dir.getChildFile (wideToUtf8 (name)));
                        p += name.size() + 1;
                    }
                }
                else
                {
                    results.emplace_back (wideToUtf8 (first));
                }
            }
        }
    }
   #else
    if (nonMacDesktopActive())
    {
        const bool isSave = (flags & FileBrowserComponent::saveMode) != 0;
        const bool canMulti = (flags & FileBrowserComponent::canSelectMultipleItems) != 0 && ! isSave;
        const bool warnOverwrite = (flags & FileBrowserComponent::warnAboutOverwriting) != 0;
        const bool canDirs = (flags & FileBrowserComponent::canSelectDirectories) != 0 && (flags & FileBrowserComponent::canSelectFiles) == 0;
        StringArray args { "zenity", "--file-selection" };
        if (isSave) { args.add ("--save"); if (warnOverwrite) args.add ("--confirm-overwrite"); }
        if (canMulti) { args.add ("--multiple"); args.add ("--separator=\n"); }
        if (canDirs) args.add ("--directory");
        if (dialogTitle.isNotEmpty()) { args.add ("--title"); args.add (dialogTitle); }
        if (initialFile != File()) { args.add ("--filename=" + initialFile.getFullPathName()); }
        if (! canDirs && filePatterns.isNotEmpty() && filePatterns != "*" && filePatterns != "*.*")
        {
            const auto tokens = StringArray::fromTokens (filePatterns, ";, ", "");
            if (! tokens.isEmpty())
                args.add ("--file-filter=Supported Files | " + tokens.joinIntoString (" "));
        }
        ChildProcess cp;
        if (cp.start (args))
        {
            const String out = cp.readAllProcessOutput().trim();
            if (out.isNotEmpty() && cp.getExitCode() == 0)
            {
                for (const auto& line : StringArray::fromLines (out))
                    if (line.trim().isNotEmpty())
                        results.emplace_back (line.trim());
            }
        }
    }
   #endif
    if (cb) cb (*this);
}
#endif
}
