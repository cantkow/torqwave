#include "DawProjectExport.h"

#include "AudioFileIO.h"
#include "BuiltInEffects.h"
#include "CreativeEffects.h"
#include "Equalizer.h"
#include "PluginImportHelper.h"
#include "TrackColours.h"

#include <tq/Deflate.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iomanip>
#include <map>
#include <set>
#include <sstream>

namespace DawProjectExport
{
namespace
{
    torq::String formatDouble (double v)
    {
        if (! std::isfinite (v))
            return "0";
        if (std::abs (v) < 1e-12)
            return "0";
        std::ostringstream oss;
        oss << std::setprecision (9) << v;
        return torq::String (oss.str());
    }

    torq::String colourToHex (torq::Colour c)
    {
        char buf[16] {};
        std::snprintf (buf, sizeof (buf), "#%02x%02x%02x",
                       static_cast<unsigned int> (c.getRed()),
                       static_cast<unsigned int> (c.getGreen()),
                       static_cast<unsigned int> (c.getBlue()));
        return torq::String (buf);
    }

    double dbToLinear (float db) noexcept
    {
        if (! std::isfinite (db) || db <= -96.0f)
            return 0.0;
        return std::pow (10.0, static_cast<double> (db) / 20.0);
    }

    const char* eqBandTypeName (Equalizer::BandType t) noexcept
    {
        switch (t)
        {
            case Equalizer::BandType::peak:      return "bell";
            case Equalizer::BandType::lowShelf:  return "lowShelf";
            case Equalizer::BandType::highShelf: return "highShelf";
            case Equalizer::BandType::highPass:  return "highPass";
            case Equalizer::BandType::lowPass:   return "lowPass";
        }
        return "bell";
    }

    std::vector<uint8_t> decodeSlotState (const torq::XmlElement& slotEl)
    {
        auto* stateEl = slotEl.getChildByName ("STATE");
        if (stateEl == nullptr)
            return {};
        torq::MemoryBlock mb;
        if (! mb.fromBase64Encoding (stateEl->getAllSubText().trim()) || mb.getSize() == 0)
            return {};
        const auto* ptr = static_cast<const uint8_t*> (mb.getData());
        return std::vector<uint8_t> (ptr, ptr + mb.getSize());
    }

    torq::String sanitizeZipFileName (const torq::String& rawName, const torq::String& fallbackExt)
    {
        auto clean = torq::File::createLegalFileName (rawName.trim());
        clean = clean.replaceCharacter ('\\', '_').replaceCharacter ('/', '_');
        if (clean.isEmpty())
            clean = "clip" + fallbackExt;
        return clean;
    }

    void addRealParam (torq::XmlElement& parent,
                       const char* tagName,
                       const torq::String& id,
                       const char* unit,
                       double value,
                       std::optional<double> minVal = std::nullopt,
                       std::optional<double> maxVal = std::nullopt)
    {
        auto* el = parent.createNewChildElement (tagName);
        if (id.isNotEmpty())
            el->setAttribute ("id", id);
        if (minVal.has_value())
            el->setAttribute ("min", formatDouble (*minVal));
        if (maxVal.has_value())
            el->setAttribute ("max", formatDouble (*maxVal));
        el->setAttribute ("unit", unit);
        el->setAttribute ("value", formatDouble (value));
    }

    void addBoolParam (torq::XmlElement& parent,
                       const char* tagName,
                       const torq::String& id,
                       bool value)
    {
        auto* el = parent.createNewChildElement (tagName);
        if (id.isNotEmpty())
            el->setAttribute ("id", id);
        el->setAttribute ("value", value ? "true" : "false");
    }

    struct ExportContext
    {
        const SessionState& state;
        const TrackEffectsProvider& trackEffects;
        torq::AudioFormatManager& formats;
        const Options& options;
        const Metronome::TempoMap& tempoMap;
        tq::ZipArchive::Builder& zip;
        Report& report;

        int nextXmlId = 1;
        int nextPluginFile = 1;

        std::map<torq::uint32, torq::String> trackXmlId;
        std::map<torq::uint32, torq::String> channelXmlId;
        std::map<torq::uint32, torq::String> volumeParamXmlId;
        std::map<torq::uint32, torq::String> panParamXmlId;
        torq::String masterChannelXmlId;

        // Deduplicated embedded audio files: key -> archive path ("audio/...")
        std::map<torq::String, torq::String> embeddedAudioByKey;
        std::set<torq::String> usedAudioZipPaths;

        torq::String makeId (const char* prefix)
        {
            return torq::String (prefix) + "_" + torq::String (nextXmlId++);
        }

