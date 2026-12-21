#include "DawProjectImport.h"

#include "AudioFileIO.h"
#include "BuiltInEffects.h"
#include "CreativeEffects.h"
#include "Dynamics.h"
#include "Equalizer.h"
#include "SampleRateConverter.h"
#include "TrackColours.h"

#include <tq/Deflate.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <limits>
#include <map>
#include <set>
#include <string>
#include <string_view>

namespace DawProjectImport
{
namespace
{
    //==========================================================================
    // Numeric & string safety helpers

    double safeParseDouble (const torq::String& text, double fallback = 0.0, bool* wasNegInf = nullptr) noexcept
    {
        if (wasNegInf != nullptr)
            *wasNegInf = false;
        const auto s = text.trim().toLowerCase();
        if (s.isEmpty())
            return fallback;
        if (s == "-inf" || s == "-infinity")
        {
            if (wasNegInf != nullptr)
                *wasNegInf = true;
            return -std::numeric_limits<double>::infinity();
        }
        if (s == "inf" || s == "+inf" || s == "infinity")
            return std::numeric_limits<double>::infinity();

        const auto utf8 = s.toStdString();
        char* endPtr = nullptr;
        const double v = std::strtod (utf8.c_str(), &endPtr);
        if (endPtr == utf8.c_str() || std::isnan (v))
            return fallback;
        return v;
    }

    double clampFinite (double v, double lo, double hi, double fallback) noexcept
    {
        if (! std::isfinite (v))
            return fallback;
        return std::clamp (v, lo, hi);
    }

    bool parseBoolAttr (const torq::XmlElement& el, const char* name, bool fallback)
    {
        if (! el.hasAttribute (name))
            return fallback;
        const auto v = el.getStringAttribute (name).trim().toLowerCase();
        if (v == "true" || v == "1" || v == "yes")
            return true;
        if (v == "false" || v == "0" || v == "no")
            return false;
        return fallback;
    }

    TimeUnit parseTimeUnit (const torq::String& s, TimeUnit fallback = TimeUnit::beats) noexcept
    {
        const auto lower = s.trim().toLowerCase();
        if (lower == "seconds") return TimeUnit::seconds;
        if (lower == "beats")   return TimeUnit::beats;
        return fallback;
    }

    ParamUnit parseParamUnit (const torq::String& s) noexcept
    {
        const auto lower = s.trim().toLowerCase();
        if (lower == "linear")     return ParamUnit::linear;
        if (lower == "normalized") return ParamUnit::normalized;
        if (lower == "percent")    return ParamUnit::percent;
        if (lower == "decibel" || lower == "decibels" || lower == "db") return ParamUnit::decibel;
        if (lower == "hertz" || lower == "hz") return ParamUnit::hertz;
        if (lower == "semitones")  return ParamUnit::semitones;
        if (lower == "seconds" || lower == "s") return ParamUnit::seconds;
        if (lower == "beats")      return ParamUnit::beats;
        if (lower == "bpm")        return ParamUnit::bpm;
        return ParamUnit::unknown;
    }

    MixerRole parseMixerRole (const torq::String& s) noexcept
    {
        const auto lower = s.trim().toLowerCase();
        if (lower == "master") return MixerRole::master;
        if (lower == "effect") return MixerRole::effect;
        if (lower == "submix") return MixerRole::submix;
        if (lower == "vca")    return MixerRole::vca;
        return MixerRole::regular;
    }

    DeviceRole parseDeviceRole (const torq::String& s) noexcept
    {
        const auto lower = s.trim().toLowerCase();
        if (lower == "instrument") return DeviceRole::instrument;
        if (lower == "notefx")     return DeviceRole::noteFX;
        if (lower == "audiofx")    return DeviceRole::audioFX;
        if (lower == "analyzer")   return DeviceRole::analyzer;
        return DeviceRole::unknown;
    }

    EqBandType parseEqBandType (const torq::String& s) noexcept
    {
        const auto lower = s.trim().toLowerCase();
        if (lower == "highpass")  return EqBandType::highPass;
        if (lower == "lowpass")   return EqBandType::lowPass;
        if (lower == "bandpass")  return EqBandType::bandPass;
        if (lower == "highshelf") return EqBandType::highShelf;
        if (lower == "lowshelf")  return EqBandType::lowShelf;
        if (lower == "notch")     return EqBandType::notch;
        return EqBandType::bell;
    }

    bool isSafeRelativeArchivePath (std::string_view raw) noexcept
    {
        if (raw.empty() || raw.size() > 1024u)
            return false;
        if (raw.front() == '/' || raw.front() == '\\')
            return false;
        if (raw.size() >= 2 && std::isalpha (static_cast<unsigned char> (raw[0])) && raw[1] == ':')
            return false;
        for (const char ch : raw)
        {
            if (static_cast<unsigned char> (ch) < 0x20u)
                return false;
        }

        size_t pos = 0;
        while (pos < raw.size())
        {
            size_t next = raw.find_first_of ("/\\", pos);
            const auto seg = (next == std::string_view::npos) ? raw.substr (pos) : raw.substr (pos, next - pos);
            if (seg == "..")
                return false;
            if (next == std::string_view::npos)
                break;
            pos = next + 1;
        }
        return true;
    }

    torq::String normalizeArchivePath (const torq::String& path)
    {
        auto p = path.replaceCharacter ('\\', '/').trim();
        while (p.startsWith ("./"))
            p = p.substring (2);
        while (p.startsWith ("/"))
            p = p.substring (1);
        return p;
    }

    torq::File resolveContainedChild (const torq::File& root, const torq::String& rawPath)
    {
        if (root == torq::File())
            return {};
        const auto trimmed = rawPath.trim();
        const auto rawUtf8 = trimmed.toStdString();
        if (! isSafeRelativeArchivePath (rawUtf8))
            return {};
        const auto norm = normalizeArchivePath (trimmed);
        if (norm.isEmpty())
            return {};
        const auto candidate = root.getChildFile (norm);
        if (! candidate.isAChildOf (root))
            return {};

        // Fail-closed canonical symlink containment check
        std::error_code ec;
        const auto canonRoot = std::filesystem::weakly_canonical (root.rawFile().nativePath(), ec);
        if (ec || canonRoot.empty())
            return {};
        const auto canonCand = std::filesystem::weakly_canonical (candidate.rawFile().nativePath(), ec);
        if (ec || canonCand.empty() || canonCand == canonRoot)
            return {};
        auto rIt = canonRoot.begin(), cIt = canonCand.begin();
        for (; rIt != canonRoot.end(); ++rIt, ++cIt)
        {
            if (cIt == canonCand.end() || *rIt != *cIt)
                return {};
        }
        return candidate;
    }

    int nearestTrackColour (const torq::String& hexStr)
    {
        auto s = hexStr.trim();
        if (s.startsWithChar ('#'))
            s = s.substring (1);
        if (s.length() != 6 && s.length() != 8)
            return -1;
        if (s.length() == 8)
            s = s.substring (2); // strip leading AA if #AARRGGBB

        const uint32_t rgb = static_cast<uint32_t> (s.getHexValue32());
        const int r = static_cast<int> ((rgb >> 16) & 0xffu);
        const int g = static_cast<int> ((rgb >> 8) & 0xffu);
        const int b = static_cast<int> (rgb & 0xffu);

        int bestIdx = -1;
        int bestDist = std::numeric_limits<int>::max();
        for (int i = 0; i < static_cast<int> (TrackColours::palette.size()); ++i)
        {
            const uint32_t argb = TrackColours::palette[static_cast<size_t> (i)].argb;
            const int pr = static_cast<int> ((argb >> 16) & 0xffu);
            const int pg = static_cast<int> ((argb >> 8) & 0xffu);
            const int pb = static_cast<int> (argb & 0xffu);
            const int dr = r - pr, dg = g - pg, db = b - pb;
            const int dist = dr * dr + dg * dg + db * db;
            if (dist < bestDist)
            {
                bestDist = dist;
                bestIdx = i;
            }
        }
        return bestIdx;
    }

    float volumeParamToDb (const DawParam& p, float fallbackDb = 0.0f) noexcept
    {
        if (! p.hasValue)
            return fallbackDb;
        if (p.unit == ParamUnit::decibel)
        {
            if (p.value == -std::numeric_limits<double>::infinity())
                return -60.0f;
            return static_cast<float> (clampFinite (p.value, -60.0, 12.0, fallbackDb));
        }
        // Default / linear gain (1.0 = 0 dB, 0.0 = silence)
        if (! std::isfinite (p.value) || p.value <= 1e-6)
            return -60.0f;
        const double db = 20.0 * std::log10 (p.value);
        return static_cast<float> (clampFinite (db, -60.0, 12.0, fallbackDb));
    }

    float volumeValueToDb (double val, ParamUnit unit) noexcept
    {
        DawParam p;
        p.hasValue = true;
        p.value = val;
        p.unit = unit;
        return volumeParamToDb (p, 0.0f);
    }

    float panParamToTorq (const DawParam& p) noexcept
    {
        if (! p.hasValue || ! std::isfinite (p.value))
            return 0.0f;
        if (p.unit == ParamUnit::percent)
        {
            if (p.hasMin && p.minVal >= 0.0)
                return static_cast<float> (std::clamp ((p.value / 50.0) - 1.0, -1.0, 1.0));
            return static_cast<float> (std::clamp (p.value / 100.0, -1.0, 1.0));
        }
        if (p.unit == ParamUnit::normalized)
        {
            // DAWproject standard: Pan normalized [0..1] where 0.5 is center, unless min=-1..max=1
            if (p.hasMin && p.minVal < -0.5)
                return static_cast<float> (std::clamp (p.value, -1.0, 1.0));
            return static_cast<float> (std::clamp (p.value * 2.0 - 1.0, -1.0, 1.0));
        }
        // Linear pan: assume -1..+1 unless min=0..max=1
        if (p.hasMin && p.hasMax && p.minVal >= 0.0 && p.maxVal <= 1.01)
            return static_cast<float> (std::clamp (p.value * 2.0 - 1.0, -1.0, 1.0));
        return static_cast<float> (std::clamp (p.value, -1.0, 1.0));
    }

    float panValueToTorq (double val, ParamUnit unit, const DawParam& refParam) noexcept
    {
        DawParam p = refParam;
        p.hasValue = true;
        p.value = val;
        if (unit != ParamUnit::unknown)
            p.unit = unit;
        return panParamToTorq (p);
    }

    double timeToSecondsParam (const DawParam& p, double fallbackSec) noexcept
    {
        if (! p.hasValue || ! std::isfinite (p.value))
            return fallbackSec;
        return std::max (0.0, p.value);
    }

    //==========================================================================
    // Stage 1 XML Parsing helpers

    DawParam parseParamElement (const torq::XmlElement& el)
    {
        DawParam p;
        p.id = el.getStringAttribute ("id");
        p.name = el.getStringAttribute ("name");
        if (el.hasAttribute ("parameterID"))
            p.parameterID = el.getIntAttribute ("parameterID", -1);
        p.unit = parseParamUnit (el.getStringAttribute ("unit"));

        const auto tag = el.getTagName();
        if (tag == "BoolParameter" || tag == "Mute" || tag == "Enabled" || tag == "Enable" || tag == "AutoMakeup")
        {
            p.isBool = true;
            if (el.hasAttribute ("value"))
            {
                p.hasValue = true;
                p.boolValue = parseBoolAttr (el, "value", false);
                p.value = p.boolValue ? 1.0 : 0.0;
            }
            return p;
        }

        if (el.hasAttribute ("value"))
        {
            p.hasValue = true;
            p.value = safeParseDouble (el.getStringAttribute ("value"), 0.0);
        }
        if (el.hasAttribute ("min"))
        {
            p.hasMin = true;
            p.minVal = safeParseDouble (el.getStringAttribute ("min"), 0.0);
        }
        if (el.hasAttribute ("max"))
        {
            p.hasMax = true;
            p.maxVal = safeParseDouble (el.getStringAttribute ("max"), 1.0);
        }
        return p;
    }

