#pragma once

#include "tq/AudioBuffer.h"
#include "tq/Math.h"
#include "tq/Midi.h"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace tq
{
    /** Clean-room audio parameter descriptor & normalized value store. */
    class AudioParameter
    {
    public:
        AudioParameter (std::string id, std::string name, float minVal, float maxVal, float defaultVal)
            : paramId (std::move (id)), paramName (std::move (name)),
              range (minVal, maxVal), defaultValue (defaultVal),
              currentNorm (range.convertTo0to1 (defaultVal)) {}

        virtual ~AudioParameter() = default;

        [[nodiscard]] const std::string& id() const noexcept   { return paramId; }
        [[nodiscard]] const std::string& name() const noexcept { return paramName; }
        [[nodiscard]] virtual float getNormalized() const noexcept { return currentNorm.load (std::memory_order_relaxed); }
        [[nodiscard]] float getValue() const noexcept          { return range.convertFrom0to1 (getNormalized()); }
        [[nodiscard]] float getDefaultValue() const noexcept   { return defaultValue; }
        [[nodiscard]] virtual float getDefaultNormalized() const noexcept { return range.convertTo0to1 (defaultValue); }
        [[nodiscard]] virtual std::string formatValue (float norm) const
        {
            char buf[64];
            std::snprintf (buf, sizeof (buf), "%.3g", static_cast<double> (range.convertFrom0to1 (clamp (0.0f, 1.0f, norm))));
            return std::string (buf);
        }

        virtual void setNormalized (float norm) noexcept
        {
            currentNorm.store (clamp (0.0f, 1.0f, norm), std::memory_order_relaxed);
        }

        void setValue (float plain) noexcept
        {
            setNormalized (range.convertTo0to1 (plain));
        }

    protected:
        std::string paramId;
        std::string paramName;
        NormalisableRange<float> range;
        float defaultValue = 0.0f;
        std::atomic<float> currentNorm { 0.0f };
    };

    /** Clean-room transport / playhead snapshot passed to hosted plugins. */
    struct PlayHeadInfo
    {
        double bpm = 120.0;
        int timeSigNumerator = 4;
        int timeSigDenominator = 4;
        bool isPlaying = false;
        bool isLooping = false;
        int64_t samplePosition = 0;
        double ppqPosition = 0.0;
        double barPositionMusic = 0.0;
        bool hasBarPosition = false;
        double cycleStartMusic = 0.0;
        double cycleEndMusic = 0.0;
        bool hasCyclePoints = false;
    };

    /** Clean-room audio processor base (built-in effects, synths, and hosted VST3/AU/LV2/CLAP plugins). */
    class AudioProcessor
    {
    public:
        virtual ~AudioProcessor() = default;

        [[nodiscard]] virtual std::string getName() const = 0;
        virtual void prepareToPlay (double sampleRate, int maxBlockSize) = 0;
        virtual void releaseResources() {}
        virtual void reset() {}
        virtual void processBlock (AudioBuffer<float>& audio, MidiBuffer& midi) = 0;

        [[nodiscard]] virtual int getNumInputChannels() const noexcept  { return 2; }
        [[nodiscard]] virtual int getNumOutputChannels() const noexcept { return 2; }
        [[nodiscard]] virtual int getSidechainInputChannels() const noexcept { return 0; }
        [[nodiscard]] virtual bool acceptsMidi() const noexcept         { return false; }
        [[nodiscard]] virtual bool producesMidi() const noexcept        { return false; }
        [[nodiscard]] virtual bool isMidiEffect() const noexcept        { return false; }
        [[nodiscard]] virtual int getLatencySamples() const noexcept    { return latencySamples.load (std::memory_order_relaxed); }

        std::function<void (int /*paramIndex*/, float /*normalizedValue*/)> onParameterValueChanged;
        std::function<void (int /*paramIndex*/, bool /*isStarting*/)> onParameterGestureChanged;
        std::function<void (int /*newLatencySamples*/)> onLatencyChanged;

        [[nodiscard]] virtual std::vector<uint8_t> getState() const { return {}; }
        virtual bool setState (std::span<const uint8_t>) { return true; }

        virtual void setPlayHeadInfo (const PlayHeadInfo& info) noexcept { playHead = info; }
        [[nodiscard]] const PlayHeadInfo& getPlayHeadInfo() const noexcept { return playHead; }

        /** Native plugin editor view hooks (NSView* on macOS, HWND on Windows, X11 Window ptr on Linux). */
        [[nodiscard]] virtual bool hasNativeEditor() const noexcept { return false; }
        [[nodiscard]] virtual bool needsWindowBeforeAttach() const noexcept { return false; }
        [[nodiscard]] virtual void* createNativeEditorView (void* parentNativeView, int& widthOut, int& heightOut)
        {
            (void) parentNativeView; (void) widthOut; (void) heightOut;
            return nullptr;
        }
        virtual bool attachNativeEditorViewToWindow (void* parentNativeView, int& widthOut, int& heightOut)
        {
            (void) parentNativeView; (void) widthOut; (void) heightOut;
            return true;
        }
        virtual void resizeNativeEditorView (int /*width*/, int /*height*/) {}
        virtual void setNativeEditorResizeCallback (std::function<void (int, int)>) {}
        virtual void idleNativeEditor() {}
        virtual void destroyNativeEditorView (void* view) { (void) view; }

        [[nodiscard]] const std::vector<std::unique_ptr<AudioParameter>>& parameters() const noexcept { return params; }

        void setLatencySamples (int samples) noexcept { latencySamples.store (max (0, samples), std::memory_order_relaxed); }

    protected:
        AudioParameter* addParameter (std::unique_ptr<AudioParameter> p)
        {
            auto* raw = p.get();
            params.push_back (std::move (p));
            return raw;
        }

        std::vector<std::unique_ptr<AudioParameter>> params;
        std::atomic<int> latencySamples { 0 };
        PlayHeadInfo playHead;
    };

    //==========================================================================
    /** Clean-room topological audio processing graph with per-channel routing and bypass. */
    class AudioGraph final : public AudioProcessor
    {
    public:
        using NodeId = uint32_t;

        struct Connection
        {
            NodeId srcNode = 0;
            int srcChannel = 0;
            NodeId dstNode = 0;
            int dstChannel = 0;
            bool isMidi = false;
        };

        struct Node
        {
            NodeId id = 0;
            std::unique_ptr<AudioProcessor> processor;
            bool bypassed = false;
            bool isAudioInput = false;
            bool isAudioOutput = false;
        };

        AudioGraph();
        ~AudioGraph() override = default;

        [[nodiscard]] std::string getName() const override { return "TorqCore AudioGraph"; }

        NodeId addNode (std::unique_ptr<AudioProcessor> proc);
        NodeId addAudioInputNode (int numChannels = 2);
        NodeId addAudioOutputNode (int numChannels = 2);
        bool removeNode (NodeId id);
        [[nodiscard]] Node* getNode (NodeId id) noexcept;

        bool addConnection (Connection c);
        void clearConnections();
        void rebuild();

        void prepareToPlay (double sampleRate, int maxBlockSize) override;
        void releaseResources() override;
        void processBlock (AudioBuffer<float>& audio, MidiBuffer& midi) override;

    private:
        struct RenderStep
        {
            size_t nodeIndex = 0;
            std::vector<Connection> incoming;
        };

        NodeId nextId = 1;
        double currentRate = 48000.0;
        int currentBlockSize = 512;
        bool prepared = false;

        std::vector<Node> nodes;
        std::vector<Connection> connections;
        std::vector<RenderStep> schedule;
        std::vector<AudioBuffer<float>> nodeBuffers;
        std::vector<MidiBuffer> nodeMidi;
    };

    //==========================================================================
    /** Clean-room LV2 plugin descriptor & host (zero lilv/serd/sord/suil — uses tq::RdfGraph + dlopen). */
    struct Lv2PluginInfo
    {
        std::string uri;
        std::string name;
        std::filesystem::path bundleDir;
        std::filesystem::path binaryPath;

        struct Port
        {
            int index = 0;
            std::string symbol;
            std::string name;
            bool isAudio = false;
            bool isControl = false;
            bool isAtom = false;
            bool supportsMidi = false;
            bool isInput = false;
            bool isOutput = false;
            float minValue = 0.0f;
            float maxValue = 1.0f;
            float defaultValue = 0.0f;
        };
        std::vector<Port> ports;
    };

    /** Scans an LV2 bundle directory (*.lv2) using TorqCore's clean-room Turtle parser. */
    [[nodiscard]] std::vector<Lv2PluginInfo> scanLv2Bundle (const std::filesystem::path& bundleDir,
                                                            std::string* errorOut = nullptr);

    /** Instantiates a live LV2 AudioProcessor directly from an Lv2PluginInfo descriptor. */
    [[nodiscard]] std::unique_ptr<AudioProcessor> instantiateLv2Plugin (const Lv2PluginInfo& info,
                                                                        double sampleRate,
                                                                        std::string* errorOut = nullptr);

   #if defined(__APPLE__)
    /** Clean-room macOS Audio Unit v2 descriptor & host (pure Apple AudioToolbox, zero JUCE). */
    struct AuPluginInfo
    {
        uint32_t componentType = 0;
        uint32_t componentSubType = 0;
        uint32_t componentManufacturer = 0;
        std::string name;
        std::string manufacturer;
    };

    [[nodiscard]] std::vector<AuPluginInfo> enumerateAudioUnits();
    [[nodiscard]] std::unique_ptr<AudioProcessor> instantiateAudioUnit (const AuPluginInfo& info,
                                                                        double sampleRate,
                                                                        int maxBlockSize,
                                                                        std::string* errorOut = nullptr);
    void instantiateAudioUnitAsync (const AuPluginInfo& info,
                                    double sampleRate,
                                    int maxBlockSize,
                                    std::function<void (std::unique_ptr<AudioProcessor>, std::string)> callback);
   #endif

    //==========================================================================
    /** Clean-room VST3 binary ABI descriptor & host (zero third-party SDK code). */
    struct Vst3PluginInfo
    {
        uint8_t classId[16] {};
        std::string name;
        std::string vendor;
        std::string category;
        std::string subCategories;
        std::filesystem::path bundlePath;
    };

    [[nodiscard]] std::vector<Vst3PluginInfo> scanVst3Bundle (const std::filesystem::path& bundlePath,
                                                              std::string* errorOut = nullptr);

    [[nodiscard]] std::unique_ptr<AudioProcessor> instantiateVst3Plugin (const Vst3PluginInfo& info,
                                                                         double sampleRate,
                                                                         int maxBlockSize,
                                                                         std::string* errorOut = nullptr);
    void shutdownVst3Modules();

    //==========================================================================
    /** Clean-room 64-bit VST 2.4 binary ABI descriptor & host (zero third-party SDK code). */
    struct Vst2PluginInfo
    {
        int32_t uniqueId = 0;
        int32_t shellPluginId = 0;
        int32_t version = 0;
        std::string name;
        std::string vendor;
        std::string category;
        bool isInstrument = false;
        int numInputs = 2;
        int numOutputs = 2;
        int numParams = 0;
        bool hasEditor = false;
        bool usesChunks = false;
        std::filesystem::path binaryPath;
    };

    [[nodiscard]] std::vector<Vst2PluginInfo> scanVst2Plugin (const std::filesystem::path& pluginPath,
                                                              std::string* errorOut = nullptr);

    [[nodiscard]] std::unique_ptr<AudioProcessor> instantiateVst2Plugin (const Vst2PluginInfo& info,
                                                                         double sampleRate,
                                                                         int maxBlockSize,
                                                                         std::string* errorOut = nullptr);

    /** Instantiates a 64-bit VST2 plugin directly from an in-process entry function (for testing). */
    [[nodiscard]] std::unique_ptr<AudioProcessor> instantiateVst2FromEntry (void* entryPointFn,
                                                                            int32_t shellPluginId,
                                                                            double sampleRate,
                                                                            int maxBlockSize,
                                                                            std::string* errorOut = nullptr);
    void shutdownVst2Modules();
}