        torq::String ensureAudioAsset (const SessionClip& clip, bool& isExternalOut)
        {
            isExternalOut = false;

            const auto sourceKey = clip.source != torq::File()
                                     ? ("file:" + clip.source.getFullPathName())
                                     : ("clip:" + torq::String (clip.id));

            if (const auto it = embeddedAudioByKey.find (sourceKey); it != embeddedAudioByKey.end())
            {
                isExternalOut = ! options.embedAudio;
                return it->second;
            }

            if (! options.embedAudio && clip.source.existsAsFile())
            {
                isExternalOut = true;
                embeddedAudioByKey[sourceKey] = clip.source.getFullPathName();
                return clip.source.getFullPathName();
            }

            // Embed bytes into ZIP under audio/
            std::vector<uint8_t> fileBytes;
            torq::String baseFileName;

            if (clip.source.existsAsFile())
            {
                torq::MemoryBlock mb;
                if (clip.source.loadFileAsData (mb) && mb.getSize() > 0)
                {
                    const auto* ptr = static_cast<const uint8_t*> (mb.getData());
                    fileBytes.assign (ptr, ptr + mb.getSize());
                    baseFileName = sanitizeZipFileName (clip.source.getFileName(), ".wav");
                }
            }

            // Fallback: encode in-memory AudioDocument::Snapshot as 24-bit WAV
            if (fileBytes.empty() && clip.audio != nullptr && clip.audio->getNumFrames() > 0)
            {
                const auto tempFile = torq::File::createTempFile (".wav");
                const auto err = AudioFileIO::save (*clip.audio, state.sampleRate, tempFile, 24, formats);
                if (err.isEmpty() && tempFile.existsAsFile())
                {
                    torq::MemoryBlock mb;
                    if (tempFile.loadFileAsData (mb) && mb.getSize() > 0)
                    {
                        const auto* ptr = static_cast<const uint8_t*> (mb.getData());
                        fileBytes.assign (ptr, ptr + mb.getSize());
                        const auto stem = clip.name.isNotEmpty() ? clip.name : ("clip_" + torq::String (clip.id));
                        baseFileName = sanitizeZipFileName (stem + ".wav", ".wav");
                    }
                }
                tempFile.deleteFile();
            }

            if (fileBytes.empty())
                return {};

            // Ensure unique path inside audio/
            torq::String zipPath = "audio/" + baseFileName;
            if (usedAudioZipPaths.count (zipPath.toLowerCase()) > 0)
            {
                const auto stem = torq::File (baseFileName).getFileNameWithoutExtension();
                const auto ext = torq::File (baseFileName).getFileExtension();
                int suffix = 2;
                while (usedAudioZipPaths.count (zipPath.toLowerCase()) > 0)
                    zipPath = "audio/" + stem + "_" + torq::String (suffix++) + ext;
            }
            usedAudioZipPaths.insert (zipPath.toLowerCase());
            zip.addEntry (zipPath.toStdString(), fileBytes, false); // store uncompressed audio
            embeddedAudioByKey[sourceKey] = zipPath;
            ++report.audioFilesEmbedded;
            return zipPath;
        }