    DawDevice parseDeviceElement (const torq::XmlElement& el)
    {
        DawDevice d;
        const auto tag = el.getTagName();
        if (tag == "Vst3Plugin")          d.kind = DeviceKind::vst3;
        else if (tag == "Vst2Plugin")     d.kind = DeviceKind::vst2;
        else if (tag == "ClapPlugin")     d.kind = DeviceKind::clap;
        else if (tag == "AuPlugin")       d.kind = DeviceKind::au;
        else if (tag == "Equalizer")      d.kind = DeviceKind::equalizer;
        else if (tag == "Compressor")     d.kind = DeviceKind::compressor;
        else if (tag == "Limiter")        d.kind = DeviceKind::limiter;
        else if (tag == "NoiseGate")      d.kind = DeviceKind::noiseGate;
        else if (tag == "BuiltinDevice")  d.kind = DeviceKind::builtin;
        else                              d.kind = DeviceKind::unknown;

        d.id = el.getStringAttribute ("id");
        d.name = el.getStringAttribute ("name");
        d.deviceName = el.getStringAttribute ("deviceName");
        if (d.deviceName.isEmpty())
            d.deviceName = d.name;
        d.deviceID = el.getStringAttribute ("deviceID");
        d.deviceVendor = el.getStringAttribute ("deviceVendor");
        d.pluginVersion = el.getStringAttribute ("pluginVersion");
        d.role = parseDeviceRole (el.getStringAttribute ("deviceRole"));
        d.loaded = parseBoolAttr (el, "loaded", true);

        if (auto* enabledEl = el.getChildByName ("Enabled"))
            d.enabled = parseBoolAttr (*enabledEl, "value", true);

        if (auto* stateEl = el.getChildByName ("State"))
        {
            d.statePath = normalizeArchivePath (stateEl->getStringAttribute ("path"));
            d.stateExternal = parseBoolAttr (*stateEl, "external", false);
        }

        if (auto* paramsEl = el.getChildByName ("Parameters"))
        {
            for (auto* child : paramsEl->getChildIterator())
            {
                if (d.parameters.size() >= 1024u)
                    break;
                d.parameters.push_back (parseParamElement (*child));
            }
        }

        if (auto* inGain = el.getChildByName ("InputGain"))   d.inputGain = parseParamElement (*inGain);
        if (auto* outGain = el.getChildByName ("OutputGain")) d.outputGain = parseParamElement (*outGain);
        if (auto* thr = el.getChildByName ("Threshold"))      d.threshold = parseParamElement (*thr);
        if (auto* rat = el.getChildByName ("Ratio"))          d.ratio = parseParamElement (*rat);
        if (auto* atk = el.getChildByName ("Attack"))         d.attack = parseParamElement (*atk);
        if (auto* rel = el.getChildByName ("Release"))        d.release = parseParamElement (*rel);
        if (auto* rng = el.getChildByName ("Range"))          d.range = parseParamElement (*rng);
        if (auto* amk = el.getChildByName ("AutoMakeup"))     d.autoMakeup = parseParamElement (*amk);

        if (d.kind == DeviceKind::equalizer)
        {
            for (auto* child : el.getChildIterator())
            {
                if (child->getTagName() != "Band" || d.eqBands.size() >= 32u)
                    continue;
                DawEqBand b;
                b.type = parseEqBandType (child->getStringAttribute ("type"));
                b.order = child->getIntAttribute ("order", 2);
                if (auto* f = child->getChildByName ("Freq"))
                    b.freqHz = clampFinite (safeParseDouble (f->getStringAttribute ("value"), 1000.0), 20.0, 20000.0, 1000.0);
                if (auto* g = child->getChildByName ("Gain"))
                    b.gainDb = clampFinite (safeParseDouble (g->getStringAttribute ("value"), 0.0), -24.0, 24.0, 0.0);
                if (auto* q = child->getChildByName ("Q"))
                    b.q = clampFinite (safeParseDouble (q->getStringAttribute ("value"), 0.70710678), 0.1, 20.0, 0.70710678);
                if (auto* en = child->getChildByName ("Enabled"))
                    b.enabled = parseBoolAttr (*en, "value", true);
                d.eqBands.push_back (b);
            }
        }

        return d;
    }

    DawChannel parseChannelElement (const torq::XmlElement& el)
    {
        DawChannel ch;
        ch.id = el.getStringAttribute ("id");
        ch.name = el.getStringAttribute ("name");
        ch.role = parseMixerRole (el.getStringAttribute ("role"));
        ch.audioChannels = std::clamp (el.getIntAttribute ("audioChannels", 2), 1, 16);
        ch.destinationChannelId = el.getStringAttribute ("destination");
        ch.solo = parseBoolAttr (el, "solo", false);

        if (auto* vol = el.getChildByName ("Volume"))
            ch.volume = parseParamElement (*vol);
        if (auto* pan = el.getChildByName ("Pan"))
            ch.pan = parseParamElement (*pan);
        if (auto* mute = el.getChildByName ("Mute"))
            ch.mute = parseParamElement (*mute);

        if (auto* sendsEl = el.getChildByName ("Sends"))
        {
            for (auto* sendEl : sendsEl->getChildIterator())
            {
                if (sendEl->getTagName() != "Send" || ch.sends.size() >= 64u)
                    continue;
                DawSend s;
                s.id = sendEl->getStringAttribute ("id");
                s.name = sendEl->getStringAttribute ("name");
                s.destinationChannelId = sendEl->getStringAttribute ("destination");
                s.preFader = sendEl->getStringAttribute ("type").trim().equalsIgnoreCase ("pre");
                if (auto* en = sendEl->getChildByName ("Enable"))
                    s.enabled = parseBoolAttr (*en, "value", true);
                if (auto* v = sendEl->getChildByName ("Volume"))
                    s.volume = parseParamElement (*v);
                if (auto* p = sendEl->getChildByName ("Pan"))
                    s.pan = parseParamElement (*p);
                ch.sends.push_back (std::move (s));
            }
        }

        if (auto* devsEl = el.getChildByName ("Devices"))
        {
            for (auto* devEl : devsEl->getChildIterator())
            {
                if (ch.devices.size() >= maxDevicesPerTrack)
                    break;
                ch.devices.push_back (parseDeviceElement (*devEl));
            }
        }

        return ch;
    }

    void parseTrackTree (const torq::XmlElement& trackEl,
                         const torq::String& parentTrackId,
                         int depth,
                         DawProjectData& out)
    {
        if (depth > maxXmlDepth || out.tracks.size() >= maxTracks)
            return;

        DawTrack t;
        t.id = trackEl.getStringAttribute ("id");
        t.name = trackEl.getStringAttribute ("name");
        t.colorHex = trackEl.getStringAttribute ("color");
        t.comment = trackEl.getStringAttribute ("comment");
        t.parentTrackId = parentTrackId;
        t.loaded = parseBoolAttr (trackEl, "loaded", true);

        const auto ct = trackEl.getStringAttribute ("contentType").toLowerCase();
        torq::StringArray tokens;
        tokens.addTokens (ct, " \t,;", "");
        for (const auto& tok : tokens)
        {
            if (tok == "audio")   t.hasAudioContent = true;
            if (tok == "notes")   t.hasNotesContent = true;
            if (tok == "tracks")  t.hasTracksContent = true;
            if (tok == "markers") t.hasMarkersContent = true;
            if (tok == "video")   t.hasVideoContent = true;
        }

        if (auto* chEl = trackEl.getChildByName ("Channel"))
        {
            t.hasChannel = true;
            t.channel = parseChannelElement (*chEl);
        }

        const auto thisTrackId = t.id;
        out.tracks.push_back (std::move (t));

        for (auto* child : trackEl.getChildIterator())
        {
            if (child->getTagName() == "Track")
                parseTrackTree (*child, thisTrackId, depth + 1, out);
        }
    }

    DawAutoLane parsePointsElement (const torq::XmlElement& el,
                                    const torq::String& inheritedTrackId,
                                    TimeUnit inheritedTimeUnit)
    {
        DawAutoLane lane;
        lane.trackId = el.hasAttribute ("track") ? el.getStringAttribute ("track") : inheritedTrackId;
        lane.timeUnit = el.hasAttribute ("timeUnit") ? parseTimeUnit (el.getStringAttribute ("timeUnit"), inheritedTimeUnit) : inheritedTimeUnit;
        lane.unit = parseParamUnit (el.getStringAttribute ("unit"));

        if (auto* target = el.getChildByName ("Target"))
        {
            lane.targetParameterId = target->getStringAttribute ("parameter");
            lane.expression = target->getStringAttribute ("expression");
            if (target->hasAttribute ("controller"))
                lane.controller = target->getIntAttribute ("controller", -1);
            if (target->hasAttribute ("channel"))
                lane.midiChannel = target->getIntAttribute ("channel", 0);
        }

        for (auto* child : el.getChildIterator())
        {
            if (lane.points.size() >= maxPointsPerLane)
                break;
            const auto tag = child->getTagName();
            if (tag == "RealPoint" || tag == "IntegerPoint" || tag == "EnumPoint" || tag == "Point")
            {
                DawAutoPoint pt;
                pt.time = clampFinite (safeParseDouble (child->getStringAttribute ("time"), 0.0), 0.0, 1e9, 0.0);
                pt.value = safeParseDouble (child->getStringAttribute ("value"), 0.0);
                pt.hold = child->getStringAttribute ("interpolation").trim().equalsIgnoreCase ("hold")
                       || tag == "EnumPoint" || tag == "IntegerPoint";
                lane.points.push_back (pt);
            }
            else if (tag == "BoolPoint")
            {
                DawAutoPoint pt;
                pt.time = clampFinite (safeParseDouble (child->getStringAttribute ("time"), 0.0), 0.0, 1e9, 0.0);
                pt.value = parseBoolAttr (*child, "value", false) ? 1.0 : 0.0;
                pt.hold = true;
                lane.points.push_back (pt);
            }
        }
        return lane;
    }

    void parseNotesIntoClip (const torq::XmlElement& notesEl, TimeUnit inheritedTimeUnit, DawClip& clip)
    {
        clip.isNotes = true;
        clip.notesTimeUnit = notesEl.hasAttribute ("timeUnit")
                               ? parseTimeUnit (notesEl.getStringAttribute ("timeUnit"), inheritedTimeUnit)
                               : inheritedTimeUnit;

        for (auto* child : notesEl.getChildIterator())
        {
            if (child->getTagName() != "Note" || clip.notes.size() >= maxNotesPerClip)
                continue;
            DawNote n;
            n.time = clampFinite (safeParseDouble (child->getStringAttribute ("time"), 0.0), 0.0, 1e9, 0.0);
            n.duration = clampFinite (safeParseDouble (child->getStringAttribute ("duration"), 0.25), 1e-4, 1e7, 0.25);
            n.channel = std::clamp (child->getIntAttribute ("channel", 0), 0, 15);
            n.key = std::clamp (child->getIntAttribute ("key", 60), 0, 127);
            n.velocity = clampFinite (safeParseDouble (child->getStringAttribute ("vel"), 0.8), 0.0, 1.0, 0.8);
            n.releaseVelocity = clampFinite (safeParseDouble (child->getStringAttribute ("rel"), 0.0), 0.0, 1.0, 0.0);
            clip.notes.push_back (n);
        }
    }

    void parseAudioIntoClip (const torq::XmlElement& audioEl, DawClip& clip)
    {
        clip.isAudio = true;
        clip.audioDurationSec = clampFinite (safeParseDouble (audioEl.getStringAttribute ("duration"), 0.0), 0.0, 1e7, 0.0);
        clip.audioChannels = std::clamp (audioEl.getIntAttribute ("channels", 2), 1, 16);
        clip.audioSampleRate = std::clamp (audioEl.getIntAttribute ("sampleRate", 48000), 8000, 768000);
        if (auto* fileEl = audioEl.getChildByName ("File"))
        {
            clip.audioExternal = parseBoolAttr (*fileEl, "external", false);
            clip.audioPath = clip.audioExternal ? fileEl->getStringAttribute ("path").trim()
                                                : normalizeArchivePath (fileEl->getStringAttribute ("path"));
        }
    }

    void parseVideoIntoClip (const torq::XmlElement& videoEl, DawClip& clip)
    {
        clip.isVideo = true;
        if (auto* fileEl = videoEl.getChildByName ("File"))
        {
            clip.videoExternal = parseBoolAttr (*fileEl, "external", false);
            clip.videoPath = clip.videoExternal ? fileEl->getStringAttribute ("path").trim()
                                                : normalizeArchivePath (fileEl->getStringAttribute ("path"));
        }
    }

    void parseClipContentElement (const torq::XmlElement& contentEl,
                                  TimeUnit inheritedTimeUnit,
                                  int depth,
                                  const std::map<torq::String, const torq::XmlElement*>& timelinesById,
                                  DawClip& clip)
    {
        if (depth > maxXmlDepth)
            return;

        const auto tag = contentEl.getTagName();
        const auto tu = contentEl.hasAttribute ("timeUnit")
                          ? parseTimeUnit (contentEl.getStringAttribute ("timeUnit"), inheritedTimeUnit)
                          : inheritedTimeUnit;

        if (tag == "Audio")
        {
            parseAudioIntoClip (contentEl, clip);
        }
        else if (tag == "Video")
        {
            parseVideoIntoClip (contentEl, clip);
        }
        else if (tag == "Notes")
        {
            parseNotesIntoClip (contentEl, tu, clip);
        }
        else if (tag == "Warps")
        {
            clip.hasWarps = true;
            clip.warpsTimeUnit = tu;
            clip.warpsContentTimeUnit = parseTimeUnit (contentEl.getStringAttribute ("contentTimeUnit"), TimeUnit::seconds);
            for (auto* child : contentEl.getChildIterator())
            {
                const auto ctag = child->getTagName();
                if (ctag == "Warp")
                {
                    if (clip.warps.size() < maxWarpsPerClip)
                    {
                        DawWarpPoint wp;
                        wp.time = clampFinite (safeParseDouble (child->getStringAttribute ("time"), 0.0), 0.0, 1e9, 0.0);
                        wp.contentTime = clampFinite (safeParseDouble (child->getStringAttribute ("contentTime"), 0.0), 0.0, 1e9, 0.0);
                        clip.warps.push_back (wp);
                    }
                }
                else
                {
                    parseClipContentElement (*child, clip.warpsContentTimeUnit, depth + 1, timelinesById, clip);
                }
            }
        }
        else if (tag == "Points")
        {
            auto lane = parsePointsElement (contentEl, clip.trackId, tu);
            if (lane.expression.equalsIgnoreCase ("gain"))
            {
                clip.clipGainPoints = std::move (lane.points);
                clip.clipGainUnit = lane.unit != ParamUnit::unknown ? lane.unit : ParamUnit::linear;
                clip.clipGainTimeUnit = lane.timeUnit;
            }
            else if (lane.expression.equalsIgnoreCase ("channelController") || lane.expression.equalsIgnoreCase ("pitchBend"))
            {
                clip.clipControllerLanes.push_back (std::move (lane));
            }
        }
        else if (tag == "Lanes")
        {
            for (auto* child : contentEl.getChildIterator())
                parseClipContentElement (*child, tu, depth + 1, timelinesById, clip);
        }
        else if (tag == "Clips")
        {
            // Nested clip container: pull first media/notes clip if outer clip is a wrapper
            for (auto* child : contentEl.getChildIterator())
            {
                if (child->getTagName() == "Clip")
                {
                    for (auto* inner : child->getChildIterator())
                        parseClipContentElement (*inner, tu, depth + 1, timelinesById, clip);
                    if (clip.isAudio || clip.isNotes)
                        break;
                }
            }
        }
    }

