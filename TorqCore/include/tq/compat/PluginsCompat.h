#pragma once

#include "tq/compat/AudioCompat.h"
#include "tq/AudioGraph.h"

#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace tq
{
    //==========================================================================
    /** Clean-room PluginDescription (XML-serializable, compatible with Torqwave session XML). */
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

        [[nodiscard]] std::unique_ptr<XmlElement> createXml() const
        {
            auto xml = std::make_unique<XmlElement> ("PLUGIN");
            xml->setAttribute ("name", name.toStdString());
            xml->setAttribute ("format", pluginFormatName.toStdString());
            xml->setAttribute ("category", category.toStdString());
            xml->setAttribute ("manufacturer", manufacturerName.toStdString());
            xml->setAttribute ("version", version.toStdString());
            xml->setAttribute ("file", fileOrIdentifier.toStdString());
            xml->setAttribute ("uid", String::toHexString (uniqueId).toStdString());
            xml->setAttribute ("isInstrument", isInstrument);
            xml->setAttribute ("numInputs", numInputChannels);
            xml->setAttribute ("numOutputs", numOutputChannels);
            return xml;
        }

        bool loadFromXml (const XmlElement& xml)
        {
            if (xml.getTagName() != "PLUGIN") return false;
            name             = String (xml.getStringAttribute ("name"));
            pluginFormatName = String (xml.getStringAttribute ("format"));
            category         = String (xml.getStringAttribute ("category"));
            manufacturerName = String (xml.getStringAttribute ("manufacturer"));
            version          = String (xml.getStringAttribute ("version"));
            fileOrIdentifier = String (xml.getStringAttribute ("file"));
            uniqueId         = String (xml.getStringAttribute ("uid")).getHexValue32();
            isInstrument     = xml.getBoolAttribute ("isInstrument", false);
            numInputChannels = xml.getIntAttribute ("numInputs", 0);
            numOutputChannels = xml.getIntAttribute ("numOutputs", 0);
            return name.isNotEmpty() || fileOrIdentifier.isNotEmpty();
        }
    };

    //==========================================================================
    /** Clean-room AudioParameterFloat / Int / Bool / Choice hierarchy. */
    class RangedAudioParameter : public AudioParameter
    {
    public:
        RangedAudioParameter (std::string pid, std::string pname, NormalisableRange<float> r, float defPlain)
            : AudioParameter (std::move (pid), std::move (pname), 0.0f, 1.0f, r.convertTo0to1 (defPlain)), range (r) {}

        [[nodiscard]] const NormalisableRange<float>& getNormalisableRange() const noexcept { return range; }
        [[nodiscard]] float convertTo0to1 (float plain) const noexcept   { return range.convertTo0to1 (plain); }
        [[nodiscard]] float convertFrom0to1 (float norm) const noexcept  { return range.convertFrom0to1 (norm); }
        void setValueNotifyingHost (float newNorm) noexcept              { setValue (newNorm); }

    protected:
        NormalisableRange<float> range;
    };

    class AudioParameterFloat : public RangedAudioParameter
    {
    public:
        AudioParameterFloat (const String& pid, const String& pname, NormalisableRange<float> r, float defVal)
            : RangedAudioParameter (pid.toStdString(), pname.toStdString(), r, defVal) {}
        AudioParameterFloat (const String& pid, const String& pname, float minV, float maxV, float defVal)
            : RangedAudioParameter (pid.toStdString(), pname.toStdString(), NormalisableRange<float> (minV, maxV), defVal) {}

        [[nodiscard]] float get() const noexcept { return convertFrom0to1 (getValue()); }
        operator float() const noexcept          { return get(); }
        AudioParameterFloat& operator= (float plain) noexcept { setValueNotifyingHost (convertTo0to1 (plain)); return *this; }
    };

    class AudioParameterInt : public RangedAudioParameter
    {
    public:
        AudioParameterInt (const String& pid, const String& pname, int minV, int maxV, int defVal)
            : RangedAudioParameter (pid.toStdString(), pname.toStdString(),
                                    NormalisableRange<float> (static_cast<float> (minV), static_cast<float> (maxV), 1.0f),
                                    static_cast<float> (defVal)) {}

        [[nodiscard]] int get() const noexcept { return roundToInt (convertFrom0to1 (getValue())); }
        operator int() const noexcept          { return get(); }
    };

    class AudioParameterBool : public RangedAudioParameter
    {
    public:
        AudioParameterBool (const String& pid, const String& pname, bool defVal)
            : RangedAudioParameter (pid.toStdString(), pname.toStdString(),
                                    NormalisableRange<float> (0.0f, 1.0f, 1.0f), defVal ? 1.0f : 0.0f) {}

        [[nodiscard]] bool get() const noexcept { return getValue() >= 0.5f; }
        operator bool() const noexcept          { return get(); }
        AudioParameterBool& operator= (bool b) noexcept { setValueNotifyingHost (b ? 1.0f : 0.0f); return *this; }
    };

    class AudioParameterChoice : public RangedAudioParameter
    {
    public:
        AudioParameterChoice (const String& pid, const String& pname, const StringArray& c, int defIdx)
            : RangedAudioParameter (pid.toStdString(), pname.toStdString(),
                                    NormalisableRange<float> (0.0f, static_cast<float> (jmax (1, c.size() - 1)), 1.0f),
                                    static_cast<float> (defIdx)),
              choices (c) {}

        [[nodiscard]] int getIndex() const noexcept { return jlimit (0, jmax (0, choices.size() - 1), roundToInt (convertFrom0to1 (getValue()))); }
        [[nodiscard]] String getCurrentChoiceName() const { return choices[getIndex()]; }
        const StringArray choices;
    };

    //==========================================================================
    /** Clean-room AudioPluginFormatManager backed by TorqCore's zero-SDK AU/VST3/LV2 hosts. */
    class AudioPluginFormatManager
    {
    public:
        void registerBuiltInFormats() { formatsRegistered = true; }

        [[nodiscard]] std::unique_ptr<AudioProcessor> createPluginInstance (const PluginDescription& desc,
                                                                            double sampleRate,
                                                                            int blockSize,
                                                                            String& errorMessage) const
        {
            std::string err;
            if (desc.pluginFormatName == "VST3")
            {
                const auto found = scanVst3Bundle (std::filesystem::path (desc.fileOrIdentifier.toStdString()), &err);
                for (const auto& info : found)
                {
                    if (desc.name.isEmpty() || info.name == desc.name.toStdString() || found.size() == 1)
                    {
                        auto inst = instantiateVst3Plugin (info, sampleRate, blockSize, &err);
                        if (! inst) errorMessage = String (err);
                        return inst;
                    }
                }
            }
            else if (desc.pluginFormatName == "VST2")
            {
                Vst2PluginInfo info;
                info.binaryPath = std::filesystem::path (desc.fileOrIdentifier.toStdString());
                info.name = desc.name.toStdString();
                info.uniqueId = desc.uniqueId;
                info.isInstrument = desc.isInstrument;
                auto inst = instantiateVst2Plugin (info, sampleRate, blockSize, &err);
                if (! inst) errorMessage = String (err);
                return inst;
            }
            else if (desc.pluginFormatName == "LV2")
            {
                const auto found = scanLv2Bundle (std::filesystem::path (desc.fileOrIdentifier.toStdString()), &err);
                for (const auto& info : found)
                {
                    if (desc.name.isEmpty() || info.name == desc.name.toStdString() || info.uri == desc.fileOrIdentifier.toStdString() || found.size() == 1)
                    {
                        auto inst = instantiateLv2Plugin (info, sampleRate, &err);
                        if (! inst) errorMessage = String (err);
                        return inst;
                    }
                }
            }
           #if TQ_MAC
            else if (desc.pluginFormatName == "AudioUnit")
            {
                for (const auto& au : enumerateAudioUnits())
                {
                    if (au.name == desc.name.toStdString())
                    {
                        auto inst = instantiateAudioUnit (au, sampleRate, blockSize, &err);
                        if (! inst) errorMessage = String (err);
                        return inst;
                    }
                }
            }
           #endif
            errorMessage = err.empty() ? String ("Plugin format or bundle not found: " + desc.name.toStdString()) : String (err);
            return nullptr;
        }

    private:
        bool formatsRegistered = false;
    };
}