        void exportDevicesForTrack (torq::uint32 trackId, torq::XmlElement& channelEl)
        {
            if (! trackEffects)
                return;
            auto effectsXml = trackEffects (trackId);
            if (effectsXml == nullptr || effectsXml->getNumChildElements() == 0)
                return;

            auto* devicesEl = channelEl.createNewChildElement ("Devices");
            int count = 0;

            for (auto* slotEl : effectsXml->getChildIterator())
            {
                if (slotEl->getTagName() != "SLOT")
                    continue;
                auto* pluginEl = slotEl->getChildByName ("PLUGIN");
                if (pluginEl == nullptr)
                    continue;

                torq::PluginDescription desc;
                if (! desc.loadFromXml (*pluginEl))
                    continue;

                const bool bypassed = slotEl->getBoolAttribute ("bypassed", false);
                const auto rawState = decodeSlotState (*slotEl);
                const char* roleStr = desc.isInstrument ? "instrument" : "audioFX";

                if (desc.pluginFormatName == BuiltInEffects::formatName)
                {
                    if (desc.fileOrIdentifier == BuiltInEffects::parametricEqId)
                    {
                        BuiltInEffects::ParametricEqProcessor eq;
                        if (! rawState.empty())
                            eq.setStateInformation (rawState.data(), static_cast<int> (rawState.size()));

                        auto* eqEl = devicesEl->createNewChildElement ("Equalizer");
                        eqEl->setAttribute ("id", makeId ("id_dev"));
                        eqEl->setAttribute ("name", desc.name);
                        eqEl->setAttribute ("deviceName", desc.name);
                        eqEl->setAttribute ("deviceRole", "audioFX");
                        eqEl->setAttribute ("deviceVendor", "Torqwave");
                        eqEl->setAttribute ("loaded", "true");
                        addBoolParam (*eqEl, "Enabled", makeId ("id_en"), ! bypassed);

                        const auto bands = eq.getBands();
                        for (const auto& [on, band] : bands)
                        {
                            auto* bandEl = eqEl->createNewChildElement ("Band");
                            bandEl->setAttribute ("type", eqBandTypeName (band.type));
                            addRealParam (*bandEl, "Freq", {}, "hertz", band.frequency, 20.0, 20000.0);
                            addRealParam (*bandEl, "Gain", {}, "decibel", band.gainDb, -24.0, 24.0);
                            addRealParam (*bandEl, "Q", {}, "linear", band.q, 0.1, 20.0);
                            addBoolParam (*bandEl, "Enabled", {}, on);
                        }
                        ++count;
                        ++report.builtInDevicesExported;
                        continue;
                    }

                    if (desc.fileOrIdentifier == BuiltInEffects::compressorId)
                    {
                        BuiltInEffects::CompressorProcessor comp;
                        if (! rawState.empty())
                            comp.setStateInformation (rawState.data(), static_cast<int> (rawState.size()));
                        const auto s = comp.getSettings();

                        auto* cEl = devicesEl->createNewChildElement ("Compressor");
                        cEl->setAttribute ("id", makeId ("id_dev"));
                        cEl->setAttribute ("name", desc.name);
                        cEl->setAttribute ("deviceName", desc.name);
                        cEl->setAttribute ("deviceRole", "audioFX");
                        cEl->setAttribute ("deviceVendor", "Torqwave");
                        cEl->setAttribute ("loaded", "true");
                        addBoolParam (*cEl, "Enabled", makeId ("id_en"), ! bypassed);
                        // XSD order: Attack, AutoMakeup, InputGain, OutputGain, Ratio, Release, Threshold
                        addRealParam (*cEl, "Attack", {}, "seconds", s.attackMs * 0.001, 0.00001, 1.0);
                        addBoolParam (*cEl, "AutoMakeup", {}, false);
                        addRealParam (*cEl, "OutputGain", {}, "decibel", s.makeupDb, -48.0, 48.0);
                        addRealParam (*cEl, "Ratio", {}, "linear", s.ratio, 1.0, 100.0);
                        addRealParam (*cEl, "Release", {}, "seconds", s.releaseMs * 0.001, 0.001, 5.0);
                        addRealParam (*cEl, "Threshold", {}, "decibel", s.thresholdDb, -80.0, 0.0);
                        ++count;
                        ++report.builtInDevicesExported;
                        continue;
                    }

                    if (desc.fileOrIdentifier == BuiltInEffects::limiterId)
                    {
                        BuiltInEffects::LimiterProcessor lim;
                        if (! rawState.empty())
                            lim.setStateInformation (rawState.data(), static_cast<int> (rawState.size()));
                        const auto s = lim.getSettings();

                        auto* lEl = devicesEl->createNewChildElement ("Limiter");
                        lEl->setAttribute ("id", makeId ("id_dev"));
                        lEl->setAttribute ("name", desc.name);
                        lEl->setAttribute ("deviceName", desc.name);
                        lEl->setAttribute ("deviceRole", "audioFX");
                        lEl->setAttribute ("deviceVendor", "Torqwave");
                        lEl->setAttribute ("loaded", "true");
                        addBoolParam (*lEl, "Enabled", makeId ("id_en"), ! bypassed);
                        // XSD order: Attack, InputGain, OutputGain, Release, Threshold
                        addRealParam (*lEl, "InputGain", {}, "decibel", s.inputGainDb, -48.0, 48.0);
                        addRealParam (*lEl, "Release", {}, "seconds", s.releaseMs * 0.001, 0.001, 5.0);
                        addRealParam (*lEl, "Threshold", {}, "decibel", s.ceilingDb, -48.0, 0.0);
                        ++count;
                        ++report.builtInDevicesExported;
                        continue;
                    }

                    if (desc.fileOrIdentifier == BuiltInEffects::noiseGateId)
                    {
                        BuiltInEffects::NoiseGateProcessor gate;
                        if (! rawState.empty())
                            gate.setStateInformation (rawState.data(), static_cast<int> (rawState.size()));

                        auto* gEl = devicesEl->createNewChildElement ("NoiseGate");
                        gEl->setAttribute ("id", makeId ("id_dev"));
                        gEl->setAttribute ("name", desc.name);
                        gEl->setAttribute ("deviceName", desc.name);
                        gEl->setAttribute ("deviceRole", "audioFX");
                        gEl->setAttribute ("deviceVendor", "Torqwave");
                        gEl->setAttribute ("loaded", "true");
                        addBoolParam (*gEl, "Enabled", makeId ("id_en"), ! bypassed);
                        // XSD order: Attack, Range, Ratio, Release, Threshold
                        auto getGateFloat = [&] (const char* pid, float fallback) -> float
                        {
                            for (auto* p : gate.getParameters())
                                if (auto* f = dynamic_cast<torq::AudioParameterFloat*> (p); f != nullptr && f->paramID == pid)
                                    return f->get();
                            return fallback;
                        };
                        addRealParam (*gEl, "Attack", {}, "seconds", getGateFloat ("attackMs", 2.0f) * 0.001, 0.0001, 0.2);
                        addRealParam (*gEl, "Range", {}, "decibel", getGateFloat ("rangeDb", -60.0f), -80.0, 0.0);
                        addRealParam (*gEl, "Release", {}, "seconds", getGateFloat ("releaseMs", 150.0f) * 0.001, 0.005, 3.0);
                        addRealParam (*gEl, "Threshold", {}, "decibel", getGateFloat ("thresholdDb", -36.0f), -80.0, 0.0);
                        ++count;
                        ++report.builtInDevicesExported;
                        continue;
                    }

                    // Other Torqwave built-in instruments/effects -> BuiltinDevice
                    auto* bEl = devicesEl->createNewChildElement ("BuiltinDevice");
                    bEl->setAttribute ("id", makeId ("id_dev"));
                    bEl->setAttribute ("name", desc.name);
                    bEl->setAttribute ("deviceID", desc.fileOrIdentifier);
                    bEl->setAttribute ("deviceName", desc.name);
                    bEl->setAttribute ("deviceRole", roleStr);
                    bEl->setAttribute ("deviceVendor", "Torqwave");
                    bEl->setAttribute ("loaded", "true");
                    addBoolParam (*bEl, "Enabled", makeId ("id_en"), ! bypassed);
                    ++count;
                    continue;
                }

                // Third-party VST3, VST2, CLAP, AU plug-ins
                const auto fmt = PluginImportHelper::formatFromTorqName (desc.pluginFormatName);
                const char* tagName = nullptr;
                const char* stateExt = nullptr;
                std::vector<uint8_t> packedState;
                const auto devId = PluginImportHelper::deviceIdForExport (desc, rawState);

                switch (fmt)
                {
                    case PluginImportHelper::PluginFormat::vst3:
                        tagName = "Vst3Plugin";
                        stateExt = ".vstpreset";
                        packedState = PluginImportHelper::packVst3Preset (devId, rawState);
                        break;
                    case PluginImportHelper::PluginFormat::vst2:
                        tagName = "Vst2Plugin";
                        stateExt = ".fxb";
                        packedState = PluginImportHelper::packVst2FxbOrFxp (desc, rawState);
                        break;
                    case PluginImportHelper::PluginFormat::clap:
                        tagName = "ClapPlugin";
                        stateExt = ".clap-preset";
                        packedState = rawState;
                        break;
                    case PluginImportHelper::PluginFormat::au:
                        tagName = "AuPlugin";
                        stateExt = ".aupreset";
                        packedState = rawState;
                        break;
                    case PluginImportHelper::PluginFormat::unknown:
                        break;
                }

                if (tagName == nullptr)
                    continue;

                auto* pEl = devicesEl->createNewChildElement (tagName);
                pEl->setAttribute ("id", makeId ("id_dev"));
                pEl->setAttribute ("name", desc.name);
                if (devId.isNotEmpty())
                    pEl->setAttribute ("deviceID", devId);
                pEl->setAttribute ("deviceName", desc.name);
                pEl->setAttribute ("deviceRole", roleStr);
                if (desc.manufacturerName.isNotEmpty())
                    pEl->setAttribute ("deviceVendor", desc.manufacturerName);
                if (desc.version.isNotEmpty())
                    pEl->setAttribute ("pluginVersion", desc.version);
                pEl->setAttribute ("loaded", "true");
                addBoolParam (*pEl, "Enabled", makeId ("id_en"), ! bypassed);

                if (! packedState.empty())
                {
                    const torq::String stateZipPath = "plugins/preset_" + torq::String (nextPluginFile++) + stateExt;
                    zip.addEntry (stateZipPath.toStdString(), packedState, true);
                    auto* stEl = pEl->createNewChildElement ("State");
                    stEl->setAttribute ("path", stateZipPath);
                    stEl->setAttribute ("external", "false");
                }
                ++count;
                ++report.pluginsExported;
            }

            if (count == 0)
                channelEl.removeChildElement (devicesEl, true);
        }