    void indexTimelinesById (const torq::XmlElement& el, int depth, std::map<torq::String, const torq::XmlElement*>& map)
    {
        if (depth > maxXmlDepth || map.size() >= maxClips)
            return;
        const auto id = el.getStringAttribute ("id");
        if (id.isNotEmpty())
            map[id] = &el;
        for (auto* child : el.getChildIterator())
            indexTimelinesById (*child, depth + 1, map);
    }

    void parseMarkersElement (const torq::XmlElement& el, TimeUnit inheritedTimeUnit, DawProjectData& out)
    {
        const auto tu = el.hasAttribute ("timeUnit") ? parseTimeUnit (el.getStringAttribute ("timeUnit"), inheritedTimeUnit) : inheritedTimeUnit;
        for (auto* child : el.getChildIterator())
        {
            if (child->getTagName() != "Marker" || out.markers.size() >= maxMarkers)
                continue;
            DawMarker m;
            m.time = clampFinite (safeParseDouble (child->getStringAttribute ("time"), 0.0), 0.0, 1e9, 0.0);
            m.timeUnit = tu;
            m.name = child->getStringAttribute ("name");
            m.colorHex = child->getStringAttribute ("color");
            m.comment = child->getStringAttribute ("comment");
            out.markers.push_back (std::move (m));
        }
    }

    void parseTimelineTree (const torq::XmlElement& el,
                            const torq::String& inheritedTrackId,
                            TimeUnit inheritedTimeUnit,
                            int depth,
                            const std::map<torq::String, const torq::XmlElement*>& timelinesById,
                            DawProjectData& out)
    {
        if (depth > maxXmlDepth)
            return;

        const auto tag = el.getTagName();
        const auto trackId = el.hasAttribute ("track") ? el.getStringAttribute ("track") : inheritedTrackId;
        const auto tu = el.hasAttribute ("timeUnit") ? parseTimeUnit (el.getStringAttribute ("timeUnit"), inheritedTimeUnit) : inheritedTimeUnit;

        if (tag == "Lanes")
        {
            for (auto* child : el.getChildIterator())
                parseTimelineTree (*child, trackId, tu, depth + 1, timelinesById, out);
        }
        else if (tag == "Clips")
        {
            for (auto* child : el.getChildIterator())
            {
                if (child->getTagName() != "Clip" || out.clips.size() >= maxClips)
                    continue;
                DawClip clip;
                clip.trackId = trackId;
                clip.name = child->getStringAttribute ("name");
                clip.colorHex = child->getStringAttribute ("color");
                clip.comment = child->getStringAttribute ("comment");
                clip.timeUnit = tu;
                clip.time = clampFinite (safeParseDouble (child->getStringAttribute ("time"), 0.0), 0.0, 1e9, 0.0);
                if (child->hasAttribute ("duration"))
                {
                    clip.hasDuration = true;
                    clip.duration = clampFinite (safeParseDouble (child->getStringAttribute ("duration"), 0.0), 0.0, 1e9, 0.0);
                }
                if (child->hasAttribute ("contentTimeUnit"))
                {
                    clip.hasContentTimeUnit = true;
                    clip.contentTimeUnit = parseTimeUnit (child->getStringAttribute ("contentTimeUnit"), tu);
                }
                if (child->hasAttribute ("playStart"))
                {
                    clip.hasPlayStart = true;
                    clip.playStart = clampFinite (safeParseDouble (child->getStringAttribute ("playStart"), 0.0), 0.0, 1e9, 0.0);
                }
                if (child->hasAttribute ("playStop"))
                {
                    clip.hasPlayStop = true;
                    clip.playStop = clampFinite (safeParseDouble (child->getStringAttribute ("playStop"), 0.0), 0.0, 1e9, 0.0);
                }
                if (child->hasAttribute ("loopStart") && child->hasAttribute ("loopEnd"))
                {
                    clip.loopStart = clampFinite (safeParseDouble (child->getStringAttribute ("loopStart"), 0.0), 0.0, 1e9, 0.0);
                    clip.loopEnd = clampFinite (safeParseDouble (child->getStringAttribute ("loopEnd"), 0.0), 0.0, 1e9, 0.0);
                    clip.hasLoop = clip.loopEnd > clip.loopStart;
                }
                if (child->hasAttribute ("fadeTimeUnit"))
                {
                    clip.hasFadeTimeUnit = true;
                    clip.fadeTimeUnit = parseTimeUnit (child->getStringAttribute ("fadeTimeUnit"), TimeUnit::seconds);
                }
                if (child->hasAttribute ("fadeInTime"))
                    clip.fadeInTime = clampFinite (safeParseDouble (child->getStringAttribute ("fadeInTime"), 0.0), 0.0, 1e7, 0.0);
                if (child->hasAttribute ("fadeOutTime"))
                    clip.fadeOutTime = clampFinite (safeParseDouble (child->getStringAttribute ("fadeOutTime"), 0.0), 0.0, 1e7, 0.0);
                clip.enabled = parseBoolAttr (*child, "enable", true);

                const TimeUnit childTimeUnit = clip.hasContentTimeUnit ? clip.contentTimeUnit : tu;
                if (child->getNumChildElements() > 0)
                {
                    for (auto* content : child->getChildIterator())
                        parseClipContentElement (*content, childTimeUnit, depth + 1, timelinesById, clip);
                }
                else if (child->hasAttribute ("reference"))
                {
                    const auto refId = child->getStringAttribute ("reference");
                    if (const auto it = timelinesById.find (refId); it != timelinesById.end() && it->second != nullptr)
                        parseClipContentElement (*it->second, childTimeUnit, depth + 1, timelinesById, clip);
                }

                if (clip.isAudio || clip.isNotes || clip.isVideo)
                    out.clips.push_back (std::move (clip));
            }
        }
        else if (tag == "Points")
        {
            if (out.automationLanes.size() < maxTracks * 16u)
                out.automationLanes.push_back (parsePointsElement (el, trackId, tu));
        }
        else if (tag == "Markers" || tag == "markers")
        {
            parseMarkersElement (el, tu, out);
        }
        else if (tag == "Notes")
        {
            // Standalone Notes directly on a track lane (rare, wrap in a Clip)
            if (out.clips.size() < maxClips)
            {
                DawClip clip;
                clip.trackId = trackId;
                clip.name = el.getStringAttribute ("name");
                clip.timeUnit = tu;
                parseNotesIntoClip (el, tu, clip);
                if (! clip.notes.empty())
                {
                    double maxEnd = 0.0;
                    for (const auto& n : clip.notes)
                        maxEnd = std::max (maxEnd, n.time + n.duration);
                    clip.hasDuration = true;
                    clip.duration = std::max (1.0, maxEnd);
                    out.clips.push_back (std::move (clip));
                }
            }
        }
        else if (tag == "Audio")
        {
            if (out.clips.size() < maxClips)
            {
                DawClip clip;
                clip.trackId = trackId;
                clip.name = el.getStringAttribute ("name");
                clip.timeUnit = tu;
                parseAudioIntoClip (el, clip);
                if (clip.audioPath.isNotEmpty())
                    out.clips.push_back (std::move (clip));
            }
        }
        else if (tag == "Video")
        {
            if (out.clips.size() < maxClips)
            {
                DawClip clip;
                clip.trackId = trackId;
                clip.name = el.getStringAttribute ("name");
                clip.timeUnit = tu;
                parseVideoIntoClip (el, clip);
                if (clip.videoPath.isNotEmpty())
                    out.clips.push_back (std::move (clip));
            }
        }
    }

    //==========================================================================
    // Stage 2 Built-in DAWproject device translators -> Torqwave <SLOT> XML

    Equalizer::BandType toTorqBandType (EqBandType t) noexcept
    {
        switch (t)
        {
            case EqBandType::highPass:  return Equalizer::BandType::highPass;
            case EqBandType::lowPass:   return Equalizer::BandType::lowPass;
            case EqBandType::lowShelf:  return Equalizer::BandType::lowShelf;
            case EqBandType::highShelf: return Equalizer::BandType::highShelf;
            case EqBandType::bell:
            case EqBandType::bandPass:
            case EqBandType::notch:     return Equalizer::BandType::peak;
        }
        return Equalizer::BandType::peak;
    }

    std::vector<std::unique_ptr<torq::XmlElement>> buildEqualizerSlots (const DawDevice& dev,
                                                                        torq::uint32& nextSlotId)
    {
        std::vector<std::unique_ptr<torq::XmlElement>> slots;
        const auto desc = PluginImportHelper::findBuiltInDescription (BuiltInEffects::parametricEqId);
        if (! desc.has_value())
            return slots;

        const size_t totalBands = dev.eqBands.size();
        const size_t numInstances = totalBands > 5u ? 2u : 1u;
        const bool bypassed = ! dev.enabled;

        for (size_t inst = 0; inst < numInstances; ++inst)
        {
            BuiltInEffects::ParametricEqProcessor eq;
            for (int b = 0; b < BuiltInEffects::ParametricEqProcessor::numBands; ++b)
            {
                const size_t srcIdx = inst * 5u + static_cast<size_t> (b);
                if (srcIdx < totalBands)
                {
                    const auto& sb = dev.eqBands[srcIdx];
                    Equalizer::Band band;
                    band.type = toTorqBandType (sb.type);
                    band.frequency = sb.freqHz;
                    band.gainDb = (sb.type == EqBandType::notch) ? -24.0 : sb.gainDb;
                    band.q = (sb.type == EqBandType::notch) ? std::max (sb.q, 8.0) : sb.q;
                    eq.setBand (b, sb.enabled, band);
                }
                else
                {
                    Equalizer::Band flat;
                    flat.type = Equalizer::BandType::peak;
                    flat.frequency = 1000.0;
                    flat.gainDb = 0.0;
                    flat.q = 0.70710678;
                    eq.setBand (b, false, flat);
                }
            }
            torq::MemoryBlock state;
            eq.getStateInformation (state);
            std::span<const uint8_t> bytes (static_cast<const uint8_t*> (state.getData()), state.getSize());
            slots.push_back (PluginImportHelper::buildSlotXmlWithRawState (*desc, bypassed, nextSlotId++, bytes));
        }

        return slots;
    }

    std::unique_ptr<torq::XmlElement> buildCompressorSlot (const DawDevice& dev, torq::uint32 slotId)
    {
        const auto desc = PluginImportHelper::findBuiltInDescription (BuiltInEffects::compressorId);
        if (! desc.has_value())
            return {};

        BuiltInEffects::CompressorProcessor comp;
        Dynamics::Compressor s = comp.getSettings();
        if (dev.threshold.hasValue)
            s.thresholdDb = clampFinite (dev.threshold.value, -80.0, 0.0, s.thresholdDb);
        if (dev.ratio.hasValue && std::isfinite (dev.ratio.value))
        {
            // DAWproject Ratio may be percentage (e.g. 400% = 4:1) or linear ratio (e.g. 4.0) or reciprocal (< 1)
            double r = dev.ratio.value;
            if (dev.ratio.unit == ParamUnit::percent)
                r = (r > 1.0) ? (100.0 / r) : r;
            else if (r > 0.0 && r < 1.0)
                r = 1.0 / r;
            s.ratio = std::clamp (r, 1.0, 100.0);
        }
        if (dev.attack.hasValue)
            s.attackMs = std::clamp (timeToSecondsParam (dev.attack, s.attackMs * 0.001) * 1000.0, 0.01, 1000.0);
        if (dev.release.hasValue)
            s.releaseMs = std::clamp (timeToSecondsParam (dev.release, s.releaseMs * 0.001) * 1000.0, 1.0, 5000.0);
        if (dev.outputGain.hasValue)
            s.makeupDb = clampFinite (volumeParamToDb (dev.outputGain, 0.0f), -48.0, 48.0, 0.0);

        comp.setSettings (s);
        torq::MemoryBlock state;
        comp.getStateInformation (state);
        std::span<const uint8_t> bytes (static_cast<const uint8_t*> (state.getData()), state.getSize());
        return PluginImportHelper::buildSlotXmlWithRawState (*desc, ! dev.enabled, slotId, bytes);
    }

