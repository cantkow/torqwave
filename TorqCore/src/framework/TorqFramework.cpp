#include "torq/TorqHeader.h"
#include "tq/AudioGraph.h"
#include "tq/Font.h"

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
 #include <shellapi.h>
 #include <commdlg.h>
 #include <shlobj.h>
#else
 #include <fcntl.h>
 #include <signal.h>
 #include <sys/wait.h>
 #include <unistd.h>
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
        [[nodiscard]] float getDefaultValue() const override { return 0.5f; }
        [[nodiscard]] String getText (float norm, int) const override { return String (norm, 3); }
    private:
        tq::AudioParameter& param;
    };

    class HostedTqPluginInstance final : public AudioPluginInstance
    {
    public:
        HostedTqPluginInstance (std::unique_ptr<tq::AudioProcessor> proc, PluginDescription desc)
            : AudioPluginInstance (BusesProperties()
                                       .withInput ("Input", AudioChannelSet::canonicalChannelSet (proc->getNumInputChannels()), proc->getNumInputChannels() > 0)
                                       .withOutput ("Output", AudioChannelSet::canonicalChannelSet (jmax (1, proc->getNumOutputChannels())), true)),
              inner (std::move (proc)), description (std::move (desc))
        {
            for (const auto& p : inner->parameters())
                addParameter (new HostedTqParam (*p));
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
                    uriToBundle[info.uri] = f.nativePath();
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
            std::string bundlePath = File (desc.fileOrIdentifier).nativePath();
            {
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

   #if TORQ_MAC
    //==========================================================================
    // Clean-room macOS AudioUnit AudioPluginFormat (backed by tq::enumerateAudioUnits / instantiateAudioUnit)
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
                if (cb) cb (nullptr, "Audio Unit not found: " + name);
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
            cb (nullptr, "Audio Unit not found: " + desc.name);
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
    manager.addFormat (std::make_unique<Vst3PluginFormat>());
   #if TORQ_MAC
    manager.addFormat (std::make_unique<AudioUnitPluginFormat>());
   #endif
   #if TORQ_PLUGINHOST_LV2
    manager.addFormat (std::make_unique<Lv2PluginFormat>());
   #endif
}

//==============================================================================
// Default system TrueType font cache (Regular, Bold, Italic, BoldItalic, Mono, MonoBold)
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

    struct FontFaceCache
    {
        std::unique_ptr<tq::FontFace> regular, bold, italic, boldItalic, mono, monoBold;
        std::unique_ptr<tq::FontFace> symbols, sfns, dingbats;

        FontFaceCache()
        {
           #if TORQ_MAC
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
    STARTUPINFOA si {};
    si.cb = sizeof (si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = (streamFlags & wantStdOut) ? wPipe : GetStdHandle (STD_OUTPUT_HANDLE);
    si.hStdError  = (streamFlags & wantStdErr) ? wPipe : GetStdHandle (STD_ERROR_HANDLE);
    PROCESS_INFORMATION pi {};
    std::vector<char> mutableCmd (cmd.begin(), cmd.end());
    mutableCmd.push_back ('\0');
    const BOOL ok = CreateProcessA (nullptr, mutableCmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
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
   #endif
}

int TorqApplication::runMain (int argc, char** argv, std::function<std::unique_ptr<TorqApplication>()> factory)
{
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
    MessageManager::getInstance()->runDispatchLoop();
    app->shutdown();
    tq::shutdownVst3Modules();
    nonMacDesktopActive() = false;
    activeInstance() = nullptr;
    return 0;
}

bool ComponentPeer::isDesktopGuiRunning() noexcept { return nonMacDesktopActive(); }
void ComponentPeer::setDesktopGuiEnabledForTesting (bool enabled) { nonMacDesktopActive() = enabled; }
void ComponentPeer::pumpNativeEventLoop (int milliseconds) { tq::MessageLoop::instance().runUntil (jmax (1, milliseconds)); }
bool DragAndDropContainer::performExternalDragDropOfFiles (const StringArray&, bool, Component*, std::function<void()>) { return false; }
void NSViewComponent::syncPlatformView() {}
void NSViewComponent::detachPlatformView() {}
void NSViewComponent::resizeToFitView() {}
AudioProcessorEditor* createNativeHostedPluginEditor (AudioPluginInstance&, tq::AudioProcessor&) { return nullptr; }

std::unique_ptr<ComponentPeer> ComponentPeer::createPlatformPeer (Component&, int, void*) { return nullptr; }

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
    (void) icon; (void) title; (void) msg;
   #endif
    if (cb) { cb->modalStateFinished (0); delete cb; }
}

void AlertWindow::showOkCancelBox (MessageBoxIconType icon, const String& title, const String& msg, const String&, const String&, Component*, ModalCallbackFunction::Callback* cb)
{
    int res = 0;
   #if defined(_WIN32)
    if (nonMacDesktopActive())
    {
        const UINT ico = (icon == MessageBoxIconType::WarningIcon) ? MB_ICONWARNING : MB_ICONQUESTION;
        res = (MessageBoxW (GetActiveWindow(), utf8ToWide (msg).c_str(), utf8ToWide (title).c_str(), MB_OKCANCEL | ico) == IDOK) ? 1 : 0;
    }
   #else
    (void) icon; (void) title; (void) msg;
   #endif
    if (cb) { cb->modalStateFinished (res); delete cb; }
}

void AlertWindow::showYesNoCancelBox (MessageBoxIconType icon, const String& title, const String& msg, const String&, const String&, const String&, Component*, ModalCallbackFunction::Callback* cb)
{
    int res = 0;
   #if defined(_WIN32)
    if (nonMacDesktopActive())
    {
        const UINT ico = (icon == MessageBoxIconType::WarningIcon) ? MB_ICONWARNING : MB_ICONQUESTION;
        const int r = MessageBoxW (GetActiveWindow(), utf8ToWide (msg).c_str(), utf8ToWide (title).c_str(), MB_YESNOCANCEL | ico);
        res = (r == IDYES) ? 1 : ((r == IDNO) ? 2 : 0);
    }
   #else
    (void) icon; (void) title; (void) msg;
   #endif
    if (cb) { cb->modalStateFinished (res); delete cb; }
}

void AlertWindow::showAsync (const MessageBoxOptions& opts, std::function<void (int)> cb)
{
    int res = 0;
   #if defined(_WIN32)
    if (nonMacDesktopActive())
    {
        const UINT flags = opts.button3.isNotEmpty() ? MB_YESNOCANCEL : (opts.button2.isNotEmpty() ? MB_OKCANCEL : MB_OK);
        const int r = MessageBoxW (GetActiveWindow(), utf8ToWide (opts.message).c_str(), utf8ToWide (opts.title).c_str(), flags);
        if (opts.button3.isNotEmpty()) res = (r == IDYES) ? 0 : ((r == IDNO) ? 1 : 2);
        else if (opts.button2.isNotEmpty()) res = (r == IDOK) ? 0 : 1;
    }
   #else
    (void) opts;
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
            wchar_t fileBuf[4096] {};
            const auto initName = initialFile.isDirectory() ? String() : initialFile.getFileName();
            if (initName.isNotEmpty())
            {
                const auto wn = utf8ToWide (initName);
                wcsncpy (fileBuf, wn.c_str(), 4095);
            }
            const auto initDir = utf8ToWide (initialFile.isDirectory() ? initialFile.getFullPathName() : initialFile.getParentDirectory().getFullPathName());
            const auto wTitle = utf8ToWide (dialogTitle);
            std::wstring wFilter;
            if (fileFilters.isNotEmpty() && fileFilters != "*" && fileFilters != "*.*")
            {
                const auto pats = utf8ToWide (fileFilters);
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
            ofn.lpstrFile = fileBuf;
            ofn.nMaxFile = 4096;
            ofn.lpstrFilter = wFilter.c_str();
            ofn.nFilterIndex = 1;
            ofn.lpstrInitialDir = initDir.empty() ? nullptr : initDir.c_str();
            ofn.lpstrTitle = wTitle.empty() ? nullptr : wTitle.c_str();
            ofn.Flags = OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | (isSave ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
            const BOOL ok = isSave ? GetSaveFileNameW (&ofn) : GetOpenFileNameW (&ofn);
            if (ok && fileBuf[0] != 0)
                results.emplace_back (wideToUtf8 (fileBuf));
        }
    }
   #else
    if (nonMacDesktopActive())
    {
        const bool isSave = (flags & FileBrowserComponent::saveMode) != 0;
        const bool canDirs = (flags & FileBrowserComponent::canSelectDirectories) != 0 && (flags & FileBrowserComponent::canSelectFiles) == 0;
        StringArray args { "zenity", "--file-selection" };
        if (isSave)  args.add ("--save");
        if (canDirs) args.add ("--directory");
        if (dialogTitle.isNotEmpty()) { args.add ("--title"); args.add (dialogTitle); }
        if (initialFile != File()) { args.add ("--filename=" + initialFile.getFullPathName()); }
        if (! canDirs && fileFilters.isNotEmpty() && fileFilters != "*" && fileFilters != "*.*")
        {
            const auto tokens = StringArray::fromTokens (fileFilters, ";, ", "");
            if (! tokens.isEmpty())
                args.add ("--file-filter=Supported Files | " + tokens.joinIntoString (" "));
        }
        ChildProcess cp;
        if (cp.start (args))
        {
            const String out = cp.readAllProcessOutput().trim();
            if (out.isNotEmpty() && cp.getExitCode() == 0)
                results.emplace_back (out);
        }
    }
   #endif
    if (cb) cb (*this);
}
#endif
}