        void writeTrackElement (const SessionTrack& tr, int trackIndex, torq::XmlElement& parentEl)
        {
            auto* trEl = parentEl.createNewChildElement ("Track");
            trEl->setAttribute ("id", trackXmlId[tr.id]);
            trEl->setAttribute ("name", tr.name.isNotEmpty() ? tr.name : "Track");
            trEl->setAttribute ("color", colourToHex (TrackColours::of (tr, trackIndex)));
            if (tr.note.isNotEmpty())
                trEl->setAttribute ("comment", tr.note);

            if (tr.isFolder)
                trEl->setAttribute ("contentType", "tracks");
            else if (tr.isInstrument || tr.isPattern)
                trEl->setAttribute ("contentType", "notes");
            else if (! tr.isVca)
                trEl->setAttribute ("contentType", "audio");

            trEl->setAttribute ("loaded", "true");

            // <Channel>
            auto* chEl = trEl->createNewChildElement ("Channel");
            chEl->setAttribute ("id", channelXmlId[tr.id]);
            chEl->setAttribute ("name", tr.name.isNotEmpty() ? tr.name : "Channel");
            const int chCount = tr.isWide() ? tr.wideChannels() : 2;
            chEl->setAttribute ("audioChannels", chCount);

            if (! tr.isMaster && ! tr.isFolder && ! tr.isVca)
            {
                if (tr.outputBusId != 0 && channelXmlId.count (tr.outputBusId) > 0)
                    chEl->setAttribute ("destination", channelXmlId[tr.outputBusId]);
                else if (masterChannelXmlId.isNotEmpty())
                    chEl->setAttribute ("destination", masterChannelXmlId);
            }

            const char* role = "regular";
            if (tr.isMaster)      role = "master";
            else if (tr.isVca)    role = "vca";
            else if (tr.isBus)    role = "submix";
            chEl->setAttribute ("role", role);
            chEl->setAttribute ("solo", tr.solo ? "true" : "false");

            // Exact XSD sequence inside <Channel>: Devices, Mute, Pan, Sends, Volume
            if (! tr.isControl())
                exportDevicesForTrack (tr.id, *chEl);

            addBoolParam (*chEl, "Mute", makeId ("id_mute"), tr.mute);

            if (! tr.isFolder && ! tr.isVca)
                addRealParam (*chEl, "Pan", panParamXmlId[tr.id], "normalized",
                              std::clamp (static_cast<double> (tr.pan) * 0.5 + 0.5, 0.0, 1.0), 0.0, 1.0);

            if (! tr.sends.empty() && ! tr.isMaster && ! tr.isControl())
            {
                auto* sendsEl = chEl->createNewChildElement ("Sends");
                int sendCount = 0;
                for (const auto& s : tr.sends)
                {
                    if (channelXmlId.count (s.busId) == 0)
                        continue;
                    auto* sEl = sendsEl->createNewChildElement ("Send");
                    sEl->setAttribute ("id", makeId ("id_send"));
                    sEl->setAttribute ("destination", channelXmlId[s.busId]);
                    sEl->setAttribute ("type", s.preFader ? "pre" : "post");
                    addBoolParam (*sEl, "Enable", {}, true);
                    addRealParam (*sEl, "Volume", makeId ("id_svol"), "linear", dbToLinear (s.gainDb));
                    ++sendCount;
                }
                if (sendCount == 0)
                    chEl->removeChildElement (sendsEl, true);
            }

            addRealParam (*chEl, "Volume", volumeParamXmlId[tr.id], "linear", dbToLinear (tr.gainDb));

            // If folder, recursively write its direct child tracks (XSD allows Track after Channel)
            if (tr.isFolder)
            {
                for (size_t i = 0; i < state.tracks.size(); ++i)
                {
                    const auto& child = state.tracks[i];
                    if (child.folderId == tr.id && child.id != tr.id && ! child.isMaster)
                        writeTrackElement (child, static_cast<int> (i), *trEl);
                }
            }
        }
    };
} // namespace

//==============================================================================
// Report formatting

torq::String Report::summaryText() const
{
    torq::String s;
    s << "Exported DAWproject v1.0:\n";
    s << "  Audio Tracks: " << audioTracksExported
      << "   |  Instrument Tracks: " << instrumentTracksExported << "\n";
    s << "  Buses: " << busesExported
      << "   |  Folders: " << foldersExported
      << "   |  VCAs: " << vcasExported << "\n";
    s << "  Audio Clips: " << audioClipsExported
      << "   |  MIDI Clips: " << noteClipsExported
      << "   |  Embedded Audio Files: " << audioFilesEmbedded << "\n";
    s << "  Built-in Devices: " << builtInDevicesExported
      << "   |  Third-Party Plug-ins: " << pluginsExported << "\n";
    s << "  Automation Lanes: " << automationLanesExported
      << "   |  Markers: " << markersExported << "\n";

    if (! warnings.isEmpty())
    {
        s << "\nNotes (" << warnings.size() << "):\n";
        for (const auto& w : warnings)
            s << "  - " << w << "\n";
    }
    return s;
}

//==============================================================================
// Core archive builder

Result buildArchiveBytes (const SessionState& state,
                          const TrackEffectsProvider& trackEffects,
                          torq::AudioFormatManager& formats,
                          const Options& options,
                          std::vector<uint8_t>& zipBytesOut)
{
    Result out;
    zipBytesOut.clear();

    const double rate = (state.sampleRate > 8000.0 && state.sampleRate <= 768000.0) ? state.sampleRate : 48000.0;
    const double startTempo = (std::isfinite (state.tempo) && state.tempo >= 20.0 && state.tempo <= 400.0) ? state.tempo : 120.0;
    const int startBpb = std::clamp (state.beatsPerBar, 1, 16);
    const Metronome::TempoMap tempoMap (startTempo, startBpb, state.tempoChanges, rate);

    tq::ZipArchive::Builder zip;
    ExportContext ctx { state, trackEffects, formats, options, tempoMap, zip, out.report };

    // 1) metadata.xml
    {
        auto meta = std::make_unique<torq::XmlElement> ("MetaData");
        if (options.title.isNotEmpty())
            meta->createNewChildElement ("Title")->addTextElement (options.title);
        if (state.notes.isNotEmpty())
            meta->createNewChildElement ("Comment")->addTextElement (state.notes);

        const auto metaStr = meta->toString().toStdString();
        const std::span<const uint8_t> bytes (reinterpret_cast<const uint8_t*> (metaStr.data()), metaStr.size());
        zip.addEntry ("metadata.xml", bytes, true);
    }

    // 2) Assign stable XML IDs for every track & channel up front so destination/send references resolve cleanly
    for (const auto& tr : state.tracks)
    {
        ctx.trackXmlId[tr.id] = ctx.makeId ("id_tr");
        ctx.channelXmlId[tr.id] = ctx.makeId ("id_ch");
        ctx.volumeParamXmlId[tr.id] = ctx.makeId ("id_vol");
        ctx.panParamXmlId[tr.id] = ctx.makeId ("id_pan");

        if (tr.isMaster)
            ctx.masterChannelXmlId = ctx.channelXmlId[tr.id];
        else if (tr.isFolder)
            ++out.report.foldersExported;
        else if (tr.isVca)
            ++out.report.vcasExported;
        else if (tr.isBus)
            ++out.report.busesExported;
        else if (tr.isInstrument)
            ++out.report.instrumentTracksExported;
        else if (! tr.isPattern)
            ++out.report.audioTracksExported;
    }

    // If session has no explicit master track yet, create a synthetic master channel ID
    const bool needsSyntheticMaster = ctx.masterChannelXmlId.isEmpty();
    if (needsSyntheticMaster)
        ctx.masterChannelXmlId = ctx.makeId ("id_ch_master");

    // 3) project.xml root
    auto project = std::make_unique<torq::XmlElement> ("Project");
    project->setAttribute ("version", "1.0");

    auto* appEl = project->createNewChildElement ("Application");
    appEl->setAttribute ("name", "Torqwave");
    appEl->setAttribute ("version", options.appVersion.isNotEmpty() ? options.appVersion : "0.26.1");

    const auto tempoId = ctx.makeId ("id_tempo");
    const auto tsId = ctx.makeId ("id_timesig");
    {
        auto* transportEl = project->createNewChildElement ("Transport");
        addRealParam (*transportEl, "Tempo", tempoId, "bpm", startTempo, 20.0, 400.0);
        auto* tsEl = transportEl->createNewChildElement ("TimeSignature");
        tsEl->setAttribute ("id", tsId);
        tsEl->setAttribute ("numerator", startBpb);
        tsEl->setAttribute ("denominator", 4);
    }

    // <Structure>
    {
        auto* structEl = project->createNewChildElement ("Structure");

        // Build set of valid folder IDs so orphaned folderIds don't drop tracks
        std::set<torq::uint32> folderIds;
        for (const auto& tr : state.tracks)
            if (tr.isFolder)
                folderIds.insert (tr.id);

        for (size_t i = 0; i < state.tracks.size(); ++i)
        {
            const auto& tr = state.tracks[i];
            if (tr.isPattern)
                continue; // Pattern track clips are flattened onto their target instrument tracks below
            if (tr.folderId != 0 && folderIds.count (tr.folderId) > 0 && ! tr.isMaster)
                continue; // Written recursively inside parent folder
            ctx.writeTrackElement (tr, static_cast<int> (i), *structEl);
        }

        if (needsSyntheticMaster)
        {
            auto* mTr = structEl->createNewChildElement ("Track");
            mTr->setAttribute ("id", ctx.makeId ("id_tr_master"));
            mTr->setAttribute ("name", "Master");
            mTr->setAttribute ("contentType", "audio");
            mTr->setAttribute ("loaded", "true");
            auto* mCh = mTr->createNewChildElement ("Channel");
            mCh->setAttribute ("id", ctx.masterChannelXmlId);
            mCh->setAttribute ("name", "Master");
            mCh->setAttribute ("audioChannels", state.masterChannels());
            mCh->setAttribute ("role", "master");
            mCh->setAttribute ("solo", "false");
            addBoolParam (*mCh, "Mute", ctx.makeId ("id_mute"), false);
            addRealParam (*mCh, "Pan", ctx.makeId ("id_pan"), "normalized", 0.5, 0.0, 1.0);
            addRealParam (*mCh, "Volume", ctx.makeId ("id_vol"), "linear", 1.0);
        }
    }

    // Collect flattened pattern-track clips per instrument track so pattern-based sessions export cleanly
    std::map<torq::uint32, std::vector<NoteClip>> extraNoteClipsByTrack;
    for (const auto& tr : state.tracks)
    {
        if (! tr.isPattern)
            continue;
        for (const auto& nc : tr.noteClips)
        {
            if (nc.patternId == 0)
                continue;
            const auto* pat = state.findPattern (nc.patternId);
            if (pat == nullptr)
                continue;
            for (const auto& ch : pat->channels)
            {
                if (ch.muted || ch.notes.empty())
                    continue;
                if (ctx.trackXmlId.count (ch.trackId) == 0)
                    continue;
                NoteClip flat = nc;
                flat.patternId = 0;
                flat.notes = ch.notes;
                flat.lanes = ch.lanes;
                flat.channel = ch.channel;
                if (flat.name.isEmpty())
                    flat.name = pat->name;
                extraNoteClipsByTrack[ch.trackId].push_back (std::move (flat));
            }
        }
    }

    // <Arrangement>
    {
        auto* arrEl = project->createNewChildElement ("Arrangement");
        arrEl->setAttribute ("id", ctx.makeId ("id_arr"));

        auto* rootLanes = arrEl->createNewChildElement ("Lanes");
        rootLanes->setAttribute ("id", ctx.makeId ("id_lanes"));
        rootLanes->setAttribute ("timeUnit", "beats");

        for (size_t ti = 0; ti < state.tracks.size(); ++ti)
        {
            const auto& tr = state.tracks[ti];
            if (tr.isPattern)
                continue;

            const auto extraIt = extraNoteClipsByTrack.find (tr.id);
            const bool hasExtraNotes = (extraIt != extraNoteClipsByTrack.end() && ! extraIt->second.empty());
            const bool hasClips = ! tr.clips.empty() || ! tr.noteClips.empty() || hasExtraNotes;
            const bool hasAuto = ! tr.volumeEnvelope.isEmpty() || ! tr.panEnvelope.isEmpty();

            if (! hasClips && ! hasAuto)
                continue;

            auto* trackLanes = rootLanes->createNewChildElement ("Lanes");
            trackLanes->setAttribute ("track", ctx.trackXmlId[tr.id]);
            trackLanes->setAttribute ("timeUnit", "beats");

            // Audio clips
            if (! tr.clips.empty())
            {
                auto* clipsEl = trackLanes->createNewChildElement ("Clips");
                for (const auto& clip : tr.clips)
                {
                    bool isExternal = false;
                    const auto assetPath = ctx.ensureAudioAsset (clip, isExternal);
                    if (assetPath.isEmpty())
                    {
                        out.report.warnings.add ("Skipped audio clip '" + clip.name + "' (no audio buffer or file available).");
                        continue;
                    }

                    const double startBeat = tempoMap.beatPosition (clip.position);
                    const double endBeat = tempoMap.beatPosition (clip.getEnd());
                    const double durBeats = std::max (1e-4, endBeat - startBeat);
                    const double offsetSec = static_cast<double> (clip.offset) / rate;
                    const double fadeInSec = static_cast<double> (clip.fadeIn) / rate;
                    const double fadeOutSec = static_cast<double> (clip.fadeOut) / rate;

                    auto* cEl = clipsEl->createNewChildElement ("Clip");
                    if (clip.name.isNotEmpty())
                        cEl->setAttribute ("name", clip.name);
                    if (clip.colour >= 0)
                        cEl->setAttribute ("color", colourToHex (TrackColours::of (clip, tr, static_cast<int> (ti))));
                    if (clip.note.isNotEmpty())
                        cEl->setAttribute ("comment", clip.note);
                    cEl->setAttribute ("time", formatDouble (startBeat));
                    cEl->setAttribute ("duration", formatDouble (durBeats));
                    cEl->setAttribute ("contentTimeUnit", "seconds");
                    cEl->setAttribute ("playStart", formatDouble (offsetSec));
                    if (fadeInSec > 0.0 || fadeOutSec > 0.0)
                    {
                        cEl->setAttribute ("fadeTimeUnit", "seconds");
                        if (fadeInSec > 0.0)  cEl->setAttribute ("fadeInTime", formatDouble (fadeInSec));
                        if (fadeOutSec > 0.0) cEl->setAttribute ("fadeOutTime", formatDouble (fadeOutSec));
                    }
                    cEl->setAttribute ("enable", clip.muted ? "false" : "true");

                    const auto* srcAudio = (clip.tempoFollow.follows() && clip.tempoFollow.original != nullptr)
                                             ? clip.tempoFollow.original.get()
                                             : clip.audio.get();
                    const double audioDurSec = srcAudio != nullptr ? (static_cast<double> (srcAudio->getNumFrames()) / rate) : (static_cast<double> (clip.length) / rate);
                    const int audioCh = srcAudio != nullptr ? std::max (1, srcAudio->getNumChannels()) : 2;

                    auto writeAudioNode = [&] (torq::XmlElement& parent)
                    {
                        auto* aEl = parent.createNewChildElement ("Audio");
                        aEl->setAttribute ("channels", audioCh);
                        aEl->setAttribute ("duration", formatDouble (audioDurSec));
                        aEl->setAttribute ("sampleRate", static_cast<int> (std::llround (rate)));
                        auto* fEl = aEl->createNewChildElement ("File");
                        fEl->setAttribute ("path", assetPath);
                        if (isExternal)
                            fEl->setAttribute ("external", "true");
                    };

                    if (clip.tempoFollow.follows() && clip.tempoFollow.warps.size() >= 2u)
                    {
                        auto* warpsEl = cEl->createNewChildElement ("Warps");
                        warpsEl->setAttribute ("timeUnit", "beats");
                        warpsEl->setAttribute ("contentTimeUnit", "seconds");
                        writeAudioNode (*warpsEl);
                        for (const auto& wp : clip.tempoFollow.warps)
                        {
                            auto* wEl = warpsEl->createNewChildElement ("Warp");
                            wEl->setAttribute ("time", formatDouble (wp.beat));
                            wEl->setAttribute ("contentTime", formatDouble (static_cast<double> (wp.frame) / rate));
                        }
                    }
                    else if (! clip.gainEnvelope.isEmpty())
                    {
                        auto* innerLanes = cEl->createNewChildElement ("Lanes");
                        writeAudioNode (*innerLanes);
                        auto* ptsEl = innerLanes->createNewChildElement ("Points");
                        ptsEl->setAttribute ("timeUnit", "seconds");
                        ptsEl->setAttribute ("unit", "decibel");
                        auto* tgt = ptsEl->createNewChildElement ("Target");
                        tgt->setAttribute ("expression", "gain");
                        for (const auto& pt : clip.gainEnvelope.points)
                        {
                            auto* rp = ptsEl->createNewChildElement ("RealPoint");
                            rp->setAttribute ("time", formatDouble (static_cast<double> (pt.frame) / rate));
                            rp->setAttribute ("value", formatDouble (pt.value));
                            rp->setAttribute ("interpolation", "linear");
                        }
                    }
                    else
                    {
                        writeAudioNode (*cEl);
                    }

                    ++out.report.audioClipsExported;
                }
            }

            // MIDI / Note clips (standalone + flattened pattern clips)
            std::vector<const NoteClip*> allNotes;
            for (const auto& nc : tr.noteClips)
                allNotes.push_back (&nc);
            if (hasExtraNotes)
                for (const auto& nc : extraIt->second)
                    allNotes.push_back (&nc);

            if (! allNotes.empty())
            {
                auto* clipsEl = trackLanes->createNewChildElement ("Clips");
                for (const auto* nc : allNotes)
                {
                    const double startBeat = tempoMap.beatPosition (nc->position);
                    const double endBeat = tempoMap.beatPosition (nc->getEnd());
                    const double durBeats = std::max (1e-4, endBeat - startBeat);
                    const double offsetBeats = nc->offset > 0
                                                 ? (tempoMap.beatPosition (nc->position + nc->offset) - startBeat)
                                                 : 0.0;

                    auto* cEl = clipsEl->createNewChildElement ("Clip");
                    if (nc->name.isNotEmpty())
                        cEl->setAttribute ("name", nc->name);
                    if (nc->colour >= 0 && torq::isPositiveAndBelow (nc->colour, static_cast<int> (TrackColours::palette.size())))
                        cEl->setAttribute ("color", colourToHex (torq::Colour (TrackColours::palette[static_cast<size_t> (nc->colour)].argb)));
                    cEl->setAttribute ("time", formatDouble (startBeat));
                    cEl->setAttribute ("duration", formatDouble (durBeats));
                    cEl->setAttribute ("contentTimeUnit", "beats");
                    if (offsetBeats > 0.0)
                        cEl->setAttribute ("playStart", formatDouble (offsetBeats));
                    if (nc->loopLength > 0)
                    {
                        const double loopBeats = std::max (1e-4, tempoMap.beatPosition (nc->position + nc->loopLength) - startBeat);
                        cEl->setAttribute ("loopStart", "0");
                        cEl->setAttribute ("loopEnd", formatDouble (loopBeats));
                    }
                    cEl->setAttribute ("enable", nc->muted ? "false" : "true");

                    auto writeNotesNode = [&] (torq::XmlElement& parent)
                    {
                        auto* notesEl = parent.createNewChildElement ("Notes");
                        notesEl->setAttribute ("timeUnit", "beats");
                        const int dawCh = std::clamp (nc->channel - 1, 0, 15);
                        for (const auto& n : nc->notes)
                        {
                            const double nStart = std::max (0.0, tempoMap.beatPosition (nc->position + n.start) - startBeat);
                            const double nEnd = tempoMap.beatPosition (nc->position + n.start + n.length) - startBeat;
                            const double nDur = std::max (1e-4, nEnd - nStart);

                            auto* nEl = notesEl->createNewChildElement ("Note");
                            nEl->setAttribute ("time", formatDouble (nStart));
                            nEl->setAttribute ("duration", formatDouble (nDur));
                            nEl->setAttribute ("channel", dawCh);
                            nEl->setAttribute ("key", std::clamp (n.pitch, 0, 127));
                            nEl->setAttribute ("vel", formatDouble (std::clamp (static_cast<double> (n.velocity), 0.0, 1.0)));
                            nEl->setAttribute ("rel", "0");
                        }
                    };

                    if (! nc->lanes.empty())
                    {
                        auto* innerLanes = cEl->createNewChildElement ("Lanes");
                        innerLanes->setAttribute ("timeUnit", "beats");
                        writeNotesNode (*innerLanes);
                        const int dawCh = std::clamp (nc->channel - 1, 0, 15);
                        for (const auto& lane : nc->lanes)
                        {
                            if (lane.envelope.isEmpty())
                                continue;
                            auto* ptsEl = innerLanes->createNewChildElement ("Points");
                            ptsEl->setAttribute ("timeUnit", "beats");
                            ptsEl->setAttribute ("unit", "normalized");
                            auto* tgt = ptsEl->createNewChildElement ("Target");
                            if (lane.controller == ControllerLane::pitchBend)
                            {
                                tgt->setAttribute ("expression", "pitchBend");
                                tgt->setAttribute ("channel", dawCh);
                            }
                            else
                            {
                                tgt->setAttribute ("expression", "channelController");
                                tgt->setAttribute ("channel", dawCh);
                                tgt->setAttribute ("controller", std::clamp (lane.controller, 0, 127));
                            }
                            for (const auto& pt : lane.envelope.points)
                            {
                                const double ptBeat = std::max (0.0, tempoMap.beatPosition (nc->position + pt.frame) - startBeat);
                                const double ptVal = (lane.controller == ControllerLane::pitchBend)
                                                       ? (static_cast<double> (pt.value) * 2.0 - 1.0)
                                                       : static_cast<double> (pt.value);
                                auto* rp = ptsEl->createNewChildElement ("RealPoint");
                                rp->setAttribute ("time", formatDouble (ptBeat));
                                rp->setAttribute ("value", formatDouble (ptVal));
                                rp->setAttribute ("interpolation", "linear");
                            }
                        }
                    }
                    else
                    {
                        writeNotesNode (*cEl);
                    }

                    ++out.report.noteClipsExported;
                }
            }

            // Track Volume automation
            if (! tr.volumeEnvelope.isEmpty())
            {
                auto* ptsEl = trackLanes->createNewChildElement ("Points");
                ptsEl->setAttribute ("timeUnit", "beats");
                ptsEl->setAttribute ("unit", "linear");
                auto* tgt = ptsEl->createNewChildElement ("Target");
                tgt->setAttribute ("parameter", ctx.volumeParamXmlId[tr.id]);
                for (const auto& pt : tr.volumeEnvelope.points)
                {
                    auto* rp = ptsEl->createNewChildElement ("RealPoint");
                    rp->setAttribute ("time", formatDouble (tempoMap.beatPosition (pt.frame)));
                    rp->setAttribute ("value", formatDouble (dbToLinear (pt.value)));
                    rp->setAttribute ("interpolation", "linear");
                }
                ++out.report.automationLanesExported;
            }

            // Track Pan automation
            if (! tr.panEnvelope.isEmpty() && ! tr.isFolder && ! tr.isVca)
            {
                auto* ptsEl = trackLanes->createNewChildElement ("Points");
                ptsEl->setAttribute ("timeUnit", "beats");
                ptsEl->setAttribute ("unit", "normalized");
                auto* tgt = ptsEl->createNewChildElement ("Target");
                tgt->setAttribute ("parameter", ctx.panParamXmlId[tr.id]);
                for (const auto& pt : tr.panEnvelope.points)
                {
                    auto* rp = ptsEl->createNewChildElement ("RealPoint");
                    rp->setAttribute ("time", formatDouble (tempoMap.beatPosition (pt.frame)));
                    rp->setAttribute ("value", formatDouble (std::clamp (static_cast<double> (pt.value) * 0.5 + 0.5, 0.0, 1.0)));
                    rp->setAttribute ("interpolation", "linear");
                }
                ++out.report.automationLanesExported;
            }
        }

        // Markers (XSD requires at least 1 Marker inside <Markers>)
        if (! state.markers.empty())
        {
            auto* markersEl = arrEl->createNewChildElement ("Markers");
            markersEl->setAttribute ("timeUnit", "beats");
            for (const auto& m : state.markers)
            {
                auto* mEl = markersEl->createNewChildElement ("Marker");
                mEl->setAttribute ("time", formatDouble (tempoMap.beatPosition (m.start)));
                mEl->setAttribute ("name", m.name.isNotEmpty() ? m.name : "Marker");
                mEl->setAttribute ("color", colourToHex (TrackColours::of (m)));
                ++out.report.markersExported;
            }
        }

        // TempoAutomation & TimeSignatureAutomation
        if (! state.tempoChanges.empty())
        {
            auto* tempoAuto = arrEl->createNewChildElement ("TempoAutomation");
            tempoAuto->setAttribute ("timeUnit", "beats");
            tempoAuto->setAttribute ("unit", "bpm");
            tempoAuto->createNewChildElement ("Target")->setAttribute ("parameter", tempoId);

            auto* p0 = tempoAuto->createNewChildElement ("RealPoint");
            p0->setAttribute ("time", "0");
            p0->setAttribute ("value", formatDouble (startTempo));
            p0->setAttribute ("interpolation", "hold");

            bool hasTsChanges = false;
            for (const auto& tc : state.tempoChanges)
            {
                const double beat = static_cast<double> (tempoMap.barStartBeat (tc.bar));
                auto* rp = tempoAuto->createNewChildElement ("RealPoint");
                rp->setAttribute ("time", formatDouble (beat));
                rp->setAttribute ("value", formatDouble (tc.tempo));
                rp->setAttribute ("interpolation", "hold");
                if (tc.beatsPerBar != startBpb)
                    hasTsChanges = true;
            }

            if (hasTsChanges)
            {
                auto* tsAuto = arrEl->createNewChildElement ("TimeSignatureAutomation");
                tsAuto->setAttribute ("timeUnit", "beats");
                tsAuto->createNewChildElement ("Target")->setAttribute ("parameter", tsId);

                auto* ts0 = tsAuto->createNewChildElement ("TimeSignaturePoint");
                ts0->setAttribute ("time", "0");
                ts0->setAttribute ("numerator", startBpb);
                ts0->setAttribute ("denominator", 4);

                for (const auto& tc : state.tempoChanges)
                {
                    const double beat = static_cast<double> (tempoMap.barStartBeat (tc.bar));
                    auto* tsp = tsAuto->createNewChildElement ("TimeSignaturePoint");
                    tsp->setAttribute ("time", formatDouble (beat));
                    tsp->setAttribute ("numerator", std::clamp (tc.beatsPerBar, 1, 16));
                    tsp->setAttribute ("denominator", 4);
                }
            }
        }
    }

    const auto projStr = project->toString().toStdString();
    const std::span<const uint8_t> projBytes (reinterpret_cast<const uint8_t*> (projStr.data()), projStr.size());
    zip.addEntry ("project.xml", projBytes, true);

    zipBytesOut = zip.build();
    if (zipBytesOut.empty())
        out.error = "Failed to build .dawproject ZIP archive.";

    return out;
}

Result exportFile (const SessionState& state,
                   const TrackEffectsProvider& trackEffects,
                   torq::AudioFormatManager& formats,
                   const torq::File& targetFile,
                   const Options& options)
{
    Options effective = options;
    if (effective.title.isEmpty())
        effective.title = targetFile.getFileNameWithoutExtension();

    std::vector<uint8_t> zipBytes;
    auto res = buildArchiveBytes (state, trackEffects, formats, effective, zipBytes);
    if (! res.ok())
        return res;

    targetFile.getParentDirectory().createDirectory();
    if (! targetFile.replaceWithData (zipBytes.data(), zipBytes.size()))
        res.error = "Could not write .dawproject file: " + targetFile.getFullPathName();

    return res;
}
} // namespace DawProjectExport