    std::unique_ptr<torq::XmlElement> buildLimiterSlot (const DawDevice& dev, torq::uint32 slotId)
    {
        const auto desc = PluginImportHelper::findBuiltInDescription (BuiltInEffects::limiterId);
        if (! desc.has_value())
            return {};

        BuiltInEffects::LimiterProcessor lim;
        Dynamics::Limiter s = lim.getSettings();
        if (dev.inputGain.hasValue)
            s.inputGainDb = clampFinite (volumeParamToDb (dev.inputGain, 0.0f), -48.0, 48.0, 0.0);
        if (dev.threshold.hasValue)
            s.ceilingDb = clampFinite (dev.threshold.value, -48.0, 0.0, s.ceilingDb);
        if (dev.release.hasValue)
            s.releaseMs = std::clamp (timeToSecondsParam (dev.release, s.releaseMs * 0.001) * 1000.0, 1.0, 5000.0);

        lim.setSettings (s);
        torq::MemoryBlock state;
        lim.getStateInformation (state);
        std::span<const uint8_t> bytes (static_cast<const uint8_t*> (state.getData()), state.getSize());
        return PluginImportHelper::buildSlotXmlWithRawState (*desc, ! dev.enabled, slotId, bytes);
    }

    std::unique_ptr<torq::XmlElement> buildNoiseGateSlot (const DawDevice& dev, torq::uint32 slotId)
    {
        const auto desc = PluginImportHelper::findBuiltInDescription (BuiltInEffects::noiseGateId);
        if (! desc.has_value())
            return {};

        BuiltInEffects::NoiseGateProcessor gate;
        auto setGateFloat = [&] (const char* pid, float val)
        {
            for (auto* p : gate.getParameters())
            {
                if (auto* f = dynamic_cast<torq::AudioParameterFloat*> (p); f != nullptr && f->paramID == pid)
                {
                    BuiltInEffects::setExactly (*f, val);
                    return;
                }
            }
        };
        if (dev.threshold.hasValue)
            setGateFloat ("thresholdDb", static_cast<float> (clampFinite (dev.threshold.value, -80.0, 0.0, -36.0)));
        if (dev.range.hasValue)
        {
            float rDb = static_cast<float> (clampFinite (dev.range.value, -80.0, 80.0, -60.0));
            if (rDb > 0.0f) rDb = -rDb; // range in Torqwave is floor in dB (-80..0)
            setGateFloat ("rangeDb", std::clamp (rDb, -80.0f, 0.0f));
        }
        if (dev.attack.hasValue)
            setGateFloat ("attackMs", static_cast<float> (std::clamp (timeToSecondsParam (dev.attack, 0.002) * 1000.0, 0.1, 200.0)));
        if (dev.release.hasValue)
            setGateFloat ("releaseMs", static_cast<float> (std::clamp (timeToSecondsParam (dev.release, 0.15) * 1000.0, 5.0, 3000.0)));

        torq::MemoryBlock state;
        gate.getStateInformation (state);
        std::span<const uint8_t> bytes (static_cast<const uint8_t*> (state.getData()), state.getSize());
        return PluginImportHelper::buildSlotXmlWithRawState (*desc, ! dev.enabled, slotId, bytes);
    }

    PluginImportHelper::PluginFormat deviceKindToPluginFormat (DeviceKind kind) noexcept
    {
        switch (kind)
        {
            case DeviceKind::vst3: return PluginImportHelper::PluginFormat::vst3;
            case DeviceKind::vst2: return PluginImportHelper::PluginFormat::vst2;
            case DeviceKind::clap: return PluginImportHelper::PluginFormat::clap;
            case DeviceKind::au:   return PluginImportHelper::PluginFormat::au;
            default:               return PluginImportHelper::PluginFormat::unknown;
        }
    }

    SessionTrack* findTrackMut (SessionState& s, torq::uint32 id) noexcept
    {
        for (auto& t : s.tracks)
            if (t.id == id)
                return &t;
        return nullptr;
    }

    //==========================================================================
    // Acyclic bus routing check

    bool wouldCreateBusCycle (const std::map<torq::uint32, torq::uint32>& outputBusMap,
                              torq::uint32 srcBusId,
                              torq::uint32 dstBusId) noexcept
    {
        if (srcBusId == 0 || dstBusId == 0)
            return false;
        if (srcBusId == dstBusId)
            return true;
        torq::uint32 cur = dstBusId;
        for (int hops = 0; hops < 256 && cur != 0; ++hops)
        {
            if (cur == srcBusId)
                return true;
            const auto it = outputBusMap.find (cur);
            if (it == outputBusMap.end())
                break;
            cur = it->second;
        }
        return false;
    }

    //==========================================================================
    // Envelope point helper (handles hold interpolation cleanly)

