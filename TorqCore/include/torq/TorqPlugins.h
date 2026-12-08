#pragma once

#include "torq/TorqCore.h"
#include "torq/TorqIo.h"
#include "torq/TorqEvents.h"
#include "torq/TorqAudio.h"
#include "tq/AudioGraph.h"

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace torq
{
    class Component;
    class AudioProcessor;

    //==========================================================================
    // ParameterID & AudioProcessorParameter hierarchy
    class ParameterID
    {
    public:
        ParameterID (const String& id, int verHint = 1) : paramID (id), versionHint (verHint) {}
        [[nodiscard]] const String& getParamID() const noexcept { return paramID; }
        [[nodiscard]] int getVersionHint() const noexcept { return versionHint; }
    private:
        String paramID;
        int versionHint = 1;
    };

    class AudioProcessorParameter
    {
    public:
        class Listener
        {
        public:
            virtual ~Listener() = default;
            virtual void parameterValueChanged (int parameterIndex, float newValue) = 0;
            virtual void parameterGestureChanged (int parameterIndex, bool gestureIsStarting) = 0;
        };

        virtual ~AudioProcessorParameter() = default;
        [[nodiscard]] virtual float getValue() const = 0;
        virtual void setValue (float newValue) = 0;
        [[nodiscard]] virtual float getDefaultValue() const = 0;
        [[nodiscard]] virtual String getName (int maximumStringLength) const = 0;
        [[nodiscard]] virtual String getLabel() const { return {}; }
        [[nodiscard]] virtual int getNumSteps() const { return 0x7fffffff; }
        [[nodiscard]] virtual bool isDiscrete() const { return false; }
        [[nodiscard]] virtual bool isBoolean() const  { return false; }
        [[nodiscard]] virtual bool isAutomatable() const { return true; }
        [[nodiscard]] virtual bool isMetaParameter() const { return false; }
        [[nodiscard]] virtual String getText (float normalizedValue, int) const { return String (normalizedValue, 3); }
        [[nodiscard]] virtual float getValueForText (const String& text) const { return text.getFloatValue(); }
        [[nodiscard]] virtual String getCurrentValueAsText() const { return getText (getValue(), 64); }
        [[nodiscard]] virtual StringArray getAllValueStrings() const { return {}; }

        void setValueNotifyingHost (float newValue)
        {
            setValue (newValue);
            sendValueChangedMessageToListeners (newValue);
        }
        void beginChangeGesture();
        void endChangeGesture();
        void addListener (Listener* l) { if (l && std::find (listeners.begin(), listeners.end(), l) == listeners.end()) listeners.push_back (l); }
        void removeListener (Listener* l) { listeners.erase (std::remove (listeners.begin(), listeners.end(), l), listeners.end()); }
        [[nodiscard]] int getParameterIndex() const noexcept { return paramIndex; }
        void setParameterIndex (int idx) noexcept { paramIndex = idx; }
        void setOwnerProcessor (AudioProcessor* proc) noexcept { ownerProcessor = proc; }

    protected:
        void sendValueChangedMessageToListeners (float newVal);

    private:
        int paramIndex = -1;
        AudioProcessor* ownerProcessor = nullptr;
        std::vector<Listener*> listeners;
    };

    class HostedAudioProcessorParameter : public AudioProcessorParameter
    {
    public:
        [[nodiscard]] virtual String getParameterID() const = 0;
    };

    class AudioProcessorParameterWithID : public HostedAudioProcessorParameter
    {
    public:
        AudioProcessorParameterWithID (const ParameterID& pid, const String& paramName, const String& paramLabel = {})
            : paramID (pid.getParamID()), name (paramName), label (paramLabel) {}
        AudioProcessorParameterWithID (const String& pid, const String& paramName, const String& paramLabel = {})
            : paramID (pid), name (paramName), label (paramLabel) {}

        [[nodiscard]] String getParameterID() const override { return paramID; }
        [[nodiscard]] String getName (int maxLen) const override { return maxLen > 0 ? name.substring (0, maxLen) : name; }
        [[nodiscard]] String getLabel() const override { return label; }

        const String paramID;
        const String name;
        const String label;
    };

    class RangedAudioParameter : public AudioProcessorParameterWithID
    {
    public:
        RangedAudioParameter (const ParameterID& pid, const String& pname, const String& plabel = {})
            : AudioProcessorParameterWithID (pid, pname, plabel) {}
        [[nodiscard]] virtual const NormalisableRange<float>& getNormalisableRange() const = 0;
        [[nodiscard]] float convertTo0to1 (float plain) const noexcept   { return getNormalisableRange().convertTo0to1 (plain); }
        [[nodiscard]] float convertFrom0to1 (float norm) const noexcept  { return getNormalisableRange().convertFrom0to1 (norm); }
    };

    struct AudioParameterFloatAttributes
    {
        String label;
        std::function<String (float, int)> stringFromValue;
        std::function<float (const String&)> valueFromString;
        [[nodiscard]] AudioParameterFloatAttributes withLabel (const String& l) const { auto a = *this; a.label = l; return a; }
        [[nodiscard]] AudioParameterFloatAttributes withStringFromValueFunction (std::function<String (float, int)> fn) const
        {
            auto a = *this; a.stringFromValue = std::move (fn); return a;
        }
        [[nodiscard]] AudioParameterFloatAttributes withValueFromStringFunction (std::function<float (const String&)> fn) const
        {
            auto a = *this; a.valueFromString = std::move (fn); return a;
        }
    };

    class AudioParameterFloat : public RangedAudioParameter
    {
    public:
        AudioParameterFloat (const ParameterID& pid, const String& pname, NormalisableRange<float> r, float defVal,
                             const AudioParameterFloatAttributes& attrs = {})
            : RangedAudioParameter (pid, pname, attrs.label), range (r), defaultVal (defVal),
              currentVal (defVal), strFromVal (attrs.stringFromValue), valFromStr (attrs.valueFromString) {}
        AudioParameterFloat (const ParameterID& pid, const String& pname, float minV, float maxV, float defVal)
            : AudioParameterFloat (pid, pname, NormalisableRange<float> (minV, maxV), defVal) {}
        AudioParameterFloat (const String& pid, const String& pname, NormalisableRange<float> r, float defVal,
                             const AudioParameterFloatAttributes& attrs = {})
            : AudioParameterFloat (ParameterID (pid), pname, r, defVal, attrs) {}
        AudioParameterFloat (const String& pid, const String& pname, float minV, float maxV, float defVal)
            : AudioParameterFloat (ParameterID (pid), pname, NormalisableRange<float> (minV, maxV), defVal) {}

        [[nodiscard]] const NormalisableRange<float>& getNormalisableRange() const override { return range; }
        [[nodiscard]] float get() const noexcept { return currentVal.load (std::memory_order_relaxed); }
        operator float() const noexcept { return get(); }
        AudioParameterFloat& operator= (float plain) { setValueNotifyingHost (convertTo0to1 (plain)); return *this; }

        [[nodiscard]] float getValue() const override { return convertTo0to1 (get()); }
        void setValue (float norm) override { currentVal.store (convertFrom0to1 (jlimit (0.0f, 1.0f, norm)), std::memory_order_relaxed); }
        [[nodiscard]] float getDefaultValue() const override { return convertTo0to1 (defaultVal); }
        [[nodiscard]] String getText (float norm, int maxLen) const override
        {
            const float plain = convertFrom0to1 (norm);
            if (strFromVal) return strFromVal (plain, maxLen);
            return String (plain, 2);
        }
        [[nodiscard]] float getValueForText (const String& text) const override
        {
            return convertTo0to1 (valFromStr ? valFromStr (text) : text.getFloatValue());
        }

        const NormalisableRange<float> range;

    private:
        float defaultVal = 0.0f;
        std::atomic<float> currentVal { 0.0f };
        std::function<String (float, int)> strFromVal;
        std::function<float (const String&)> valFromStr;
    };

    class AudioParameterInt : public RangedAudioParameter
    {
    public:
        AudioParameterInt (const ParameterID& pid, const String& pname, int minV, int maxV, int defVal)
            : RangedAudioParameter (pid, pname),
              range (static_cast<float> (minV), static_cast<float> (maxV), 1.0f),
              defaultVal (defVal), currentVal (defVal) {}
        AudioParameterInt (const String& pid, const String& pname, int minV, int maxV, int defVal)
            : AudioParameterInt (ParameterID (pid), pname, minV, maxV, defVal) {}

        [[nodiscard]] const NormalisableRange<float>& getNormalisableRange() const override { return range; }
        [[nodiscard]] int get() const noexcept { return currentVal.load (std::memory_order_relaxed); }
        operator int() const noexcept { return get(); }
        AudioParameterInt& operator= (int v) { setValueNotifyingHost (convertTo0to1 (static_cast<float> (v))); return *this; }
        [[nodiscard]] float getValue() const override { return convertTo0to1 (static_cast<float> (get())); }
        void setValue (float norm) override { currentVal.store (roundToInt (convertFrom0to1 (jlimit (0.0f, 1.0f, norm))), std::memory_order_relaxed); }
        [[nodiscard]] float getDefaultValue() const override { return convertTo0to1 (static_cast<float> (defaultVal)); }
        [[nodiscard]] bool isDiscrete() const override { return true; }
        [[nodiscard]] String getText (float norm, int) const override { return String (roundToInt (convertFrom0to1 (norm))); }

    private:
        NormalisableRange<float> range;
        int defaultVal = 0;
        std::atomic<int> currentVal { 0 };
    };

    class AudioParameterBool : public RangedAudioParameter
    {
    public:
        AudioParameterBool (const ParameterID& pid, const String& pname, bool defVal)
            : RangedAudioParameter (pid, pname), range (0.0f, 1.0f, 1.0f), defaultVal (defVal), currentVal (defVal) {}
        AudioParameterBool (const String& pid, const String& pname, bool defVal)
            : AudioParameterBool (ParameterID (pid), pname, defVal) {}

        [[nodiscard]] const NormalisableRange<float>& getNormalisableRange() const override { return range; }
        [[nodiscard]] bool get() const noexcept { return currentVal.load (std::memory_order_relaxed); }
        operator bool() const noexcept { return get(); }
        AudioParameterBool& operator= (bool b) { setValueNotifyingHost (b ? 1.0f : 0.0f); return *this; }
        [[nodiscard]] float getValue() const override { return get() ? 1.0f : 0.0f; }
        void setValue (float norm) override { currentVal.store (norm >= 0.5f, std::memory_order_relaxed); }
        [[nodiscard]] float getDefaultValue() const override { return defaultVal ? 1.0f : 0.0f; }
        [[nodiscard]] bool isBoolean() const override { return true; }
        [[nodiscard]] bool isDiscrete() const override { return true; }
        [[nodiscard]] int getNumSteps() const override { return 2; }
        [[nodiscard]] StringArray getAllValueStrings() const override { return { "Off", "On" }; }
        [[nodiscard]] String getText (float norm, int) const override { return norm >= 0.5f ? "On" : "Off"; }

    private:
        NormalisableRange<float> range;
        bool defaultVal = false;
        std::atomic<bool> currentVal { false };
    };

    class AudioParameterChoice : public RangedAudioParameter
    {
    public:
        AudioParameterChoice (const ParameterID& pid, const String& pname, const StringArray& c, int defIdx)
            : RangedAudioParameter (pid, pname), choices (c),
              range (0.0f, static_cast<float> (jmax (1, c.size() - 1)), 1.0f),
              defaultIdx (defIdx), currentIdx (defIdx) {}
        AudioParameterChoice (const String& pid, const String& pname, const StringArray& c, int defIdx)
            : AudioParameterChoice (ParameterID (pid), pname, c, defIdx) {}

        [[nodiscard]] const NormalisableRange<float>& getNormalisableRange() const override { return range; }
        [[nodiscard]] int getIndex() const noexcept { return jlimit (0, jmax (0, choices.size() - 1), currentIdx.load (std::memory_order_relaxed)); }
        [[nodiscard]] String getCurrentChoiceName() const { return choices[getIndex()]; }
        operator int() const noexcept { return getIndex(); }
        AudioParameterChoice& operator= (int idx) { setValueNotifyingHost (convertTo0to1 (static_cast<float> (idx))); return *this; }
        [[nodiscard]] float getValue() const override { return convertTo0to1 (static_cast<float> (getIndex())); }
        void setValue (float norm) override
        {
            currentIdx.store (jlimit (0, jmax (0, choices.size() - 1), roundToInt (convertFrom0to1 (jlimit (0.0f, 1.0f, norm)))), std::memory_order_relaxed);
        }
        [[nodiscard]] float getDefaultValue() const override { return convertTo0to1 (static_cast<float> (defaultIdx)); }
        [[nodiscard]] bool isDiscrete() const override { return true; }
        [[nodiscard]] int getNumSteps() const override { return jmax (1, choices.size()); }
        [[nodiscard]] String getText (float norm, int) const override
        {
            return choices[jlimit (0, jmax (0, choices.size() - 1), roundToInt (convertFrom0to1 (norm)))];
        }
        [[nodiscard]] StringArray getAllValueStrings() const override { return choices; }
        const StringArray choices;

    private:
        NormalisableRange<float> range;
        int defaultIdx = 0;
        std::atomic<int> currentIdx { 0 };
    };

    //==========================================================================
    // AudioPlayHead & AudioProcessorListener
    class AudioPlayHead
    {
    public:
        struct TimeSignature { int numerator = 4; int denominator = 4; };
        struct LoopPoints { double ppqStart = 0.0; double ppqEnd = 0.0; };
        struct PositionInfo
        {
            Optional<double> bpm;
            Optional<TimeSignature> timeSig;
            Optional<int64> timeInSamples;
            Optional<double> timeInSeconds;
            Optional<double> ppqPosition;
            Optional<double> ppqPositionOfLastBarStart;
            Optional<LoopPoints> loopPoints;
            bool playing = false;
            bool recording = false;
            bool looping = false;

            [[nodiscard]] Optional<double> getBpm() const noexcept { return bpm; }
            void setBpm (double v) noexcept { bpm = v; }
            [[nodiscard]] Optional<TimeSignature> getTimeSignature() const noexcept { return timeSig; }
            void setTimeSignature (TimeSignature ts) noexcept { timeSig = ts; }
            [[nodiscard]] Optional<int64> getTimeInSamples() const noexcept { return timeInSamples; }
            void setTimeInSamples (int64 s) noexcept { timeInSamples = s; }
            [[nodiscard]] Optional<double> getTimeInSeconds() const noexcept { return timeInSeconds; }
            void setTimeInSeconds (double s) noexcept { timeInSeconds = s; }
            [[nodiscard]] Optional<double> getPpqPosition() const noexcept { return ppqPosition; }
            void setPpqPosition (double p) noexcept { ppqPosition = p; }
            [[nodiscard]] Optional<double> getPpqPositionOfLastBarStart() const noexcept { return ppqPositionOfLastBarStart; }
            void setPpqPositionOfLastBarStart (double p) noexcept { ppqPositionOfLastBarStart = p; }
            [[nodiscard]] Optional<LoopPoints> getLoopPoints() const noexcept { return loopPoints; }
            void setLoopPoints (LoopPoints lp) noexcept { loopPoints = lp; }
            [[nodiscard]] bool getIsPlaying() const noexcept { return playing; }
            void setIsPlaying (bool b) noexcept { playing = b; }
            [[nodiscard]] bool getIsRecording() const noexcept { return recording; }
            void setIsRecording (bool b) noexcept { recording = b; }
            [[nodiscard]] bool getIsLooping() const noexcept { return looping; }
            void setIsLooping (bool b) noexcept { looping = b; }
        };

        virtual ~AudioPlayHead() = default;
        virtual Optional<PositionInfo> getPosition() const = 0;
    };

    class AudioProcessor;

    class AudioProcessorListener
    {
    public:
        struct ChangeDetails
        {
            bool latencyChanged = false;
            bool parameterInfoChanged = false;
            bool programChanged = false;
            bool nonParameterStateChanged = false;
            [[nodiscard]] ChangeDetails withLatencyChanged (bool b) const noexcept { auto d = *this; d.latencyChanged = b; return d; }
            [[nodiscard]] ChangeDetails withParameterInfoChanged (bool b) const noexcept { auto d = *this; d.parameterInfoChanged = b; return d; }
            [[nodiscard]] ChangeDetails withNonParameterStateChanged (bool b) const noexcept { auto d = *this; d.nonParameterStateChanged = b; return d; }
        };
        virtual ~AudioProcessorListener() = default;
        virtual void audioProcessorParameterChanged (AudioProcessor*, int, float) {}
        virtual void audioProcessorParameterChangeGestureBegin (AudioProcessor*, int) {}
        virtual void audioProcessorParameterChangeGestureEnd (AudioProcessor*, int) {}
        virtual void audioProcessorChanged (AudioProcessor*, const ChangeDetails&) {}
    };

    //==========================================================================
    // PluginDescription
    struct PluginDescription
    {
        String name;
        String descriptiveName;
        String pluginFormatName;
        String category;
        String manufacturerName;
        String version;
        String fileOrIdentifier;
        Time lastFileModTime;
        Time lastInfoUpdateTime;
        int deprecatedUid = 0;
        int uniqueId = 0;
        bool isInstrument = false;
        int numInputChannels = 0;
        int numOutputChannels = 0;
        bool hasSharedContainer = false;

        [[nodiscard]] String createIdentifierString() const
        {
            return pluginFormatName + "-" + name + "-" + String::toHexString (uniqueId);
        }
        [[nodiscard]] bool isDuplicateOf (const PluginDescription& o) const
        {
            return pluginFormatName == o.pluginFormatName && fileOrIdentifier == o.fileOrIdentifier
                   && name == o.name && uniqueId == o.uniqueId;
        }
        [[nodiscard]] std::unique_ptr<XmlElement> createXml() const
        {
            auto xml = std::make_unique<XmlElement> ("PLUGIN");
            xml->setAttribute ("name", name);
            xml->setAttribute ("descriptiveName", descriptiveName);
            xml->setAttribute ("format", pluginFormatName);
            xml->setAttribute ("category", category);
            xml->setAttribute ("manufacturer", manufacturerName);
            xml->setAttribute ("version", version);
            xml->setAttribute ("file", fileOrIdentifier);
            xml->setAttribute ("uniqueId", String::toHexString (uniqueId));
            xml->setAttribute ("uid", String::toHexString (uniqueId));
            xml->setAttribute ("isInstrument", isInstrument);
            xml->setAttribute ("fileTime", String::toHexString (lastFileModTime.toMilliseconds()));
            xml->setAttribute ("infoUpdateTime", String::toHexString (lastInfoUpdateTime.toMilliseconds()));
            xml->setAttribute ("numInputs", numInputChannels);
            xml->setAttribute ("numOutputs", numOutputChannels);
            return xml;
        }
        bool loadFromXml (const XmlElement& xml)
        {
            if (! xml.hasTagName ("PLUGIN")) return false;
            name             = xml.getStringAttribute ("name");
            descriptiveName  = xml.getStringAttribute ("descriptiveName", name);
            pluginFormatName = xml.getStringAttribute ("format");
            category         = xml.getStringAttribute ("category");
            manufacturerName = xml.getStringAttribute ("manufacturer");
            version          = xml.getStringAttribute ("version");
            fileOrIdentifier = xml.getStringAttribute ("file");
            uniqueId         = xml.hasAttribute ("uniqueId") ? xml.getStringAttribute ("uniqueId").getHexValue32()
                                                             : xml.getStringAttribute ("uid").getHexValue32();
            isInstrument     = xml.getBoolAttribute ("isInstrument", false);
            lastFileModTime  = Time (xml.getStringAttribute ("fileTime").getHexValue64());
            lastInfoUpdateTime = Time (xml.getStringAttribute ("infoUpdateTime").getHexValue64());
            numInputChannels  = xml.getIntAttribute ("numInputs", 0);
            numOutputChannels = xml.getIntAttribute ("numOutputs", 0);
            return name.isNotEmpty() || fileOrIdentifier.isNotEmpty();
        }
    };

    //==========================================================================
    // AudioProcessor & AudioProcessorEditor
    class AudioProcessorEditor;

    class AudioProcessor
    {
    public:
        struct BusProperties
        {
            String name;
            AudioChannelSet defaultLayout;
            bool isActivatedByDefault = true;
        };

        struct BusesProperties
        {
            std::vector<BusProperties> inputBuses;
            std::vector<BusProperties> outputBuses;

            [[nodiscard]] BusesProperties withInput (const String& name, const AudioChannelSet& cs, bool activeByDefault = true) const
            {
                auto b = *this; b.inputBuses.push_back ({ name, cs, activeByDefault }); return b;
            }
            [[nodiscard]] BusesProperties withOutput (const String& name, const AudioChannelSet& cs, bool activeByDefault = true) const
            {
                auto b = *this; b.outputBuses.push_back ({ name, cs, activeByDefault }); return b;
            }
        };

        struct BusesLayout
        {
            Array<AudioChannelSet> inputBuses;
            Array<AudioChannelSet> outputBuses;

            [[nodiscard]] AudioChannelSet getMainInputChannelSet() const  { return inputBuses.isEmpty() ? AudioChannelSet::disabled() : inputBuses[0]; }
            [[nodiscard]] AudioChannelSet getMainOutputChannelSet() const { return outputBuses.isEmpty() ? AudioChannelSet::disabled() : outputBuses[0]; }
            [[nodiscard]] AudioChannelSet getChannelSet (bool isInput, int idx) const { return isInput ? inputBuses[idx] : outputBuses[idx]; }
            [[nodiscard]] int getMainInputChannels() const  { return getMainInputChannelSet().size(); }
            [[nodiscard]] int getMainOutputChannels() const { return getMainOutputChannelSet().size(); }
            bool operator== (const BusesLayout& o) const { return inputBuses == o.inputBuses && outputBuses == o.outputBuses; }
            bool operator!= (const BusesLayout& o) const { return ! (*this == o); }
        };

        class Bus
        {
        public:
            Bus (AudioProcessor& owner_, bool isIn_, int idx_, const String& n_, const AudioChannelSet& def_, bool enabled_)
                : owner (owner_), isIn (isIn_), index (idx_), busName (n_), defaultLayout (def_), currentLayout (enabled_ ? def_ : AudioChannelSet::disabled()), enabledByDefault (enabled_) {}

            [[nodiscard]] bool isInput() const noexcept { return isIn; }
            [[nodiscard]] bool isMain() const noexcept  { return index == 0; }
            [[nodiscard]] int getBusIndex() const noexcept { return index; }
            [[nodiscard]] const String& getName() const noexcept { return busName; }
            [[nodiscard]] bool isEnabled() const noexcept { return ! currentLayout.isDisabled(); }
            [[nodiscard]] bool isEnabledByDefault() const noexcept { return enabledByDefault; }
            [[nodiscard]] int getNumberOfChannels() const noexcept { return currentLayout.size(); }
            [[nodiscard]] AudioChannelSet getCurrentLayout() const { return currentLayout; }
            [[nodiscard]] AudioChannelSet getDefaultLayout() const { return defaultLayout; }
            bool setCurrentLayout (const AudioChannelSet& cs) { return owner.setChannelLayoutOfBus (isIn, index, cs); }
            void setLayoutUnchecked (const AudioChannelSet& cs) { currentLayout = cs; }
            bool enable (bool shouldEnable = true) { currentLayout = shouldEnable ? defaultLayout : AudioChannelSet::disabled(); return true; }

        private:
            AudioProcessor& owner;
            bool isIn = true;
            int index = 0;
            String busName;
            AudioChannelSet defaultLayout;
            AudioChannelSet currentLayout;
            bool enabledByDefault = true;
        };

        AudioProcessor()
        {
            inBuses.add (new Bus (*this, true, 0, "Input", AudioChannelSet::stereo(), true));
            outBuses.add (new Bus (*this, false, 0, "Output", AudioChannelSet::stereo(), true));
        }
        explicit AudioProcessor (const BusesProperties& bp)
        {
            for (size_t i = 0; i < bp.inputBuses.size(); ++i)
                inBuses.add (new Bus (*this, true, static_cast<int> (i), bp.inputBuses[i].name, bp.inputBuses[i].defaultLayout, bp.inputBuses[i].isActivatedByDefault));
            for (size_t i = 0; i < bp.outputBuses.size(); ++i)
                outBuses.add (new Bus (*this, false, static_cast<int> (i), bp.outputBuses[i].name, bp.outputBuses[i].defaultLayout, bp.outputBuses[i].isActivatedByDefault));
        }
        virtual ~AudioProcessor() = default;

        [[nodiscard]] virtual const String getName() const = 0;
        virtual void prepareToPlay (double sampleRate, int maximumExpectedSamplesPerBlock) = 0;
        virtual void releaseResources() = 0;
        virtual void processBlock (AudioBuffer<float>&, MidiBuffer&) = 0;
        virtual void processBlockBypassed (AudioBuffer<float>&, MidiBuffer&) {}
        virtual void reset() {}

        [[nodiscard]] virtual double getTailLengthSeconds() const { return 0.0; }
        [[nodiscard]] virtual bool acceptsMidi() const { return false; }
        [[nodiscard]] virtual bool producesMidi() const { return false; }
        [[nodiscard]] virtual bool isMidiEffect() const { return false; }

        [[nodiscard]] virtual AudioProcessorEditor* createEditor() { return nullptr; }
        [[nodiscard]] virtual bool hasEditor() const { return false; }

        [[nodiscard]] virtual int getNumPrograms() { return 1; }
        [[nodiscard]] virtual int getCurrentProgram() { return 0; }
        virtual void setCurrentProgram (int) {}
        [[nodiscard]] virtual const String getProgramName (int) { return {}; }
        virtual void changeProgramName (int, const String&) {}

        virtual void getStateInformation (MemoryBlock&) {}
        virtual void setStateInformation (const void*, int) {}

        virtual bool isBusesLayoutSupported (const BusesLayout&) const { return true; }

        [[nodiscard]] int getBusCount (bool isInput) const noexcept { return isInput ? inBuses.size() : outBuses.size(); }
        [[nodiscard]] Bus* getBus (bool isInput, int idx) noexcept { return isInput ? inBuses[idx] : outBuses[idx]; }
        [[nodiscard]] const Bus* getBus (bool isInput, int idx) const noexcept { return isInput ? inBuses[idx] : outBuses[idx]; }

        [[nodiscard]] BusesLayout getBusesLayout() const
        {
            BusesLayout l;
            for (auto* b : inBuses) l.inputBuses.add (b->getCurrentLayout());
            for (auto* b : outBuses) l.outputBuses.add (b->getCurrentLayout());
            return l;
        }
        bool setBusesLayout (const BusesLayout& l)
        {
            if (! isBusesLayoutSupported (l)) return false;
            for (int i = 0; i < jmin (inBuses.size(), l.inputBuses.size()); ++i) inBuses[i]->setLayoutUnchecked (l.inputBuses[i]);
            for (int i = 0; i < jmin (outBuses.size(), l.outputBuses.size()); ++i) outBuses[i]->setLayoutUnchecked (l.outputBuses[i]);
            return true;
        }
        bool setBusesLayoutWithoutEnabling (const BusesLayout& l) { return setBusesLayout (l); }
        bool enableAllBuses()
        {
            for (auto* b : inBuses) b->enable (true);
            for (auto* b : outBuses) b->enable (true);
            return true;
        }
        bool setPlayConfigDetails (int numIns, int numOuts, double sr, int blk)
        {
            if (! inBuses.isEmpty()) inBuses[0]->setLayoutUnchecked (AudioChannelSet::canonicalChannelSet (numIns));
            if (! outBuses.isEmpty()) outBuses[0]->setLayoutUnchecked (AudioChannelSet::canonicalChannelSet (numOuts));
            setRateAndBufferSizeDetails (sr, blk);
            return true;
        }
        void setRateAndBufferSizeDetails (double sr, int blk) noexcept { currentSampleRate = sr; currentBlockSize = blk; }
        [[nodiscard]] double getSampleRate() const noexcept { return currentSampleRate; }
        [[nodiscard]] int getBlockSize() const noexcept { return currentBlockSize; }
        [[nodiscard]] int getTotalNumInputChannels() const noexcept
        {
            int n = 0; for (auto* b : inBuses) n += b->getNumberOfChannels(); return n;
        }
        [[nodiscard]] int getTotalNumOutputChannels() const noexcept
        {
            int n = 0; for (auto* b : outBuses) n += b->getNumberOfChannels(); return n;
        }
        [[nodiscard]] int getMainBusNumInputChannels() const noexcept  { return inBuses.isEmpty() ? 0 : inBuses[0]->getNumberOfChannels(); }
        [[nodiscard]] int getMainBusNumOutputChannels() const noexcept { return outBuses.isEmpty() ? 0 : outBuses[0]->getNumberOfChannels(); }
        [[nodiscard]] AudioChannelSet getChannelLayoutOfBus (bool isInput, int idx) const
        {
            if (auto* b = getBus (isInput, idx)) return b->getCurrentLayout();
            return AudioChannelSet::disabled();
        }
        bool setChannelLayoutOfBus (bool isInput, int busIdx, const AudioChannelSet& layout)
        {
            auto* b = getBus (isInput, busIdx);
            if (! b) return false;
            auto proposed = getBusesLayout();
            if (isInput)
            {
                if (! isPositiveAndBelow (busIdx, proposed.inputBuses.size())) return false;
                proposed.inputBuses.set (busIdx, layout);
            }
            else
            {
                if (! isPositiveAndBelow (busIdx, proposed.outputBuses.size())) return false;
                proposed.outputBuses.set (busIdx, layout);
            }
            if (isBusesLayoutSupported (proposed))
            {
                b->setLayoutUnchecked (layout);
                return true;
            }
            // Many processors require symmetric main input/output layout when widening a bus.
            if (busIdx == 0 && ! proposed.inputBuses.isEmpty() && ! proposed.outputBuses.isEmpty())
            {
                if (isInput) proposed.outputBuses.set (0, layout);
                else         proposed.inputBuses.set (0, layout);
                if (isBusesLayoutSupported (proposed))
                {
                    inBuses[0]->setLayoutUnchecked (layout);
                    outBuses[0]->setLayoutUnchecked (layout);
                    return true;
                }
            }
            return false;
        }
        [[nodiscard]] int getChannelCountOfBus (bool isInput, int idx) const noexcept
        {
            if (auto* b = getBus (isInput, idx)) return b->getNumberOfChannels();
            return 0;
        }
        [[nodiscard]] int getChannelIndexInProcessBlockBuffer (bool isInput, int busIdx, int chInBus) const noexcept
        {
            int off = 0;
            const auto& arr = isInput ? inBuses : outBuses;
            for (int i = 0; i < jmin (busIdx, arr.size()); ++i) off += arr[i]->getNumberOfChannels();
            return off + chInBus;
        }
        [[nodiscard]] AudioBuffer<float> getBusBuffer (AudioBuffer<float>& processBlockBuffer, bool isInput, int busIdx) const
        {
            auto* b = getBus (isInput, busIdx);
            if (! b || b->getNumberOfChannels() <= 0) return {};
            const int startCh = getChannelIndexInProcessBlockBuffer (isInput, busIdx, 0);
            const int nCh = jmin (b->getNumberOfChannels(), jmax (0, processBlockBuffer.getNumChannels() - startCh));
            if (nCh <= 0) return {};
            return AudioBuffer<float> (processBlockBuffer.getArrayOfWritePointers() + startCh, nCh, processBlockBuffer.getNumSamples());
        }

        void setPlayHead (AudioPlayHead* ph) noexcept { playHead = ph; }
        [[nodiscard]] AudioPlayHead* getPlayHead() const noexcept { return playHead; }
        void setNonRealtime (bool isNonRt) noexcept { nonRealtime = isNonRt; }
        [[nodiscard]] bool isNonRealtime() const noexcept { return nonRealtime; }
        void setLatencySamples (int s) { latencySamples = jmax (0, s); updateHostDisplay (AudioProcessorListener::ChangeDetails().withLatencyChanged (true)); }
        [[nodiscard]] int getLatencySamples() const noexcept { return latencySamples; }
        void suspendProcessing (bool s) noexcept { suspended = s; }
        [[nodiscard]] bool isSuspended() const noexcept { return suspended; }

        void addParameter (AudioProcessorParameter* p)
        {
            if (! p) return;
            p->setParameterIndex (ownedParams.size());
            p->setOwnerProcessor (this);
            ownedParams.add (p);
            paramPtrs.add (p);
        }
        void addHostedParameter (std::unique_ptr<HostedAudioProcessorParameter> p)
        {
            if (p) addParameter (p.release());
        }
        [[nodiscard]] const Array<AudioProcessorParameter*>& getParameters() const noexcept { return paramPtrs; }
        [[nodiscard]] virtual AudioProcessorParameter* getBypassParameter() const { return nullptr; }

        void addListener (AudioProcessorListener* l) { if (l && std::find (listeners.begin(), listeners.end(), l) == listeners.end()) listeners.push_back (l); }
        void removeListener (AudioProcessorListener* l) { listeners.erase (std::remove (listeners.begin(), listeners.end(), l), listeners.end()); }
        void updateHostDisplay (const AudioProcessorListener::ChangeDetails& d = {})
        {
            for (auto* l : listeners) l->audioProcessorChanged (this, d);
        }
        void notifyParameterChanged (int idx, float newVal)
        {
            for (auto* l : listeners) l->audioProcessorParameterChanged (this, idx, newVal);
        }
        void notifyParameterGesture (int idx, bool starting)
        {
            for (auto* l : listeners)
            {
                if (starting) l->audioProcessorParameterChangeGestureBegin (this, idx);
                else          l->audioProcessorParameterChangeGestureEnd (this, idx);
            }
        }
        [[nodiscard]] CriticalSection& getCallbackLock() noexcept { return callbackLock; }

        [[nodiscard]] AudioProcessorEditor* createEditorIfNeeded() { return createEditorAndMakeActive(); }
        [[nodiscard]] AudioProcessorEditor* createEditorAndMakeActive()
        {
            if (activeEditor != nullptr) return activeEditor;
            activeEditor = createEditor();
            return activeEditor;
        }
        [[nodiscard]] AudioProcessorEditor* getActiveEditor() const noexcept { return activeEditor; }
        void editorBeingDeleted (AudioProcessorEditor* ed) noexcept
        {
            if (activeEditor == ed) activeEditor = nullptr;
        }

        using ChangeDetails = AudioProcessorListener::ChangeDetails;

        static void copyXmlToBinary (const XmlElement& xml, MemoryBlock& destData)
        {
            const String text = xml.toString (XmlElement::TextFormat().singleLine());
            const uint32 magic = 0x21324356u;
            const uint32 len = static_cast<uint32> (text.getNumBytesAsUTF8());
            destData.setSize (8u + len + 1u);
            auto* b = static_cast<uint8*> (destData.getData());
            ByteOrder::writeLittleEndianInt (b, magic);
            ByteOrder::writeLittleEndianInt (b + 4, len);
            std::memcpy (b + 8, text.toRawUTF8(), len);
            b[8 + len] = 0;
        }
        [[nodiscard]] static std::unique_ptr<XmlElement> getXmlFromBinary (const void* data, int sizeInBytes)
        {
            if (! data || sizeInBytes <= 8) return nullptr;
            const auto* b = static_cast<const uint8*> (data);
            if (ByteOrder::littleEndianInt (b) == 0x21324356u)
            {
                const uint32 len = ByteOrder::littleEndianInt (b + 4);
                if (static_cast<int> (len) <= sizeInBytes - 8)
                    return parseXML (String::fromUTF8 (reinterpret_cast<const char*> (b + 8), static_cast<int> (len)));
            }
            return parseXML (String::fromUTF8 (reinterpret_cast<const char*> (data), sizeInBytes));
        }

    private:
        OwnedArray<Bus> inBuses;
        OwnedArray<Bus> outBuses;
        OwnedArray<AudioProcessorParameter> ownedParams;
        Array<AudioProcessorParameter*> paramPtrs;
        std::vector<AudioProcessorListener*> listeners;
        AudioPlayHead* playHead = nullptr;
        double currentSampleRate = 48000.0;
        int currentBlockSize = 512;
        int latencySamples = 0;
        bool nonRealtime = false;
        bool suspended = false;
        AudioProcessorEditor* activeEditor = nullptr;
        CriticalSection callbackLock;
    };

    inline void AudioProcessorParameter::beginChangeGesture()
    {
        for (auto* l : listeners) l->parameterGestureChanged (paramIndex, true);
        if (ownerProcessor) ownerProcessor->notifyParameterGesture (paramIndex, true);
    }
    inline void AudioProcessorParameter::endChangeGesture()
    {
        for (auto* l : listeners) l->parameterGestureChanged (paramIndex, false);
        if (ownerProcessor) ownerProcessor->notifyParameterGesture (paramIndex, false);
    }
    inline void AudioProcessorParameter::sendValueChangedMessageToListeners (float newVal)
    {
        for (auto* l : listeners) l->parameterValueChanged (paramIndex, newVal);
        if (ownerProcessor) ownerProcessor->notifyParameterChanged (paramIndex, newVal);
    }

    //==========================================================================
    // AudioPluginInstance & AudioPluginFormat & AudioPluginFormatManager
    class AudioPluginInstance : public AudioProcessor
    {
    public:
        AudioPluginInstance() = default;
        explicit AudioPluginInstance (const BusesProperties& bp) : AudioProcessor (bp) {}
        virtual void fillInPluginDescription (PluginDescription& desc) const = 0;
        [[nodiscard]] PluginDescription getPluginDescription() const
        {
            PluginDescription d;
            fillInPluginDescription (d);
            return d;
        }
    };

    class AudioPluginFormat
    {
    public:
        virtual ~AudioPluginFormat() = default;
        [[nodiscard]] virtual String getName() const = 0;
        virtual void findAllTypesForFile (OwnedArray<PluginDescription>& results, const String& fileOrIdentifier) = 0;
        [[nodiscard]] virtual bool fileMightContainThisPluginType (const String& fileOrIdentifier) = 0;
        [[nodiscard]] virtual String getNameOfPluginFromIdentifier (const String& fileOrIdentifier) = 0;
        [[nodiscard]] virtual bool pluginNeedsRescanning (const PluginDescription&) = 0;
        [[nodiscard]] virtual StringArray searchPathsForPlugins (const FileSearchPath&, bool recursive, bool allowPluginsWhichRequireAsynchronousInstantiation = false) = 0;
        [[nodiscard]] virtual bool doesPluginStillExist (const PluginDescription&) = 0;
        [[nodiscard]] virtual FileSearchPath getDefaultLocationsToSearch() = 0;
        [[nodiscard]] virtual bool canScanForPlugins() const = 0;
        [[nodiscard]] virtual bool isTrivialToScan() const { return false; }

        virtual std::unique_ptr<AudioPluginInstance> createInstanceFromDescription (const PluginDescription& desc, double sr, int blk, String& errorOut)
        {
            std::unique_ptr<AudioPluginInstance> out;
            createPluginInstance (desc, sr, blk, [&] (std::unique_ptr<AudioPluginInstance> inst, const String& err) {
                out = std::move (inst);
                errorOut = err;
            });
            return out;
        }
        using PluginCreationCallback = std::function<void (std::unique_ptr<AudioPluginInstance>, const String&)>;
        virtual void createPluginInstance (const PluginDescription& desc, double sr, int blk, PluginCreationCallback cb) = 0;
        virtual void createPluginInstanceAsync (const PluginDescription& desc, double sr, int blk, PluginCreationCallback cb)
        {
            String err;
            auto inst = createInstanceFromDescription (desc, sr, blk, err);
            auto shared = std::make_shared<std::unique_ptr<AudioPluginInstance>> (std::move (inst));
            MessageManager::callAsync ([shared, err, cb = std::move (cb)] () mutable {
                if (cb) cb (std::move (*shared), err);
            });
        }
        virtual bool requiresUnblockedMessageThreadDuringCreation (const PluginDescription&) const { return false; }
    };

    class AudioPluginFormatManager
    {
    public:
        void addFormat (std::unique_ptr<AudioPluginFormat> f) { if (f) formats.add (std::move (f)); }
        void addFormat (AudioPluginFormat* f) { if (f) formats.add (f); }
        [[nodiscard]] int getNumFormats() const noexcept { return formats.size(); }
        [[nodiscard]] AudioPluginFormat* getFormat (int i) const noexcept { return formats[i]; }
        [[nodiscard]] Array<AudioPluginFormat*> getFormats() const
        {
            Array<AudioPluginFormat*> out;
            for (auto* f : formats) out.add (f);
            return out;
        }
        static String missingFormatMessage (const String& fmt)
        {
           #if TORQ_IOS
            if (fmt.equalsIgnoreCase ("VST3") || fmt.equalsIgnoreCase ("LV2")
                || fmt.equalsIgnoreCase ("CLAP") || fmt.equalsIgnoreCase ("VST"))
                return "Desktop-only " + fmt + " plug-in (not supported on iPadOS; use AUv3 or built-in Torqwave plug-ins)";
           #endif
            return "Unknown plugin format: " + fmt;
        }
        std::unique_ptr<AudioPluginInstance> createPluginInstance (const PluginDescription& desc, double sr, int blk, String& errorOut) const
        {
            for (auto* f : formats)
                if (f->getName() == desc.pluginFormatName)
                    return f->createInstanceFromDescription (desc, sr, blk, errorOut);
            errorOut = missingFormatMessage (desc.pluginFormatName);
            return nullptr;
        }
        void createPluginInstanceAsync (const PluginDescription& desc, double sr, int blk, AudioPluginFormat::PluginCreationCallback cb) const
        {
            for (auto* f : formats)
            {
                if (f->getName() == desc.pluginFormatName)
                {
                    f->createPluginInstanceAsync (desc, sr, blk, std::move (cb));
                    return;
                }
            }
            const String err = missingFormatMessage (desc.pluginFormatName);
            MessageManager::callAsync ([err, cb = std::move (cb)] () mutable {
                if (cb) cb (nullptr, err);
            });
        }
        bool doesPluginStillExist (const PluginDescription& desc) const
        {
            for (auto* f : formats)
                if (f->getName() == desc.pluginFormatName) return f->doesPluginStillExist (desc);
            return false;
        }
    private:
        OwnedArray<AudioPluginFormat> formats;
    };

    /** Registers TorqCore's clean-room zero-SDK VST3, AU (macOS), and LV2 plugin formats. */
    void addDefaultFormatsToManager (AudioPluginFormatManager& manager);

    //==========================================================================
    // KnownPluginList & PluginDirectoryScanner
    class KnownPluginList : public ChangeBroadcaster
    {
    public:
        class CustomScanner
        {
        public:
            virtual ~CustomScanner() = default;
            virtual bool findPluginTypesFor (AudioPluginFormat& format, OwnedArray<PluginDescription>& result, const String& fileOrIdentifier) = 0;
            virtual void scanFinished() {}
            [[nodiscard]] bool shouldExit() const noexcept { return exitFlag.load(); }
            void setShouldExit (bool b) noexcept { exitFlag.store (b); }
        private:
            std::atomic<bool> exitFlag { false };
        };

        enum SortMethod { defaultOrder = 0, sortAlphabetically, sortByCategory, sortByManufacturer, sortByFormat, sortByFileSystemLocation, sortByInfoUpdateTime };

        void clear()
        {
            {
                std::lock_guard<std::recursive_mutex> sl (lock);
                types.clear();
                blacklisted.clear();
            }
            sendChangeMessage();
        }
        [[nodiscard]] Array<PluginDescription> getTypes() const
        {
            std::lock_guard<std::recursive_mutex> sl (lock);
            return types;
        }
        [[nodiscard]] int getNumTypes() const noexcept
        {
            std::lock_guard<std::recursive_mutex> sl (lock);
            return types.size();
        }
        [[nodiscard]] Optional<PluginDescription> getTypeForFile (const String& fileOrId) const
        {
            std::lock_guard<std::recursive_mutex> sl (lock);
            const String prefix = fileOrId + "|";
            for (const auto& t : types)
                if (t.fileOrIdentifier == fileOrId || t.fileOrIdentifier.startsWith (prefix))
                    return t;
            return std::nullopt;
        }
        [[nodiscard]] Optional<PluginDescription> getTypeForIdentifierString (const String& id) const
        {
            std::lock_guard<std::recursive_mutex> sl (lock);
            for (const auto& t : types) if (t.createIdentifierString() == id) return t;
            return std::nullopt;
        }
        bool addType (const PluginDescription& desc)
        {
            {
                std::lock_guard<std::recursive_mutex> sl (lock);
                for (int i = 0; i < types.size(); ++i)
                    if (types[i].isDuplicateOf (desc)) return false;
                types.add (desc);
            }
            sendChangeMessage();
            return true;
        }
        void removeType (const PluginDescription& desc)
        {
            bool removed = false;
            {
                std::lock_guard<std::recursive_mutex> sl (lock);
                for (int i = types.size() - 1; i >= 0; --i)
                    if (types[i].isDuplicateOf (desc)) { types.remove (i); removed = true; }
            }
            if (removed) sendChangeMessage();
        }
        void setCustomScanner (std::unique_ptr<CustomScanner> s)
        {
            std::lock_guard<std::recursive_mutex> sl (lock);
            customScanner = std::move (s);
        }
        [[nodiscard]] CustomScanner* getCustomScanner() const noexcept
        {
            std::lock_guard<std::recursive_mutex> sl (lock);
            return customScanner.get();
        }

        void addToBlacklist (const String& id)
        {
            bool added = false;
            {
                std::lock_guard<std::recursive_mutex> sl (lock);
                added = blacklisted.addIfNotAlreadyThere (id);
            }
            if (added) sendChangeMessage();
        }
        void removeFromBlacklist (const String& id)
        {
            bool changed = false;
            {
                std::lock_guard<std::recursive_mutex> sl (lock);
                const int prev = blacklisted.size();
                blacklisted.removeString (id);
                changed = (blacklisted.size() != prev);
            }
            if (changed) sendChangeMessage();
        }
        void clearBlacklistedFiles()
        {
            bool changed = false;
            {
                std::lock_guard<std::recursive_mutex> sl (lock);
                if (! blacklisted.isEmpty()) { blacklisted.clear(); changed = true; }
            }
            if (changed) sendChangeMessage();
        }
        [[nodiscard]] StringArray getBlacklistedFiles() const
        {
            std::lock_guard<std::recursive_mutex> sl (lock);
            return blacklisted;
        }

        bool scanAndAddFile (const String& fileOrId, bool dontRescanIfAlreadyInList, OwnedArray<PluginDescription>& typesFound, AudioPluginFormat& format)
        {
            CustomScanner* activeScanner = nullptr;
            {
                std::lock_guard<std::recursive_mutex> sl (lock);
                if (blacklisted.contains (fileOrId)) return false;
                if (dontRescanIfAlreadyInList)
                {
                    const String prefix = fileOrId + "|";
                    for (const auto& t : types)
                        if (t.fileOrIdentifier == fileOrId || t.fileOrIdentifier.startsWith (prefix))
                            return true;
                }
                activeScanner = customScanner.get();
            }

            if (activeScanner != nullptr)
            {
                if (! activeScanner->findPluginTypesFor (format, typesFound, fileOrId))
                {
                    addToBlacklist (fileOrId);
                    return false;
                }
            }
            else
            {
                format.findAllTypesForFile (typesFound, fileOrId);
                if (typesFound.isEmpty()) { addToBlacklist (fileOrId); return false; }
            }
            for (auto* d : typesFound) addType (*d);
            return ! typesFound.isEmpty();
        }

        void sort (SortMethod method, bool forwards)
        {
            std::lock_guard<std::recursive_mutex> sl (lock);
            std::vector<PluginDescription> v (types.begin(), types.end());
            std::sort (v.begin(), v.end(), [&] (const PluginDescription& a, const PluginDescription& b) {
                int c = 0;
                if (method == sortByManufacturer) c = a.manufacturerName.compareIgnoreCase (b.manufacturerName);
                else if (method == sortByCategory) c = a.category.compareIgnoreCase (b.category);
                else if (method == sortByFormat) c = a.pluginFormatName.compareIgnoreCase (b.pluginFormatName);
                if (c == 0) c = a.name.compareIgnoreCase (b.name);
                return forwards ? (c < 0) : (c > 0);
            });
            types.clear();
            for (auto& d : v) types.add (std::move (d));
        }

        [[nodiscard]] std::unique_ptr<XmlElement> createXml() const
        {
            std::lock_guard<std::recursive_mutex> sl (lock);
            auto xml = std::make_unique<XmlElement> ("KNOWNPLUGINS");
            for (const auto& t : types) xml->addChildElement (t.createXml().release());
            for (const auto& b : blacklisted)
            {
                auto* e = xml->createNewChildElement ("BLACKLISTED");
                e->setAttribute ("id", b);
            }
            return xml;
        }
        void recreateFromXml (const XmlElement& xml)
        {
            {
                std::lock_guard<std::recursive_mutex> sl (lock);
                types.clear();
                blacklisted.clear();
                for (auto* c : xml.getChildIterator())
                {
                    if (c->hasTagName ("PLUGIN"))
                    {
                        PluginDescription d;
                        if (d.loadFromXml (*c)) types.add (d);
                    }
                    else if (c->hasTagName ("BLACKLISTED"))
                    {
                        blacklisted.addIfNotAlreadyThere (c->getStringAttribute ("id"));
                    }
                }
            }
            sendChangeMessage();
        }

    private:
        mutable std::recursive_mutex lock;
        Array<PluginDescription> types;
        StringArray blacklisted;
        std::unique_ptr<CustomScanner> customScanner;
    };

    class PluginDirectoryScanner
    {
    public:
        PluginDirectoryScanner (KnownPluginList& listToAddTo, AudioPluginFormat& fmt, const FileSearchPath& dirs,
                                bool isRecursive, const File& deadMansPedal, bool = false)
            : list (listToAddTo), format (fmt), pedalFile (deadMansPedal)
        {
            filesToScan = format.searchPathsForPlugins (dirs, isRecursive, false);
        }

        [[nodiscard]] String getNextPluginFileThatWillBeScanned() const
        {
            std::lock_guard<std::mutex> sl (scanLock);
            return isPositiveAndBelow (nextIdx, filesToScan.size()) ? filesToScan[nextIdx] : String();
        }
        [[nodiscard]] float getProgress() const noexcept
        {
            std::lock_guard<std::mutex> sl (scanLock);
            return filesToScan.isEmpty() ? 1.0f : static_cast<float> (nextIdx) / static_cast<float> (filesToScan.size());
        }
        bool scanNextFile (bool dontRescanIfAlreadyInList, String& nameOfPluginBeingScanned)
        {
            String file;
            {
                std::lock_guard<std::mutex> sl (scanLock);
                if (nextIdx >= filesToScan.size()) return false;
                file = filesToScan[nextIdx++];
            }
            nameOfPluginBeingScanned = format.getNameOfPluginFromIdentifier (file);
            if (pedalFile != File()) pedalFile.replaceWithText (file);
            OwnedArray<PluginDescription> found;
            const bool ok = list.scanAndAddFile (file, dontRescanIfAlreadyInList, found, format);
            if (pedalFile != File()) pedalFile.deleteFile();
            std::lock_guard<std::mutex> sl (scanLock);
            if (! ok)
                failedFiles.add (file);
            return nextIdx < filesToScan.size();
        }
        [[nodiscard]] StringArray getFailedFiles() const
        {
            std::lock_guard<std::mutex> sl (scanLock);
            return failedFiles;
        }

    private:
        KnownPluginList& list;
        AudioPluginFormat& format;
        File pedalFile;
        mutable std::mutex scanLock;
        StringArray filesToScan;
        StringArray failedFiles;
        int nextIdx = 0;
    };

    //==========================================================================
    // AudioProcessorGraph & AudioProcessorPlayer
    class AudioProcessorGraph : public AudioProcessor
    {
    public:
        struct NodeID
        {
            uint32 uid = 0;
            constexpr NodeID() noexcept = default;
            explicit constexpr NodeID (uint32 id) noexcept : uid (id) {}
            constexpr bool operator== (const NodeID& o) const noexcept { return uid == o.uid; }
            constexpr bool operator!= (const NodeID& o) const noexcept { return uid != o.uid; }
            constexpr bool operator<  (const NodeID& o) const noexcept { return uid < o.uid; }
        };

        static constexpr int midiChannelIndex = 0x1000;

        struct NodeAndChannel
        {
            NodeID nodeID;
            int channelIndex = 0;
            [[nodiscard]] bool isMIDI() const noexcept { return channelIndex == midiChannelIndex; }
            bool operator== (const NodeAndChannel& o) const noexcept { return nodeID == o.nodeID && channelIndex == o.channelIndex; }
            bool operator!= (const NodeAndChannel& o) const noexcept { return ! (*this == o); }
        };

        struct Connection
        {
            NodeAndChannel source;
            NodeAndChannel destination;
            Connection() = default;
            Connection (NodeAndChannel s, NodeAndChannel d) noexcept : source (s), destination (d) {}
            bool operator== (const Connection& o) const noexcept { return source == o.source && destination == o.destination; }
            bool operator!= (const Connection& o) const noexcept { return ! (*this == o); }
        };

        enum class UpdateKind { sync = 0, async, none };

        class Node
        {
        public:
            using Ptr = std::shared_ptr<Node>;
            Node (NodeID id, std::unique_ptr<AudioProcessor> p) : nodeID (id), proc (std::move (p)) {}
            [[nodiscard]] AudioProcessor* getProcessor() const noexcept { return proc.get(); }
            void setBypassed (bool b) noexcept { bypassed.store (b, std::memory_order_relaxed); }
            [[nodiscard]] bool isBypassed() const noexcept { return bypassed.load (std::memory_order_relaxed); }
            const NodeID nodeID;
        private:
            std::unique_ptr<AudioProcessor> proc;
            std::atomic<bool> bypassed { false };
        };

        class AudioGraphIOProcessor final : public AudioProcessor
        {
        public:
            enum IODeviceType { audioInputNode = 0, audioOutputNode, midiInputNode, midiOutputNode };
            explicit AudioGraphIOProcessor (IODeviceType t) : type (t) {}
            [[nodiscard]] IODeviceType getType() const noexcept { return type; }
            [[nodiscard]] bool isInput() const noexcept  { return type == audioInputNode || type == midiInputNode; }
            [[nodiscard]] bool isOutput() const noexcept { return type == audioOutputNode || type == midiOutputNode; }
            const String getName() const override { return isInput() ? "Audio Input" : "Audio Output"; }
            void prepareToPlay (double, int) override {}
            void releaseResources() override {}
            void processBlock (AudioBuffer<float>&, MidiBuffer&) override {}
        private:
            IODeviceType type;
        };

        const String getName() const override { return "AudioProcessorGraph"; }

        Node::Ptr addNode (std::unique_ptr<AudioProcessor> proc, Optional<NodeID> id = {}, UpdateKind update = UpdateKind::sync)
        {
            if (! proc) return nullptr;
            const NodeID nid = id.has_value() ? *id : NodeID (nextUid++);
            if (nid.uid >= nextUid) nextUid = nid.uid + 1;
            auto node = std::make_shared<Node> (nid, std::move (proc));
            nodes.push_back (node);
            if (prepared && node->getProcessor())
                node->getProcessor()->prepareToPlay (getSampleRate(), getBlockSize());
            if (update != UpdateKind::none) rebuild();
            return node;
        }
        bool removeNode (NodeID id, UpdateKind update = UpdateKind::sync)
        {
            auto it = std::find_if (nodes.begin(), nodes.end(), [&] (const Node::Ptr& n) { return n->nodeID == id; });
            if (it == nodes.end()) return false;
            connections.erase (std::remove_if (connections.begin(), connections.end(), [&] (const Connection& c) {
                return c.source.nodeID == id || c.destination.nodeID == id;
            }), connections.end());
            nodes.erase (it);
            if (update != UpdateKind::none) rebuild();
            return true;
        }
        bool removeNode (Node* n, UpdateKind update = UpdateKind::sync) { return n && removeNode (n->nodeID, update); }
        [[nodiscard]] Node* getNodeForId (NodeID id) const noexcept
        {
            for (const auto& n : nodes) if (n->nodeID == id) return n.get();
            return nullptr;
        }
        [[nodiscard]] const std::vector<Node::Ptr>& getNodes() const noexcept { return nodes; }
        [[nodiscard]] int getNumNodes() const noexcept { return static_cast<int> (nodes.size()); }
        [[nodiscard]] Node* getNode (int i) const noexcept { return isPositiveAndBelow (i, getNumNodes()) ? nodes[static_cast<size_t> (i)].get() : nullptr; }

        bool addConnection (const Connection& c, UpdateKind update = UpdateKind::sync)
        {
            if (std::find (connections.begin(), connections.end(), c) != connections.end()) return false;
            connections.push_back (c);
            if (update != UpdateKind::none) rebuild();
            return true;
        }
        bool removeConnection (const Connection& c, UpdateKind update = UpdateKind::sync)
        {
            auto it = std::find (connections.begin(), connections.end(), c);
            if (it == connections.end()) return false;
            connections.erase (it);
            if (update != UpdateKind::none) rebuild();
            return true;
        }
        [[nodiscard]] std::vector<Connection> getConnections() const { return connections; }
        [[nodiscard]] bool isConnected (const Connection& c) const noexcept
        {
            return std::find (connections.begin(), connections.end(), c) != connections.end();
        }
        [[nodiscard]] bool isConnected (NodeID src, NodeID dst) const noexcept
        {
            for (const auto& c : connections) if (c.source.nodeID == src && c.destination.nodeID == dst) return true;
            return false;
        }
        void clear (UpdateKind update = UpdateKind::sync) { connections.clear(); nodes.clear(); if (update != UpdateKind::none) rebuild(); }

        void rebuild()
        {
            // Kahn topological sort over current nodes & connections
            const size_t N = nodes.size();
            std::vector<int> indeg (N, 0);
            std::vector<std::vector<size_t>> adj (N);
            auto idxOf = [&] (NodeID id) -> int {
                for (size_t i = 0; i < N; ++i) if (nodes[i]->nodeID == id) return static_cast<int> (i);
                return -1;
            };
            for (const auto& c : connections)
            {
                const int u = idxOf (c.source.nodeID), v = idxOf (c.destination.nodeID);
                if (u >= 0 && v >= 0 && u != v) { adj[static_cast<size_t> (u)].push_back (static_cast<size_t> (v)); ++indeg[static_cast<size_t> (v)]; }
            }
            std::vector<size_t> q;
            for (size_t i = 0; i < N; ++i) if (indeg[i] == 0) q.push_back (i);
            std::vector<size_t> order;
            for (size_t h = 0; h < q.size(); ++h)
            {
                const size_t u = q[h];
                order.push_back (u);
                for (size_t v : adj[u]) if (--indeg[v] == 0) q.push_back (v);
            }
            for (size_t i = 0; i < N; ++i)
                if (std::find (order.begin(), order.end(), i) == order.end()) order.push_back (i);

            std::vector<int> nodeLat (N, 0);
            int totalOutLat = 0;
            {
                std::lock_guard<std::mutex> l (schedMu);
                schedule.clear();
                for (size_t idx : order)
                {
                    Step s;
                    s.nodeIndex = idx;
                    int maxInLat = 0;
                    for (const auto& c : connections)
                        if (c.destination.nodeID == nodes[idx]->nodeID)
                        {
                            s.incoming.push_back (c);
                            if (! c.source.isMIDI())
                            {
                                const int srcIdx = idxOf (c.source.nodeID);
                                if (srcIdx >= 0) maxInLat = jmax (maxInLat, nodeLat[static_cast<size_t> (srcIdx)]);
                            }
                        }
                    auto* proc = nodes[idx]->getProcessor();
                    const int ownLat = (proc && ! nodes[idx]->isBypassed()) ? jmax (0, proc->getLatencySamples()) : 0;
                    nodeLat[idx] = maxInLat + ownLat;
                    if (auto* io = dynamic_cast<AudioGraphIOProcessor*> (proc); io && io->getType() == AudioGraphIOProcessor::audioOutputNode)
                        totalOutLat = jmax (totalOutLat, nodeLat[idx]);
                    schedule.push_back (std::move (s));
                }
                nodeAudio.resize (N);
                nodeMidi.resize (N);
            }
            if (totalOutLat != getLatencySamples())
                setLatencySamples (totalOutLat);
        }

        void prepareToPlay (double sr, int blk) override
        {
            setRateAndBufferSizeDetails (sr, blk);
            prepared = true;
            for (auto& n : nodes)
                if (n->getProcessor())
                {
                    n->getProcessor()->setPlayHead (getPlayHead());
                    n->getProcessor()->prepareToPlay (sr, blk);
                }
            rebuild();
        }
        void releaseResources() override
        {
            prepared = false;
            for (auto& n : nodes) if (n->getProcessor()) n->getProcessor()->releaseResources();
        }
        void processBlock (AudioBuffer<float>& audio, MidiBuffer& midi) override
        {
            std::lock_guard<std::mutex> l (schedMu);
            const int numSamples = audio.getNumSamples();
            if (nodes.empty() || numSamples <= 0) return;
            if (nodeAudio.size() != nodes.size()) { nodeAudio.resize (nodes.size()); nodeMidi.resize (nodes.size()); }

            auto idxOf = [&] (NodeID id) -> int {
                for (size_t i = 0; i < nodes.size(); ++i) if (nodes[i]->nodeID == id) return static_cast<int> (i);
                return -1;
            };

            AudioBuffer<float> outputAccum (audio.getNumChannels(), numSamples);
            outputAccum.clear();
            MidiBuffer outMidi;
            bool hadAudioOut = false;

            for (const auto& step : schedule)
            {
                if (step.nodeIndex >= nodes.size()) continue;
                auto& node = nodes[step.nodeIndex];
                auto* proc = node->getProcessor();
                if (! proc) continue;

                const int chs = jmax (1, audio.getNumChannels(), proc->getTotalNumInputChannels(), proc->getTotalNumOutputChannels());
                auto& buf = nodeAudio[step.nodeIndex];
                if (buf.getNumChannels() < chs || buf.getNumSamples() < numSamples) buf.setSize (chs, numSamples, false, false, true);
                buf.clear();
                auto& nm = nodeMidi[step.nodeIndex];
                nm.clear();

                if (auto* io = dynamic_cast<AudioGraphIOProcessor*> (proc))
                {
                    if (io->getType() == AudioGraphIOProcessor::audioInputNode)
                    {
                        for (int c = 0; c < jmin (chs, audio.getNumChannels()); ++c)
                            buf.copyFrom (c, 0, audio, c, 0, numSamples);
                    }
                    else if (io->getType() == AudioGraphIOProcessor::midiInputNode)
                    {
                        nm.addEvents (midi, 0, numSamples, 0);
                    }
                    else if (io->getType() == AudioGraphIOProcessor::audioOutputNode)
                    {
                        hadAudioOut = true;
                        for (const auto& c : step.incoming)
                        {
                            if (c.source.isMIDI()) continue;
                            const int si = idxOf (c.source.nodeID);
                            if (si >= 0 && c.source.channelIndex < nodeAudio[static_cast<size_t> (si)].getNumChannels()
                                && c.destination.channelIndex < outputAccum.getNumChannels())
                                outputAccum.addFrom (c.destination.channelIndex, 0, nodeAudio[static_cast<size_t> (si)], c.source.channelIndex, 0, numSamples);
                        }
                    }
                    else if (io->getType() == AudioGraphIOProcessor::midiOutputNode)
                    {
                        for (const auto& c : step.incoming)
                            if (c.source.isMIDI())
                                if (const int si = idxOf (c.source.nodeID); si >= 0)
                                    outMidi.addEvents (nodeMidi[static_cast<size_t> (si)], 0, numSamples, 0);
                    }
                    continue;
                }

                for (const auto& c : step.incoming)
                {
                    const int si = idxOf (c.source.nodeID);
                    if (si < 0) continue;
                    if (c.source.isMIDI())
                        nm.addEvents (nodeMidi[static_cast<size_t> (si)], 0, numSamples, 0);
                    else if (c.source.channelIndex < nodeAudio[static_cast<size_t> (si)].getNumChannels()
                             && c.destination.channelIndex < buf.getNumChannels())
                        buf.addFrom (c.destination.channelIndex, 0, nodeAudio[static_cast<size_t> (si)], c.source.channelIndex, 0, numSamples);
                }

                proc->setPlayHead (getPlayHead());
                AudioBuffer<float> view (buf.getArrayOfWritePointers(), chs, numSamples);
                if (node->isBypassed()) proc->processBlockBypassed (view, nm);
                else proc->processBlock (view, nm);
            }

            if (hadAudioOut)
                for (int c = 0; c < audio.getNumChannels(); ++c)
                    audio.copyFrom (c, 0, outputAccum, c, 0, numSamples);
            if (! outMidi.isEmpty()) { midi.clear(); midi.addEvents (outMidi, 0, numSamples, 0); }
        }

    private:
        struct Step { size_t nodeIndex = 0; std::vector<Connection> incoming; };
        uint32 nextUid = 1;
        bool prepared = false;
        std::vector<Node::Ptr> nodes;
        std::vector<Connection> connections;
        std::mutex schedMu;
        std::vector<Step> schedule;
        std::vector<AudioBuffer<float>> nodeAudio;
        std::vector<MidiBuffer> nodeMidi;
    };

    class AudioProcessorPlayer final : public AudioIODeviceCallback, public MidiInputCallback
    {
    public:
        void setProcessor (AudioProcessor* p)
        {
            if (proc == p) return;
            if (proc && sr > 0.0) proc->releaseResources();
            proc = p;
            if (proc && sr > 0.0) proc->prepareToPlay (sr, blk);
        }
        [[nodiscard]] AudioProcessor* getCurrentProcessor() const noexcept { return proc; }
        void audioDeviceAboutToStart (AudioIODevice* d) override
        {
            sr = d ? d->getCurrentSampleRate() : 48000.0;
            blk = d ? d->getCurrentBufferSizeSamples() : 512;
            midiCollector.reset (sr);
            if (proc) proc->prepareToPlay (sr, blk);
        }
        void audioDeviceStopped() override { if (proc) proc->releaseResources(); }
        void audioDeviceIOCallbackWithContext (const float* const* in, int inCh, float* const* out, int outCh, int n, const AudioIODeviceCallbackContext&) override
        {
            if (! proc || n <= 0) return;
            const int chs = jmax (inCh, outCh, 1);
            AudioBuffer<float> buf (chs, n);
            buf.clear();
            for (int c = 0; c < inCh; ++c) if (in && in[c]) buf.copyFrom (c, 0, in[c], n);
            MidiBuffer mb;
            midiCollector.removeNextBlockOfMessages (mb, n);
            proc->processBlock (buf, mb);
            for (int c = 0; c < outCh; ++c) if (out && out[c]) std::memcpy (out[c], buf.getReadPointer (c), static_cast<size_t> (n) * sizeof (float));
        }
        void handleIncomingMidiMessage (MidiInput*, const MidiMessage& m) override { midiCollector.addMessageToQueue (m); }
    private:
        AudioProcessor* proc = nullptr;
        double sr = 0.0;
        int blk = 512;
        MidiMessageCollector midiCollector;
    };
}