    void addEnvelopePoints (Envelope& env,
                            const std::vector<DawAutoPoint>& pts,
                            const std::function<torq::int64 (double)>& timeToFrame,
                            const std::function<float (double)>& valueConvert)
    {
        struct SortedPt { torq::int64 frame; float val; bool hold; };
        std::vector<SortedPt> sorted;
        sorted.reserve (pts.size());
        for (const auto& pt : pts)
        {
            const auto frame = std::max<torq::int64> (0, timeToFrame (pt.time));
            const float val = valueConvert (pt.value);
            if (std::isfinite (val))
                sorted.push_back ({ frame, val, pt.hold });
        }
        std::stable_sort (sorted.begin(), sorted.end(), [] (const SortedPt& a, const SortedPt& b)
        {
            return a.frame < b.frame;
        });

        for (size_t i = 0; i < sorted.size(); ++i)
        {
            const auto& cur = sorted[i];
            if (i > 0 && sorted[i - 1].hold && cur.frame > sorted[i - 1].frame + 1)
                env.add (cur.frame - 1, sorted[i - 1].val);
            env.add (cur.frame, cur.val);
        }
    }
} // namespace

//==============================================================================
// Report formatting

torq::String Report::summaryText() const
{
    torq::String s;
    if (projectTitle.isNotEmpty())
        s << "Project: " << projectTitle << "\n";
    if (sourceApp.isNotEmpty())
        s << "Source DAW: " << sourceApp;
    else
        s << "Source DAW: DAWproject";
    if (schemaVersion.isNotEmpty())
        s << " (DAWproject v" << schemaVersion << ")";
    s << "\n";

    s << "Tempo: " << torq::String (tempo, 2) << " BPM  |  Time Signature: "
      << beatsPerBar << "/" << timeSigDenominator << "\n\n";

    s << "Imported:\n";
    s << "  Audio Tracks: " << audioTracks
      << "   |  Instrument Tracks: " << instrumentTracks << "\n";
    s << "  Buses: " << busesCreated
      << "   |  Folders: " << foldersCreated
      << "   |  VCAs: " << vcasCreated << "\n";
    s << "  Audio Clips: " << audioClipsPlaced
      << " (Warped: " << warpedClips << ")"
      << "   |  MIDI Clips: " << noteClipsPlaced << "\n";
    s << "  Markers: " << markersImported
      << "   |  Tempo Changes: " << tempoChangesImported
      << "   |  Automation Lanes: " << automationLanesImported << "\n";
    s << "  Audio Files Resolved: " << samplesResolved
      << "   |  Built-in FX Mapped: " << builtInDevicesMapped
      << "   |  Plug-ins Matched: " << pluginsMapped << "\n";

    if (! missingSamples.isEmpty())
    {
        s << "\nMissing External Audio Files (" << missingSamples.size() << "):\n";
        for (const auto& m : missingSamples)
            s << "  - " << m << "\n";
    }

    if (! unmappedPlugins.isEmpty())
    {
        s << "\nUnmapped / Unavailable Devices & Plug-ins (" << unmappedPlugins.size() << "):\n";
        for (const auto& p : unmappedPlugins)
            s << "  - " << p << "\n";
    }

    if (! warnings.isEmpty())
    {
        s << "\nNotes & Warnings (" << warnings.size() << "):\n";
        for (const auto& w : warnings)
            s << "  - " << w << "\n";
    }

    return s;
}

//==============================================================================
// Detection & Stage 1 parsing

bool isDawProjectFile (const torq::File& file)
{
    if (! file.existsAsFile() || ! file.hasFileExtension ("dawproject"))
        return false;

    std::string err;
    auto archive = tq::ZipArchive::openFile (file.getFullPathName().toStdString(), &err);
    if (! archive.has_value())
        return false;

    for (const auto& entry : archive->entries())
    {
        if (normalizeArchivePath (torq::String (entry.name)).equalsIgnoreCase ("project.xml"))
            return true;
    }
    return false;
}

ParseResult parseXmlBuffer (std::span<const uint8_t> projectXmlBytes,
                            std::span<const uint8_t> metadataXmlBytes)
{
    ParseResult result;

    if (projectXmlBytes.empty())
    {
        result.error = "Empty DAWproject project.xml.";
        return result;
    }
    if (projectXmlBytes.size() > maxXmlBytes)
    {
        result.error = "DAWproject project.xml exceeds 64 MB safety limit.";
        return result;
    }

    const std::string xmlStr (reinterpret_cast<const char*> (projectXmlBytes.data()), projectXmlBytes.size());
    torq::XmlDocument doc (xmlStr);
    auto root = doc.getDocumentElement();
    if (root == nullptr)
    {
        result.error = "Could not parse DAWproject project.xml: " + doc.getLastParseError();
        return result;
    }
    if (root->getTagName() != "Project")
    {
        result.error = "Invalid DAWproject project.xml: root element is <" + root->getTagName() + ">, expected <Project>.";
        return result;
    }

    auto& p = result.project;
    p.schemaVersion = root->getStringAttribute ("version");

    // Optional metadata.xml
    if (! metadataXmlBytes.empty() && metadataXmlBytes.size() <= maxXmlBytes)
    {
        const std::string metaStr (reinterpret_cast<const char*> (metadataXmlBytes.data()), metadataXmlBytes.size());
        torq::XmlDocument metaDoc (metaStr);
        if (auto metaRoot = metaDoc.getDocumentElement())
        {
            auto readText = [&] (const char* tag) -> torq::String
            {
                if (auto* c = metaRoot->getChildByName (tag))
                    return c->getAllSubText().trim();
                return {};
            };
            p.metadata.title    = readText ("Title");
            p.metadata.artist   = readText ("Artist");
            p.metadata.album    = readText ("Album");
            p.metadata.composer = readText ("Composer");
            p.metadata.producer = readText ("Producer");
            p.metadata.genre    = readText ("Genre");
            p.metadata.year     = readText ("Year");
            p.metadata.comment  = readText ("Comment");
        }
    }

    if (auto* appEl = root->getChildByName ("Application"))
    {
        p.applicationName = appEl->getStringAttribute ("name").trim();
        p.applicationVersion = appEl->getStringAttribute ("version").trim();
    }

    if (auto* transportEl = root->getChildByName ("Transport"))
    {
        if (auto* tempoEl = transportEl->getChildByName ("Tempo"))
        {
            p.tempoParamId = tempoEl->getStringAttribute ("id");
            p.tempo = clampFinite (safeParseDouble (tempoEl->getStringAttribute ("value"), 120.0), 20.0, 400.0, 120.0);
        }
        if (auto* tsEl = transportEl->getChildByName ("TimeSignature"))
        {
            p.timeSigParamId = tsEl->getStringAttribute ("id");
            p.timeSigNumerator = std::clamp (tsEl->getIntAttribute ("numerator", 4), 1, 32);
            p.timeSigDenominator = std::clamp (tsEl->getIntAttribute ("denominator", 4), 1, 32);
        }
    }

    if (auto* structEl = root->getChildByName ("Structure"))
    {
        for (auto* child : structEl->getChildIterator())
        {
            const auto tag = child->getTagName();
            if (tag == "Track")
                parseTrackTree (*child, {}, 0, p);
            else if (tag == "Channel" && p.standaloneChannels.size() < maxTracks)
                p.standaloneChannels.push_back (parseChannelElement (*child));
        }
    }

    if (auto* arrEl = root->getChildByName ("Arrangement"))
    {
        std::map<torq::String, const torq::XmlElement*> timelinesById;
        indexTimelinesById (*arrEl, 0, timelinesById);

        if (auto* tempoAuto = arrEl->getChildByName ("TempoAutomation"))
        {
            p.tempoTimeUnit = parseTimeUnit (tempoAuto->getStringAttribute ("timeUnit"), TimeUnit::beats);
            for (auto* child : tempoAuto->getChildIterator())
            {
                if (p.tempoAutomation.size() >= maxPointsPerLane)
                    break;
                if (child->getTagName() == "RealPoint")
                {
                    DawTempoPoint tp;
                    tp.time = clampFinite (safeParseDouble (child->getStringAttribute ("time"), 0.0), 0.0, 1e9, 0.0);
                    tp.bpm = clampFinite (safeParseDouble (child->getStringAttribute ("value"), p.tempo), 20.0, 400.0, p.tempo);
                    tp.hold = ! child->getStringAttribute ("interpolation").trim().equalsIgnoreCase ("linear");
                    p.tempoAutomation.push_back (tp);
                }
            }
        }

        if (auto* tsAuto = arrEl->getChildByName ("TimeSignatureAutomation"))
        {
            p.timeSigTimeUnit = parseTimeUnit (tsAuto->getStringAttribute ("timeUnit"), TimeUnit::beats);
            for (auto* child : tsAuto->getChildIterator())
            {
                if (p.timeSigAutomation.size() >= maxPointsPerLane)
                    break;
                if (child->getTagName() == "TimeSignaturePoint")
                {
                    DawTimeSigPoint tsp;
                    tsp.time = clampFinite (safeParseDouble (child->getStringAttribute ("time"), 0.0), 0.0, 1e9, 0.0);
                    tsp.numerator = std::clamp (child->getIntAttribute ("numerator", p.timeSigNumerator), 1, 32);
                    tsp.denominator = std::clamp (child->getIntAttribute ("denominator", p.timeSigDenominator), 1, 32);
                    p.timeSigAutomation.push_back (tsp);
                }
            }
        }

        if (auto* markersEl = arrEl->getChildByName ("Markers"))
            parseMarkersElement (*markersEl, TimeUnit::beats, p);
        else if (auto* markersLower = arrEl->getChildByName ("markers"))
            parseMarkersElement (*markersLower, TimeUnit::beats, p);

        if (auto* lanesEl = arrEl->getChildByName ("Lanes"))
            parseTimelineTree (*lanesEl, {}, TimeUnit::beats, 0, timelinesById, p);
    }

    return result;
}

ParseResult parseArchiveBuffer (std::span<const uint8_t> zipBytes)
{
    ParseResult result;
    if (zipBytes.empty())
    {
        result.error = "Empty DAWproject archive.";
        return result;
    }

    std::string err;
    auto archive = tq::ZipArchive::open (zipBytes, &err);
    if (! archive.has_value())
    {
        result.error = "Not a valid .dawproject ZIP archive: " + torq::String (err);
        return result;
    }

    const auto& entries = archive->entries();
    if (entries.size() > maxZipEntries)
    {
        result.error = "DAWproject archive exceeds entry count safety limit.";
        return result;
    }

    uint64_t totalUncompressed = 0;
    int projectXmlIndex = -1;
    int metadataXmlIndex = -1;

    for (size_t i = 0; i < entries.size(); ++i)
    {
        const auto& e = entries[i];
        if (! isSafeRelativeArchivePath (e.name))
        {
            result.error = "Unsafe path inside .dawproject archive: " + torq::String (e.name);
            return result;
        }
        const uint64_t entrySize = static_cast<uint64_t> (e.uncompressedSize);
        if (entrySize > maxZipTotalBytes || totalUncompressed > maxZipTotalBytes - entrySize)
        {
            result.error = "DAWproject archive exceeds uncompressed size safety limit.";
            return result;
        }
        totalUncompressed += entrySize;

        const auto norm = normalizeArchivePath (torq::String (e.name));
        if (norm.equalsIgnoreCase ("project.xml") && projectXmlIndex < 0)
            projectXmlIndex = static_cast<int> (i);
        else if (norm.equalsIgnoreCase ("metadata.xml") && metadataXmlIndex < 0)
            metadataXmlIndex = static_cast<int> (i);
    }

    if (projectXmlIndex < 0)
    {
        result.error = "DAWproject archive is missing project.xml.";
        return result;
    }

    if (entries[static_cast<size_t> (projectXmlIndex)].uncompressedSize > maxXmlBytes)
    {
        result.error = "DAWproject project.xml exceeds 64 MB safety limit.";
        return result;
    }

    auto projBytes = archive->extract (static_cast<size_t> (projectXmlIndex), &err);
    if (! projBytes.has_value())
    {
        result.error = "Could not extract project.xml from .dawproject: " + torq::String (err);
        return result;
    }

    std::vector<uint8_t> metaBytes;
    if (metadataXmlIndex >= 0 && entries[static_cast<size_t> (metadataXmlIndex)].uncompressedSize <= maxXmlBytes)
    {
        if (auto mb = archive->extract (static_cast<size_t> (metadataXmlIndex), &err))
            metaBytes = std::move (*mb);
    }

    result = parseXmlBuffer (*projBytes, metaBytes);
    if (! result.ok())
        return result;

    // Collect referenced non-external plugin state paths so we only extract needed state blobs
    std::set<torq::String> wantedStates;
    auto collectChannelStates = [&] (const DawChannel& ch)
    {
        for (const auto& d : ch.devices)
            if (! d.stateExternal && d.statePath.isNotEmpty())
                wantedStates.insert (d.statePath.toLowerCase());
    };
    for (const auto& t : result.project.tracks)
        if (t.hasChannel)
            collectChannelStates (t.channel);
    for (const auto& ch : result.project.standaloneChannels)
        collectChannelStates (ch);

    for (size_t i = 0; i < entries.size(); ++i)
    {
        const auto& e = entries[i];
        if (e.name.empty() || e.name.back() == '/')
            continue;
        const auto norm = normalizeArchivePath (torq::String (e.name));
        const auto normLower = norm.toLowerCase();
        if (wantedStates.count (normLower) > 0 && e.uncompressedSize <= maxStateBytes)
        {
            if (auto blob = archive->extract (i, &err))
                result.embeddedStates[normLower] = std::move (*blob);
        }
        else if (! normLower.equalsIgnoreCase ("project.xml") && ! normLower.equalsIgnoreCase ("metadata.xml"))
        {
            result.embeddedAudioPaths.add (norm);
        }
    }

    return result;
}

//==============================================================================
// Stage 2 Session builder

Result buildSession (const DawProjectData& project,
                     const std::map<torq::String, std::vector<uint8_t>>& embeddedStates,
                     const torq::File& extractedDir,
                     const torq::File& sourceDir,
                     torq::AudioFormatManager& formats,
                     const Options& options)
{
    Result out;
    const double rate = (options.sampleRate > 8000.0 && options.sampleRate <= 768000.0) ? options.sampleRate : 48000.0;

    SessionState state = SessionState::newEmpty (rate);
    state.tempo = clampFinite (project.tempo, 20.0, 400.0, 120.0);
    state.beatsPerBar = std::clamp (project.timeSigNumerator, 1, 16);

    auto& report = out.report;
    report.projectTitle = project.metadata.title;
    report.sourceApp = project.applicationName;
    if (project.applicationVersion.isNotEmpty())
        report.sourceApp << (report.sourceApp.isNotEmpty() ? " " : "") << project.applicationVersion;
    report.schemaVersion = project.schemaVersion;
    report.tempo = state.tempo;
    report.beatsPerBar = state.beatsPerBar;
    report.timeSigDenominator = project.timeSigDenominator;

    for (const auto& w : project.parseWarnings)
        report.warnings.addIfNotAlreadyThere (w);

    if (project.timeSigDenominator != 4)
        report.warnings.add ("Source time signature " + torq::String (project.timeSigNumerator) + "/"
                             + torq::String (project.timeSigDenominator)
                             + " mapped to " + torq::String (state.beatsPerBar) + " beats/bar (Torqwave uses quarter-note beats).");

    // Populate session notes from metadata.xml
    {
        torq::String notes;
        auto addLine = [&] (const char* label, const torq::String& v)
        {
            if (v.isNotEmpty())
                notes << label << ": " << v << "\n";
        };
        addLine ("Title", project.metadata.title);
        addLine ("Artist", project.metadata.artist);
        addLine ("Album", project.metadata.album);
        addLine ("Composer", project.metadata.composer);
        addLine ("Producer", project.metadata.producer);
        addLine ("Genre", project.metadata.genre);
        addLine ("Year", project.metadata.year);
        if (project.metadata.comment.isNotEmpty())
            notes << (notes.isNotEmpty() ? "\n" : "") << project.metadata.comment;
        state.notes = notes.trim();
    }

    // -------------------------------------------------------------------------
    // 1) Build Tempo & Time Signature map (bar-aligned)
    {
        std::map<torq::int64, Metronome::TempoChange> changesByBar;
        bool hadSubBarOrRampTempo = false;

        // First apply initial tempo point at time 0 if present
        auto sortedTempo = project.tempoAutomation;
        std::stable_sort (sortedTempo.begin(), sortedTempo.end(), [] (const DawTempoPoint& a, const DawTempoPoint& b)
        {
            return a.time < b.time;
        });

        // Build provisional beat-to-bar mapper using initial time signature + timeSigAutomation
        auto sortedTs = project.timeSigAutomation;
        std::stable_sort (sortedTs.begin(), sortedTs.end(), [] (const DawTimeSigPoint& a, const DawTimeSigPoint& b)
        {
            return a.time < b.time;
        });

        for (const auto& tsp : sortedTs)
        {
            const double beats = (project.timeSigTimeUnit == TimeUnit::seconds)
                                   ? (tsp.time * state.tempo / 60.0)
                                   : tsp.time;
            if (beats <= 1e-6)
            {
                state.beatsPerBar = std::clamp (tsp.numerator, 1, 16);
                report.beatsPerBar = state.beatsPerBar;
                report.timeSigDenominator = tsp.denominator;
                continue;
            }
            const auto bar = std::max<torq::int64> (1, static_cast<torq::int64> (std::llround (beats / std::max (1, state.beatsPerBar))));
            auto& tc = changesByBar[bar];
            tc.bar = bar;
            tc.tempo = state.tempo;
            tc.beatsPerBar = std::clamp (tsp.numerator, 1, 16);
        }

        for (const auto& tp : sortedTempo)
        {
            const double beats = (project.tempoTimeUnit == TimeUnit::seconds)
                                   ? (tp.time * state.tempo / 60.0)
                                   : tp.time;
            if (beats <= 1e-6)
            {
                state.tempo = clampFinite (tp.bpm, 20.0, 400.0, state.tempo);
                report.tempo = state.tempo;
                continue;
            }
            if (! tp.hold)
                hadSubBarOrRampTempo = true;
            const double barPos = beats / std::max (1, state.beatsPerBar);
            if (std::abs (barPos - std::round (barPos)) > 0.02)
                hadSubBarOrRampTempo = true;
            const auto bar = std::max<torq::int64> (1, static_cast<torq::int64> (std::llround (barPos)));
            auto& tc = changesByBar[bar];
            tc.bar = bar;
            tc.tempo = clampFinite (tp.bpm, 20.0, 400.0, state.tempo);
            if (tc.beatsPerBar <= 0)
                tc.beatsPerBar = state.beatsPerBar;
        }

        double runningTempo = state.tempo;
        int runningBpb = state.beatsPerBar;
        for (auto& [bar, tc] : changesByBar)
        {
            if (tc.tempo <= 0.0) tc.tempo = runningTempo;
            if (tc.beatsPerBar <= 0) tc.beatsPerBar = runningBpb;
            runningTempo = tc.tempo;
            runningBpb = tc.beatsPerBar;
            state.tempoChanges.push_back (tc);
        }
        report.tempoChangesImported = static_cast<int> (state.tempoChanges.size());

        if (hadSubBarOrRampTempo)
            report.warnings.add ("Some sub-bar or ramped tempo automation points were snapped to bar boundaries (Torqwave tempo changes sit on bar starts).");
    }

    const Metronome::TempoMap tempoMap (state.tempo, state.beatsPerBar, state.tempoChanges, rate);

    auto timeToFrame = [&] (double t, TimeUnit unit) -> torq::int64
    {
        if (! std::isfinite (t) || t <= 0.0)
            return 0;
        if (unit == TimeUnit::seconds)
            return static_cast<torq::int64> (std::llround (t * rate));
        return tempoMap.frameAtBeatPosition (t);
    };

    auto durationToFrames = [&] (double startT, double durT, TimeUnit unit) -> torq::int64
    {
        if (! std::isfinite (durT) || durT <= 0.0)
            return 0;
        if (unit == TimeUnit::seconds)
            return static_cast<torq::int64> (std::llround (durT * rate));
        const auto f0 = timeToFrame (startT, unit);
        const auto f1 = timeToFrame (startT + durT, unit);
        return std::max<torq::int64> (1, f1 - f0);
    };

    // -------------------------------------------------------------------------
    // 2) Scan clips to detect which tracks hold audio vs notes
    std::set<torq::String> tracksWithNotes;
    std::set<torq::String> tracksWithAudio;
    for (const auto& c : project.clips)
    {
        if (c.isNotes) tracksWithNotes.insert (c.trackId);
        if (c.isAudio) tracksWithAudio.insert (c.trackId);
    }

    // Track/Channel ID -> Torqwave SessionTrack ID maps
    std::map<torq::String, torq::uint32> dawTrackIdToTorq;
    std::map<torq::String, torq::uint32> dawChannelIdToTorq;
    std::map<torq::String, torq::uint32> dawFolderTrackIdToTorq;
    std::map<torq::uint32, torq::String> trackDesiredDestChannel;
    std::map<torq::uint32, std::vector<DawSend>> trackPendingSends;

    struct ParamBinding
    {
        torq::uint32 trackId = 0;
        enum class TargetKind { volume, pan, effectParam } kind = TargetKind::volume;
        DawParam refParam;
        torq::uint32 slotId = 0;
        torq::String parameterId;
    };
    std::map<torq::String, ParamBinding> paramBindings;

    torq::uint32 nextSlotId = 1;

    auto attachDevices = [&] (torq::uint32 trackId, const DawChannel& ch)
    {
        if (ch.devices.empty())
            return;

        auto effectsXml = std::make_shared<torq::XmlElement> ("EFFECTS");
        int addedSlots = 0;

        for (const auto& dev : ch.devices)
        {
            if (dev.kind == DeviceKind::equalizer)
            {
                auto slots = buildEqualizerSlots (dev, nextSlotId);
                for (auto& sl : slots)
                {
                    effectsXml->addChildElement (sl.release());
                    ++addedSlots;
                }
                if (! slots.empty())
                    ++report.builtInDevicesMapped;
                continue;
            }
            if (dev.kind == DeviceKind::compressor)
            {
                if (auto sl = buildCompressorSlot (dev, nextSlotId++))
                {
                    effectsXml->addChildElement (sl.release());
                    ++addedSlots;
                    ++report.builtInDevicesMapped;
                }
                continue;
            }
            if (dev.kind == DeviceKind::limiter)
            {
                if (auto sl = buildLimiterSlot (dev, nextSlotId++))
                {
                    effectsXml->addChildElement (sl.release());
                    ++addedSlots;
                    ++report.builtInDevicesMapped;
                }
                continue;
            }
            if (dev.kind == DeviceKind::noiseGate)
            {
                if (auto sl = buildNoiseGateSlot (dev, nextSlotId++))
                {
                    effectsXml->addChildElement (sl.release());
                    ++addedSlots;
                    ++report.builtInDevicesMapped;
                }
                continue;
            }

            const auto fmt = deviceKindToPluginFormat (dev.kind);
            if (fmt != PluginImportHelper::PluginFormat::unknown)
            {
                PluginImportHelper::ExternalPluginRef ref;
                ref.format = fmt;
                ref.name = dev.deviceName.isNotEmpty() ? dev.deviceName : dev.name;
                ref.vendor = dev.deviceVendor;
                ref.uniqueId = dev.deviceID;

                // Load embedded or external state blob
                if (dev.statePath.isNotEmpty())
                {
                    if (! dev.stateExternal)
                    {
                        const auto key = dev.statePath.toLowerCase();
                        if (const auto it = embeddedStates.find (key); it != embeddedStates.end())
                            ref.rawState = it->second;
                        else if (extractedDir != torq::File())
                        {
                            const auto f = resolveContainedChild (extractedDir, dev.statePath);
                            if (f.existsAsFile() && f.getSize() <= static_cast<torq::int64> (maxStateBytes))
                            {
                                torq::MemoryBlock mb;
                                if (f.loadFileAsData (mb))
                                    ref.rawState.assign (static_cast<const uint8_t*> (mb.getData()),
                                                         static_cast<const uint8_t*> (mb.getData()) + mb.getSize());
                            }
                        }
                    }
                    else if (options.allowExternalDiskPaths)
                    {
                        torq::File f = torq::File::isAbsolutePath (dev.statePath)
                                         ? torq::File (dev.statePath)
                                         : (sourceDir != torq::File() ? sourceDir.getChildFile (dev.statePath) : torq::File());
                        if (f.existsAsFile() && f.getSize() <= static_cast<torq::int64> (maxStateBytes))
                        {
                            torq::MemoryBlock mb;
                            if (f.loadFileAsData (mb))
                                ref.rawState.assign (static_cast<const uint8_t*> (mb.getData()),
                                                     static_cast<const uint8_t*> (mb.getData()) + mb.getSize());
                        }
                    }
                }

                bool exactFmt = false;
                std::optional<torq::PluginDescription> matched;
                if (options.knownPlugins != nullptr)
                    matched = PluginImportHelper::findBestInstalledMatch (*options.knownPlugins, ref, ref.name, exactFmt);

                if (matched.has_value())
                {
                    const auto slotId = nextSlotId++;
                    std::span<const uint8_t> stateSpan = exactFmt
                                                           ? std::span<const uint8_t> (ref.rawState.data(), ref.rawState.size())
                                                           : std::span<const uint8_t> {};
                    if (auto sl = PluginImportHelper::buildSlotXmlWithRawState (*matched, ! dev.enabled, slotId, stateSpan))
                    {
                        effectsXml->addChildElement (sl.release());
                        ++addedSlots;
                        ++report.pluginsMapped;

                        for (const auto& dp : dev.parameters)
                        {
                            if (dp.id.isNotEmpty() && dp.parameterID >= 0)
                            {
                                ParamBinding pb;
                                pb.trackId = trackId;
                                pb.kind = ParamBinding::TargetKind::effectParam;
                                pb.refParam = dp;
                                pb.slotId = slotId;
                                pb.parameterId = torq::String (dp.parameterID);
                                paramBindings[dp.id] = std::move (pb);
                            }
                        }
                    }
                    if (! exactFmt && ! ref.rawState.empty())
                        report.warnings.add ("Matched plug-in '" + ref.name + "' cross-format (" + matched->pluginFormatName
                                             + "); original " + PluginImportHelper::formatDisplayName (fmt) + " state was not transferred.");
                }
                else
                {
                    const auto label = (ref.name.isNotEmpty() ? ref.name : torq::String ("Unknown Plug-in"))
                                     + " (" + PluginImportHelper::formatDisplayName (fmt) + ")";
                    report.unmappedPlugins.addIfNotAlreadyThere (label);
                }
                continue;
            }

            // Unrecognized DAW-native BuiltinDevice / Device
            const auto label = (dev.deviceName.isNotEmpty() ? dev.deviceName : dev.name)
                             + (dev.deviceVendor.isNotEmpty() ? (" (" + dev.deviceVendor + ")") : torq::String (" (DAW native device)"));
            if (label.isNotEmpty())
                report.unmappedPlugins.addIfNotAlreadyThere (label);
        }

        if (addedSlots > 0)
            out.loaded.effects[trackId] = std::move (effectsXml);
    };

    auto applyChannelToTrack = [&] (SessionTrack& tr, const DawChannel& ch)
    {
        tr.gainDb = volumeParamToDb (ch.volume, 0.0f);
        tr.pan = panParamToTorq (ch.pan);
        tr.mute = ch.mute.hasValue && ch.mute.boolValue;
        tr.solo = ch.solo;

        if (ch.id.isNotEmpty())
            dawChannelIdToTorq[ch.id] = tr.id;
        if (ch.destinationChannelId.isNotEmpty())
            trackDesiredDestChannel[tr.id] = ch.destinationChannelId;
        if (! ch.sends.empty())
            trackPendingSends[tr.id] = ch.sends;

        if (ch.volume.id.isNotEmpty())
            paramBindings[ch.volume.id] = { tr.id, ParamBinding::TargetKind::volume, ch.volume, 0, {} };
        if (ch.pan.id.isNotEmpty())
            paramBindings[ch.pan.id] = { tr.id, ParamBinding::TargetKind::pan, ch.pan, 0, {} };

        attachDevices (tr.id, ch);
    };

    // Detect which tracks have nested children
    std::set<torq::String> parentTrackIds;
    for (const auto& t : project.tracks)
        if (t.parentTrackId.isNotEmpty())
            parentTrackIds.insert (t.parentTrackId);

    // -------------------------------------------------------------------------
    // 3) Create Tracks, Folders, Buses, VCAs, and Master
    torq::uint32 masterTrackId = 0;

    for (const auto& dt : project.tracks)
    {
        // Pure Marker or Video tracks don't need an audio/instrument lane in Torqwave
        if ((dt.hasMarkersContent || dt.hasVideoContent)
            && ! dt.hasAudioContent && ! dt.hasNotesContent && ! dt.hasTracksContent && ! dt.hasChannel)
            continue;

        const bool hasChildren = parentTrackIds.count (dt.id) > 0;
        const bool isMaster = dt.hasChannel && dt.channel.role == MixerRole::master;
        const bool isVca = dt.hasChannel && dt.channel.role == MixerRole::vca;
        const bool isBusRole = dt.hasChannel && (dt.channel.role == MixerRole::submix || dt.channel.role == MixerRole::effect);
        const bool isFolderTrack = (dt.hasTracksContent || hasChildren) && ! isMaster && ! isVca;

        torq::uint32 parentFolderId = 0;
        if (dt.parentTrackId.isNotEmpty())
        {
            if (const auto it = dawFolderTrackIdToTorq.find (dt.parentTrackId); it != dawFolderTrackIdToTorq.end())
                parentFolderId = it->second;
        }

        if (isMaster)
        {
            SessionTrack master;
            master.id = state.nextId++;
            master.name = dt.name.isNotEmpty() ? dt.name : "Master";
            master.isBus = true;
            master.isMaster = true;
            master.colour = nearestTrackColour (dt.colorHex);
            master.note = dt.comment;
            applyChannelToTrack (master, dt.channel);
            masterTrackId = master.id;
            if (dt.id.isNotEmpty())
                dawTrackIdToTorq[dt.id] = master.id;
            state.tracks.push_back (std::move (master));
            continue;
        }

        if (isFolderTrack)
        {
            SessionTrack folder;
            folder.id = state.nextId++;
            folder.name = dt.name.isNotEmpty() ? dt.name : "Folder";
            folder.isFolder = true;
            folder.folderId = parentFolderId;
            folder.colour = nearestTrackColour (dt.colorHex);
            folder.note = dt.comment;
            if (dt.hasChannel && ! isBusRole)
            {
                folder.gainDb = volumeParamToDb (dt.channel.volume, 0.0f);
                folder.mute = dt.channel.mute.hasValue && dt.channel.mute.boolValue;
                folder.solo = dt.channel.solo;
            }
            const auto folderId = folder.id;
            if (dt.id.isNotEmpty())
            {
                dawFolderTrackIdToTorq[dt.id] = folderId;
                dawTrackIdToTorq[dt.id] = folderId;
            }
            state.tracks.push_back (std::move (folder));
            ++report.foldersCreated;

            // If this folder track ALSO carries a submix/effect audio channel (Bitwig Group Track / Cubase Group Folder),
            // create a linked Bus track inside the folder so routing, devices, sends, and automation survive intact.
            if (isBusRole)
            {
                SessionTrack bus;
                bus.id = state.nextId++;
                bus.name = (dt.name.isNotEmpty() ? dt.name : "Group") + " Bus";
                bus.isBus = true;
                bus.folderId = folderId;
                bus.colour = nearestTrackColour (dt.colorHex);
                bus.note = dt.comment;
                applyChannelToTrack (bus, dt.channel);
                state.tracks.push_back (std::move (bus));
                ++report.busesCreated;
            }
            continue;
        }

        if (isVca)
        {
            SessionTrack vca;
            vca.id = state.nextId++;
            vca.name = dt.name.isNotEmpty() ? dt.name : "VCA";
            vca.isVca = true;
            vca.folderId = parentFolderId;
            vca.colour = nearestTrackColour (dt.colorHex);
            vca.note = dt.comment;
            vca.gainDb = volumeParamToDb (dt.channel.volume, 0.0f);
            vca.mute = dt.channel.mute.hasValue && dt.channel.mute.boolValue;
            vca.solo = dt.channel.solo;
            if (dt.channel.id.isNotEmpty())
                dawChannelIdToTorq[dt.channel.id] = vca.id;
            if (dt.channel.volume.id.isNotEmpty())
                paramBindings[dt.channel.volume.id] = { vca.id, ParamBinding::TargetKind::volume, dt.channel.volume, 0, {} };
            if (dt.id.isNotEmpty())
                dawTrackIdToTorq[dt.id] = vca.id;
            state.tracks.push_back (std::move (vca));
            ++report.vcasCreated;
            continue;
        }

        if (isBusRole)
        {
            SessionTrack bus;
            bus.id = state.nextId++;
            bus.name = dt.name.isNotEmpty() ? dt.name : (dt.channel.role == MixerRole::effect ? "FX Bus" : "Bus");
            bus.isBus = true;
            bus.folderId = parentFolderId;
            bus.colour = nearestTrackColour (dt.colorHex);
            bus.note = dt.comment;
            applyChannelToTrack (bus, dt.channel);
            if (dt.id.isNotEmpty())
                dawTrackIdToTorq[dt.id] = bus.id;
            state.tracks.push_back (std::move (bus));
            ++report.busesCreated;
            continue;
        }

        // Regular Audio or Instrument track
        bool hasInstDevice = false;
        if (dt.hasChannel)
        {
            for (const auto& d : dt.channel.devices)
                if (d.role == DeviceRole::instrument)
                    hasInstDevice = true;
        }
        const bool isInstrument = (dt.hasNotesContent || hasInstDevice || tracksWithNotes.count (dt.id) > 0)
                               && ! (dt.hasAudioContent && ! dt.hasNotesContent && ! hasInstDevice && tracksWithAudio.count (dt.id) > 0);

        SessionTrack tr;
        tr.id = state.nextId++;
        tr.name = dt.name.isNotEmpty() ? dt.name : (isInstrument ? "Instrument" : "Audio");
        tr.isInstrument = isInstrument;
        tr.musical = isInstrument;
        tr.folderId = parentFolderId;
        tr.colour = nearestTrackColour (dt.colorHex);
        tr.note = dt.comment;
        if (dt.hasChannel)
            applyChannelToTrack (tr, dt.channel);
        if (dt.id.isNotEmpty())
            dawTrackIdToTorq[dt.id] = tr.id;

        if (isInstrument) ++report.instrumentTracks;
        else              ++report.audioTracks;
        state.tracks.push_back (std::move (tr));
    }

    // Also handle standalone <Channel> elements in <Structure> (e.g. Master/FX/Submix channels without a wrapping <Track>)
    for (const auto& ch : project.standaloneChannels)
    {
        if (ch.role == MixerRole::master)
        {
            if (masterTrackId == 0)
            {
                SessionTrack master;
                master.id = state.nextId++;
                master.name = ch.name.isNotEmpty() ? ch.name : "Master";
                master.isBus = true;
                master.isMaster = true;
                applyChannelToTrack (master, ch);
                masterTrackId = master.id;
                state.tracks.push_back (std::move (master));
            }
            continue;
        }

        SessionTrack bus;
        bus.id = state.nextId++;
        bus.name = ch.name.isNotEmpty() ? ch.name : (ch.role == MixerRole::effect ? "FX Bus" : "Bus");
        bus.isBus = (ch.role != MixerRole::vca);
        bus.isVca = (ch.role == MixerRole::vca);
        applyChannelToTrack (bus, ch);
        if (bus.isVca) ++report.vcasCreated;
        else           ++report.busesCreated;
        state.tracks.push_back (std::move (bus));
    }

    // -------------------------------------------------------------------------
    // 4) Wire bus destinations (outputBusId) & sends (SessionSend) acyclically
    std::map<torq::uint32, torq::uint32> outputBusMap;
    for (auto& tr : state.tracks)
    {
        if (tr.isMaster || tr.isControl())
            continue;
        if (const auto dit = trackDesiredDestChannel.find (tr.id); dit != trackDesiredDestChannel.end())
        {
            if (const auto cit = dawChannelIdToTorq.find (dit->second); cit != dawChannelIdToTorq.end())
            {
                const auto destId = cit->second;
                if (destId != masterTrackId && destId != tr.id)
                {
                    auto* destTrack = state.findTrack (destId);
                    if (destTrack != nullptr && destTrack->takesBusInput()
                        && ! wouldCreateBusCycle (outputBusMap, tr.id, destId))
                    {
                        tr.outputBusId = destId;
                        outputBusMap[tr.id] = destId;
                    }
                }
            }
        }
    }

    for (auto& tr : state.tracks)
    {
        if (tr.isMaster || tr.isControl())
            continue;
        const auto sit = trackPendingSends.find (tr.id);
        if (sit == trackPendingSends.end())
            continue;

        for (const auto& s : sit->second)
        {
            if (! s.enabled || s.destinationChannelId.isEmpty())
                continue;
            const auto cit = dawChannelIdToTorq.find (s.destinationChannelId);
            if (cit == dawChannelIdToTorq.end())
                continue;
            const auto busId = cit->second;
            auto* destTrack = state.findTrack (busId);
            if (destTrack == nullptr || ! destTrack->takesBusInput() || busId == tr.id)
                continue;
            if (wouldCreateBusCycle (outputBusMap, tr.id, busId))
                continue;

            SessionSend send;
            send.busId = busId;
            send.gainDb = volumeParamToDb (s.volume, 0.0f);
            send.preFader = s.preFader;
            tr.sends.push_back (send);
        }
    }

    // -------------------------------------------------------------------------
    // 5) Audio file resolution & caching
    std::map<torq::String, AudioDocument::Snapshot> audioCache;

    auto resolveAudioFile = [&] (const torq::String& path, bool isExternal) -> torq::File
    {
        if (path.isEmpty())
            return {};

        if (! isExternal)
        {
            if (extractedDir != torq::File())
            {
                const auto candidate = resolveContainedChild (extractedDir, path);
                if (candidate.existsAsFile())
                    return candidate;
            }
            return {};
        }

        if (! options.allowExternalDiskPaths)
            return {};

        if (torq::File::isAbsolutePath (path))
        {
            torq::File abs (path);
            if (abs.existsAsFile())
                return abs;
        }
        if (sourceDir != torq::File())
        {
            const auto rel = sourceDir.getChildFile (path);
            if (rel.existsAsFile())
                return rel;
            const auto byName = sourceDir.getChildFile (torq::File (path).getFileName());
            if (byName.existsAsFile())
                return byName;
        }
        if (options.extraSampleFolder != torq::File())
        {
            const auto extra = options.extraSampleFolder.getChildFile (torq::File (path).getFileName());
            if (extra.existsAsFile())
                return extra;
        }
        return {};
    };

    auto loadAudioOnce = [&] (const torq::File& audioFile) -> AudioDocument::Snapshot
    {
        const auto key = audioFile.getFullPathName();
        if (const auto it = audioCache.find (key); it != audioCache.end())
            return it->second;

        auto loaded = AudioFileIO::load (audioFile, formats);
        if (loaded.snapshot != nullptr && loaded.error.isEmpty())
        {
            if (loaded.sampleRate > 0.0 && ! torq::exactlyEqual (loaded.sampleRate, rate))
            {
                if (auto converted = SampleRateConverter::convert (*loaded.snapshot, loaded.sampleRate, rate))
                    loaded.snapshot = std::move (converted);
            }
            audioCache[key] = loaded.snapshot;
            ++report.samplesResolved;
            return loaded.snapshot;
        }

        audioCache[key] = nullptr;
        if (loaded.error.isNotEmpty())
            report.warnings.add ("Could not decode audio file " + audioFile.getFileName() + ": " + loaded.error);
        return nullptr;
    };

    // -------------------------------------------------------------------------
    // 6) Place Audio Clips, MIDI NoteClips, and Video
    for (const auto& dc : project.clips)
    {
        if (dc.isVideo && state.video == torq::File())
        {
            const auto vf = resolveAudioFile (dc.videoPath, dc.videoExternal);
            if (vf.existsAsFile())
            {
                state.video = vf;
                state.videoStart = static_cast<double> (timeToFrame (dc.time, dc.timeUnit)) / rate;
            }
            continue;
        }

        // Find target track (or auto-create one if clip references an unknown/missing track ID)
        SessionTrack* targetTrack = nullptr;
        if (const auto it = dawTrackIdToTorq.find (dc.trackId); it != dawTrackIdToTorq.end())
            targetTrack = findTrackMut (state, it->second);

        if (dc.isNotes)
        {
            if (targetTrack == nullptr || ! targetTrack->takesNoteClips())
            {
                // If track was created as audio but carries notes (or wasn't declared), create or adapt an instrument track
                if (targetTrack != nullptr && ! targetTrack->isBus && ! targetTrack->isControl()
                    && targetTrack->clips.empty() && ! targetTrack->isInstrument)
                {
                    targetTrack->isInstrument = true;
                    targetTrack->musical = true;
                    if (report.audioTracks > 0) --report.audioTracks;
                    ++report.instrumentTracks;
                }
                else
                {
                    SessionTrack nt;
                    nt.id = state.nextId++;
                    nt.name = dc.name.isNotEmpty() ? dc.name : "Instrument";
                    nt.isInstrument = true;
                    nt.musical = true;
                    state.tracks.push_back (std::move (nt));
                    targetTrack = &state.tracks.back();
                    if (dc.trackId.isNotEmpty())
                        dawTrackIdToTorq[dc.trackId] = targetTrack->id;
                    ++report.instrumentTracks;
                }
            }

            NoteClip nc;
            nc.id = state.nextId++;
            nc.name = dc.name;
            nc.position = timeToFrame (dc.time, dc.timeUnit);
            nc.muted = ! dc.enabled;
            nc.colour = nearestTrackColour (dc.colorHex);

            const TimeUnit noteUnit = dc.notesTimeUnit;
            const double playStartInNotes = dc.hasPlayStart ? dc.playStart : 0.0;
            const auto offsetFrames = durationToFrames (0.0, std::max (0.0, playStartInNotes),
                                                        dc.hasContentTimeUnit ? dc.contentTimeUnit : noteUnit);
            nc.offset = std::max<torq::int64> (0, offsetFrames);

            torq::int64 maxNoteEnd = 0;
            int firstMidiChannel = 0;
            bool sawChannel = false;

            for (const auto& dn : dc.notes)
            {
                ClipNote cn;
                cn.pitch = std::clamp (dn.key, 0, 127);
                cn.start = durationToFrames (dc.time, dn.time, noteUnit);
                cn.length = std::max<torq::int64> (1, durationToFrames (dc.time + dn.time, dn.duration, noteUnit));
                cn.velocity = static_cast<float> (std::clamp (dn.velocity, 0.01, 1.0));
                if (! sawChannel)
                {
                    firstMidiChannel = dn.channel;
                    sawChannel = true;
                }
                maxNoteEnd = std::max (maxNoteEnd, cn.start + cn.length);
                nc.notes.push_back (cn);
            }

            nc.channel = std::clamp (firstMidiChannel + 1, 1, 16);

            if (dc.hasDuration && dc.duration > 0.0)
                nc.length = durationToFrames (dc.time, dc.duration, dc.timeUnit);
            else if (dc.hasPlayStop && dc.playStop > playStartInNotes)
                nc.length = durationToFrames (dc.time, dc.playStop - playStartInNotes,
                                              dc.hasContentTimeUnit ? dc.contentTimeUnit : noteUnit);
            else
                nc.length = std::max<torq::int64> (1, maxNoteEnd - nc.offset);

            if (dc.hasLoop && dc.loopEnd > dc.loopStart)
                nc.loopLength = std::max<torq::int64> (1, durationToFrames (dc.time, dc.loopEnd - dc.loopStart,
                                                                            dc.hasContentTimeUnit ? dc.contentTimeUnit : noteUnit));

            // Import clip-level MIDI controller / pitch bend lanes
            for (const auto& cl : dc.clipControllerLanes)
            {
                int ctrl = -1;
                if (cl.expression.equalsIgnoreCase ("pitchBend"))
                    ctrl = ControllerLane::pitchBend;
                else if (cl.expression.equalsIgnoreCase ("channelController") && cl.controller >= 0 && cl.controller <= 127)
                    ctrl = cl.controller;
                if (ctrl < 0 || cl.points.empty())
                    continue;

                ControllerLane lane;
                lane.controller = ctrl;
                addEnvelopePoints (lane.envelope, cl.points,
                    [&] (double ptTime) { return durationToFrames (dc.time, ptTime, cl.timeUnit); },
                    [&] (double ptVal) -> float
                    {
                        if (ctrl == ControllerLane::pitchBend)
                        {
                            // DAWproject pitchBend is [-1..+1] or [0..1]
                            if (ptVal < 0.0)
                                return static_cast<float> (std::clamp (ptVal * 0.5 + 0.5, 0.0, 1.0));
                            return static_cast<float> (std::clamp (ptVal, 0.0, 1.0));
                        }
                        if (ptVal > 1.0 && ptVal <= 127.0)
                            return static_cast<float> (std::clamp (ptVal / 127.0, 0.0, 1.0));
                        return static_cast<float> (std::clamp (ptVal, 0.0, 1.0));
                    });
                if (! lane.envelope.isEmpty())
                    nc.lanes.push_back (std::move (lane));
            }

            if (nc.length > 0)
            {
                targetTrack->noteClips.push_back (std::move (nc));
                ++report.noteClipsPlaced;
            }
            continue;
        }

        if (dc.isAudio)
        {
            if (targetTrack == nullptr || ! targetTrack->takesAudioClips())
            {
                SessionTrack at;
                at.id = state.nextId++;
                at.name = dc.name.isNotEmpty() ? dc.name : "Audio";
                at.isInstrument = false;
                state.tracks.push_back (std::move (at));
                targetTrack = &state.tracks.back();
                if (dc.trackId.isNotEmpty())
                    dawTrackIdToTorq[dc.trackId] = targetTrack->id;
                ++report.audioTracks;
            }

            const auto posFrames = timeToFrame (dc.time, dc.timeUnit);
            const TimeUnit cUnit = dc.hasContentTimeUnit ? dc.contentTimeUnit : TimeUnit::seconds;
            const auto offsetFrames = dc.hasPlayStart
                                        ? std::max<torq::int64> (0, durationToFrames (0.0, dc.playStart, cUnit))
                                        : 0;
            const TimeUnit fUnit = dc.hasFadeTimeUnit ? dc.fadeTimeUnit : TimeUnit::seconds;
            const auto fadeInFrames = dc.fadeInTime > 0.0 ? durationToFrames (dc.time, dc.fadeInTime, fUnit) : 0;
            const auto fadeOutFrames = dc.fadeOutTime > 0.0 ? durationToFrames (dc.time, dc.fadeOutTime, fUnit) : 0;

            torq::int64 lenFrames = 0;
            if (dc.hasDuration && dc.duration > 0.0)
                lenFrames = durationToFrames (dc.time, dc.duration, dc.timeUnit);
            else if (dc.hasPlayStop && dc.playStop > dc.playStart)
                lenFrames = durationToFrames (0.0, dc.playStop - dc.playStart, cUnit);
            else if (dc.audioDurationSec > 0.0)
                lenFrames = static_cast<torq::int64> (std::llround (dc.audioDurationSec * rate));

            const auto resolvedFile = resolveAudioFile (dc.audioPath, dc.audioExternal);
            AudioDocument::Snapshot snap;
            if (resolvedFile.existsAsFile())
                snap = loadAudioOnce (resolvedFile);

            if (snap == nullptr)
            {
                if (dc.audioPath.isNotEmpty())
                {
                    report.missingSamples.addIfNotAlreadyThere (dc.audioPath);
                    MissingAudioPlacement mp;
                    mp.trackId = targetTrack->id;
                    mp.clipName = dc.name.isNotEmpty() ? dc.name : torq::File (dc.audioPath).getFileNameWithoutExtension();
                    mp.originalPath = dc.audioPath;
                    mp.position = posFrames;
                    mp.offset = offsetFrames;
                    mp.length = lenFrames;
                    mp.fadeIn = fadeInFrames;
                    mp.fadeOut = fadeOutFrames;
                    mp.muted = ! dc.enabled;
                    mp.colour = nearestTrackColour (dc.colorHex);
                    report.missingAudioClips.push_back (std::move (mp));
                }
                continue;
            }

            const auto totalAudioFrames = snap->getNumFrames();
            if (totalAudioFrames <= 0)
                continue;

            SessionClip clip;
            clip.id = state.nextId++;
            clip.name = dc.name.isNotEmpty() ? dc.name : resolvedFile.getFileNameWithoutExtension();
            clip.source = resolvedFile;
            clip.audio = snap;
            clip.position = posFrames;
            clip.offset = std::clamp<torq::int64> (offsetFrames, 0, std::max<torq::int64> (0, totalAudioFrames - 1));
            const auto avail = std::max<torq::int64> (1, totalAudioFrames - clip.offset);
            clip.length = lenFrames > 0 ? std::min<torq::int64> (lenFrames, avail) : avail;
            clip.fadeIn = std::clamp<torq::int64> (fadeInFrames, 0, clip.length);
            clip.fadeOut = std::clamp<torq::int64> (fadeOutFrames, 0, clip.length - clip.fadeIn);
            clip.muted = ! dc.enabled;
            clip.colour = nearestTrackColour (dc.colorHex);
            clip.note = dc.comment;

            // Clip gain automation
            if (! dc.clipGainPoints.empty())
            {
                addEnvelopePoints (clip.gainEnvelope, dc.clipGainPoints,
                    [&] (double ptTime) { return durationToFrames (dc.time, ptTime, dc.clipGainTimeUnit); },
                    [&] (double ptVal) { return volumeValueToDb (ptVal, dc.clipGainUnit); });
            }

            // Warps -> TempoFollow / WarpMarkers
            if (dc.hasWarps && dc.warps.size() >= 2u && dc.warpsTimeUnit == TimeUnit::beats && dc.warpsContentTimeUnit == TimeUnit::seconds)
            {
                std::vector<SessionClip::WarpMarker> warps;
                auto sortedW = dc.warps;
                std::stable_sort (sortedW.begin(), sortedW.end(), [] (const DawWarpPoint& a, const DawWarpPoint& b)
                {
                    return a.contentTime < b.contentTime;
                });

                const double firstBeat = sortedW.front().time;
                for (const auto& wp : sortedW)
                {
                    const auto frame = std::clamp<torq::int64> (static_cast<torq::int64> (std::llround (wp.contentTime * rate)),
                                                                0, totalAudioFrames);
                    const double beat = std::max (0.0, wp.time - firstBeat);
                    if (warps.empty() || (frame > warps.back().frame && beat > warps.back().beat))
                        warps.push_back ({ frame, beat });
                }

                if (warps.size() >= 2u)
                {
                    const double spanSec = static_cast<double> (warps.back().frame - warps.front().frame) / rate;
                    const double spanBeats = warps.back().beat - warps.front().beat;
                    if (spanSec > 0.01 && spanBeats > 0.01)
                    {
                        const double inferredBpm = std::clamp ((spanBeats / spanSec) * 60.0, 20.0, 400.0);
                        clip.tempoFollow.bpm = inferredBpm;
                        clip.tempoFollow.original = snap;
                        clip.tempoFollow.warps = std::move (warps);
                        ++report.warpedClips;
                    }
                }
            }

            targetTrack->clips.push_back (std::move (clip));
            ++report.audioClipsPlaced;
        }
    }

    // -------------------------------------------------------------------------
    // 7) Markers
    for (const auto& dm : project.markers)
    {
        Marker m;
        m.start = timeToFrame (dm.time, dm.timeUnit);
        m.length = 0;
        m.name = dm.name.isNotEmpty() ? dm.name : "Marker";
        m.colour = nearestTrackColour (dm.colorHex);
        state.markers.push_back (std::move (m));
        ++report.markersImported;
    }
    MarkerEdits::sort (state.markers);

    // -------------------------------------------------------------------------
    // 8) Track & Effect Automation lanes
    for (const auto& lane : project.automationLanes)
    {
        if (lane.points.empty() || lane.targetParameterId.isEmpty())
            continue;

        const auto bit = paramBindings.find (lane.targetParameterId);
        if (bit == paramBindings.end())
            continue;

        const auto& binding = bit->second;
        auto* tr = findTrackMut (state, binding.trackId);
        if (tr == nullptr)
            continue;

        if (binding.kind == ParamBinding::TargetKind::volume)
        {
            const ParamUnit u = lane.unit != ParamUnit::unknown ? lane.unit : binding.refParam.unit;
            addEnvelopePoints (tr->volumeEnvelope, lane.points,
                [&] (double ptTime) { return timeToFrame (ptTime, lane.timeUnit); },
                [&] (double ptVal)  { return volumeValueToDb (ptVal, u); });
            if (! tr->volumeEnvelope.isEmpty())
                ++report.automationLanesImported;
        }
        else if (binding.kind == ParamBinding::TargetKind::pan)
        {
            addEnvelopePoints (tr->panEnvelope, lane.points,
                [&] (double ptTime) { return timeToFrame (ptTime, lane.timeUnit); },
                [&] (double ptVal)  { return panValueToTorq (ptVal, lane.unit, binding.refParam); });
            if (! tr->panEnvelope.isEmpty())
                ++report.automationLanesImported;
        }
        else if (binding.kind == ParamBinding::TargetKind::effectParam && binding.slotId > 0)
        {
            EffectEnvelope ee;
            ee.slotId = binding.slotId;
            ee.parameterId = binding.parameterId;
            addEnvelopePoints (ee.envelope, lane.points,
                [&] (double ptTime) { return timeToFrame (ptTime, lane.timeUnit); },
                [&] (double ptVal)
                {
                    if (binding.refParam.hasMin && binding.refParam.hasMax
                        && binding.refParam.maxVal > binding.refParam.minVal)
                    {
                        const double norm = (ptVal - binding.refParam.minVal) / (binding.refParam.maxVal - binding.refParam.minVal);
                        return static_cast<float> (std::clamp (norm, 0.0, 1.0));
                    }
                    return static_cast<float> (std::clamp (ptVal, 0.0, 1.0));
                });
            if (! ee.envelope.isEmpty())
            {
                tr->effectEnvelopes.push_back (std::move (ee));
                ++report.automationLanesImported;
            }
        }
    }

    out.loaded.state = std::move (state);
    out.loaded.missing = report.missingSamples;
    return out;
}

//==============================================================================
// Full disk import pipeline

Result importFile (const torq::File& file,
                   torq::AudioFormatManager& formats,
                   const Options& options)
{
    Result out;
    if (! file.existsAsFile())
    {
        out.loaded.error = "File does not exist: " + file.getFullPathName();
        return out;
    }

    torq::MemoryBlock zipData;
    if (! file.loadFileAsData (zipData) || zipData.getSize() == 0)
    {
        out.loaded.error = "Could not read .dawproject file: " + file.getFileName();
        return out;
    }

    const std::span<const uint8_t> zipSpan (static_cast<const uint8_t*> (zipData.getData()), zipData.getSize());
    auto parsed = parseArchiveBuffer (zipSpan);
    if (! parsed.ok())
    {
        out.loaded.error = parsed.error;
        return out;
    }

    // Extract embedded audio/media files if any exist in the archive
    torq::File extractDir = options.extractFolder;
    if (! parsed.embeddedAudioPaths.isEmpty())
    {
        if (extractDir == torq::File())
        {
            const auto tempRoot = torq::File::getSpecialLocation (torq::File::tempDirectory)
                                    .getChildFile ("Torqwave_DAWproject");
            const auto stem = torq::File::createLegalFileName (file.getFileNameWithoutExtension());
            const auto hash = torq::String::toHexString (static_cast<uint32_t> (file.getFullPathName().hashCode()));
            extractDir = tempRoot.getChildFile (stem + "_" + hash);
        }

        extractDir.createDirectory();

        std::string err;
        if (auto archive = tq::ZipArchive::open (zipSpan, &err))
        {
            const auto& entries = archive->entries();
            uint64_t extractedTotal = 0;
            for (size_t i = 0; i < entries.size(); ++i)
            {
                const auto& e = entries[i];
                if (e.isSymbolicLink || e.name.empty() || e.name.back() == '/')
                    continue;
                if (! isSafeRelativeArchivePath (e.name))
                    continue;
                const auto norm = normalizeArchivePath (torq::String (e.name));
                if (norm.equalsIgnoreCase ("project.xml") || norm.equalsIgnoreCase ("metadata.xml"))
                    continue;

                if (auto data = archive->extract (i, &err))
                {
                    const uint64_t sz = static_cast<uint64_t> (data->size());
                    if (sz > maxZipTotalBytes || extractedTotal > maxZipTotalBytes - sz)
                        break;
                    extractedTotal += sz;
                    const auto target = resolveContainedChild (extractDir, norm);
                    if (target == torq::File())
                        continue;
                    target.getParentDirectory().createDirectory();
                    target.replaceWithData (data->data(), data->size());
                }
            }
        }
    }

    return buildSession (parsed.project,
                         parsed.embeddedStates,
                         extractDir,
                         file.getParentDirectory(),
                         formats,
                         options);
}

//==============================================================================
// Missing external sample relinker

RelinkResult relinkMissingSamples (SessionState& state,
                                   torq::AudioFormatManager& formats,
                                   const torq::File& searchFolder,
                                   Report& report)
{
    RelinkResult res;
    if (! searchFolder.exists() || report.missingAudioClips.empty())
    {
        res.stillMissing = report.missingSamples;
        return res;
    }

    std::map<torq::String, torq::File> byFileName;
    if (searchFolder.isDirectory())
    {
        for (const auto& f : searchFolder.findChildFiles (torq::File::findFiles, true))
            byFileName.try_emplace (f.getFileName().toLowerCase(), f);
    }
    else if (searchFolder.existsAsFile())
    {
        byFileName[searchFolder.getFileName().toLowerCase()] = searchFolder;
    }

    const double rate = (state.sampleRate > 8000.0 && state.sampleRate <= 768000.0) ? state.sampleRate : 48000.0;
    std::map<torq::String, AudioDocument::Snapshot> cache;

    auto loadOnce = [&] (const torq::File& f) -> AudioDocument::Snapshot
    {
        const auto k = f.getFullPathName();
        if (const auto it = cache.find (k); it != cache.end())
            return it->second;
        auto loaded = AudioFileIO::load (f, formats);
        if (loaded.snapshot != nullptr && loaded.error.isEmpty())
        {
            if (loaded.sampleRate > 0.0 && ! torq::exactlyEqual (loaded.sampleRate, rate))
                if (auto conv = SampleRateConverter::convert (*loaded.snapshot, loaded.sampleRate, rate))
                    loaded.snapshot = std::move (conv);
            cache[k] = loaded.snapshot;
            return loaded.snapshot;
        }
        cache[k] = nullptr;
        return nullptr;
    };

    std::vector<MissingAudioPlacement> remaining;
    torq::StringArray remainingNames;

    for (const auto& mp : report.missingAudioClips)
    {
        const auto leaf = torq::File (mp.originalPath.replaceCharacter ('\\', '/')).getFileName().toLowerCase();
        const auto it = byFileName.find (leaf);
        auto* tr = findTrackMut (state, mp.trackId);
        AudioDocument::Snapshot snap = (it != byFileName.end() && tr != nullptr && tr->takesAudioClips())
                                         ? loadOnce (it->second)
                                         : nullptr;

        if (snap == nullptr || snap->getNumFrames() <= 0)
        {
            remaining.push_back (mp);
            remainingNames.addIfNotAlreadyThere (mp.originalPath);
            continue;
        }

        const auto total = snap->getNumFrames();
        SessionClip clip;
        clip.id = state.nextId++;
        clip.name = mp.clipName;
        clip.source = it->second;
        clip.audio = snap;
        clip.position = std::max<torq::int64> (0, mp.position);
        clip.offset = std::clamp<torq::int64> (mp.offset, 0, std::max<torq::int64> (0, total - 1));
        const auto avail = std::max<torq::int64> (1, total - clip.offset);
        clip.length = mp.length > 0 ? std::min<torq::int64> (mp.length, avail) : avail;
        clip.fadeIn = std::clamp<torq::int64> (mp.fadeIn, 0, clip.length);
        clip.fadeOut = std::clamp<torq::int64> (mp.fadeOut, 0, clip.length - clip.fadeIn);
        clip.muted = mp.muted;
        clip.colour = mp.colour;

        tr->clips.push_back (std::move (clip));
        ++res.clipsRelinked;
        ++report.audioClipsPlaced;
        ++report.samplesResolved;
    }

    report.missingAudioClips = std::move (remaining);
    report.missingSamples = remainingNames;
    res.stillMissing = remainingNames;
    return res;
}
} // namespace DawProjectImport
