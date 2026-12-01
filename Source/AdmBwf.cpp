#include "AdmBwf.h"
#include "AudioEdits.h"
#include "Loudness.h"
#include "SampleRateConverter.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <map>
#include <sstream>

namespace AdmBwf
{
namespace
{
    inline void writeLE16 (uint8_t* p, uint16_t v) noexcept
    {
        p[0] = (uint8_t) (v & 0xffu);
        p[1] = (uint8_t) ((v >> 8) & 0xffu);
    }

    inline void writeLE32 (uint8_t* p, uint32_t v) noexcept
    {
        p[0] = (uint8_t) (v & 0xffu);
        p[1] = (uint8_t) ((v >> 8) & 0xffu);
        p[2] = (uint8_t) ((v >> 16) & 0xffu);
        p[3] = (uint8_t) ((v >> 24) & 0xffu);
    }

    inline void writeLE64 (uint8_t* p, uint64_t v) noexcept
    {
        writeLE32 (p, (uint32_t) (v & 0xffffffffull));
        writeLE32 (p + 4, (uint32_t) ((v >> 32) & 0xffffffffull));
    }

    inline uint16_t readLE16 (const uint8_t* p) noexcept
    {
        return (uint16_t) ((uint16_t) p[0] | ((uint16_t) p[1] << 8));
    }

    inline uint32_t readLE32 (const uint8_t* p) noexcept
    {
        return (uint32_t) p[0] | ((uint32_t) p[1] << 8) | ((uint32_t) p[2] << 16) | ((uint32_t) p[3] << 24);
    }

    inline uint64_t readLE64 (const uint8_t* p) noexcept
    {
        return (uint64_t) readLE32 (p) | ((uint64_t) readLE32 (p + 4) << 32);
    }

    torq::String escapeXml (const torq::String& s)
    {
        std::string out;
        const std::string raw = s.toStdString();
        out.reserve (raw.size() + 16);
        for (char c : raw)
        {
            switch (c)
            {
                case '&':  out += "&amp;"; break;
                case '<':  out += "&lt;"; break;
                case '>':  out += "&gt;"; break;
                case '"':  out += "&quot;"; break;
                case '\'': out += "&apos;"; break;
                default:
                    if ((unsigned char) c >= 0x20 || c == '\t' || c == '\n')
                        out.push_back (c);
                    break;
            }
        }
        return torq::String (out);
    }

    torq::String hexId (const char* prefix, uint32_t value, int hexDigits)
    {
        char buf[32];
        std::snprintf (buf, sizeof (buf), "%s%0*x", prefix, hexDigits, value);
        return torq::String (buf);
    }

    torq::String formatCoord (float v)
    {
        const float clamped = torq::jlimit (-1.0f, 1.0f, std::isfinite (v) ? v : 0.0f);
        char buf[32];
        std::snprintf (buf, sizeof (buf), "%.4f", (double) clamped);
        return torq::String (buf);
    }

    torq::String formatUnit (float v)
    {
        const float clamped = torq::jlimit (0.0f, 1.0f, std::isfinite (v) ? v : 0.0f);
        char buf[32];
        std::snprintf (buf, sizeof (buf), "%.4f", (double) clamped);
        return torq::String (buf);
    }

    // Standard ITU-R BS.2094 / Dolby Atmos 7.1.2 bed channel definitions
    struct BedChannelDef
    {
        const char* channelId;
        const char* streamId;
        const char* trackId;
        const char* name;
        const char* speakerLabel;
        float x, y, z;
        bool isLfe;
    };

    static constexpr BedChannelDef kBed712[bedChannels] = {
        { "AC_00010001", "AS_00010001", "AT_00010001_01", "RoomCentricLeft",              "M+030", -1.0f,  1.0f,  0.0f, false },
        { "AC_00010002", "AS_00010002", "AT_00010002_01", "RoomCentricRight",             "M-030",  1.0f,  1.0f,  0.0f, false },
        { "AC_00010003", "AS_00010003", "AT_00010003_01", "RoomCentricCenter",            "M+000",  0.0f,  1.0f,  0.0f, false },
        { "AC_00010004", "AS_00010004", "AT_00010004_01", "RoomCentricLFE",               "LFE1",  -1.0f,  1.0f, -1.0f, true  },
        { "AC_0001000a", "AS_0001000a", "AT_0001000a_01", "RoomCentricLeftSideSurround",  "M+090", -1.0f,  0.0f,  0.0f, false },
        { "AC_0001000b", "AS_0001000b", "AT_0001000b_01", "RoomCentricRightSideSurround", "M-090",  1.0f,  0.0f,  0.0f, false },
        { "AC_00010005", "AS_00010005", "AT_00010005_01", "RoomCentricLeftRearSurround",  "M+135", -1.0f, -1.0f,  0.0f, false },
        { "AC_00010006", "AS_00010006", "AT_00010006_01", "RoomCentricRightRearSurround", "M-135",  1.0f, -1.0f,  0.0f, false },
        { "AC_00010010", "AS_00010010", "AT_00010010_01", "RoomCentricLeftTopMiddle",     "U+090", -1.0f,  0.0f,  1.0f, false },
        { "AC_00010011", "AS_00010011", "AT_00010011_01", "RoomCentricRightTopMiddle",    "U-090",  1.0f,  0.0f,  1.0f, false }
    };

    std::vector<uint8_t> buildBextChunk (const torq::String& description,
                                         const torq::String& originator,
                                         uint64_t timeReference)
    {
        // EBU Tech 3285 v1 bext payload = 602 bytes
        std::vector<uint8_t> p (602, 0);
        auto copyStr = [&] (size_t off, size_t maxLen, const torq::String& s)
        {
            const std::string raw = s.toStdString();
            const size_t n = std::min (raw.size(), maxLen);
            if (n > 0)
                std::memcpy (p.data() + off, raw.data(), n);
        };

        copyStr (0, 256, description);
        copyStr (256, 32, originator);
        copyStr (288, 32, "TORQWAVE-ADM-BWF");

        std::time_t now = std::time (nullptr);
        std::tm tmBuf {};
       #if defined(_WIN32)
        gmtime_s (&tmBuf, &now);
       #else
        gmtime_r (&now, &tmBuf);
       #endif
        char dateStr[16], timeStr[16];
        std::snprintf (dateStr, sizeof (dateStr), "%04d-%02d-%02d", tmBuf.tm_year + 1900, tmBuf.tm_mon + 1, tmBuf.tm_mday);
        std::snprintf (timeStr, sizeof (timeStr), "%02d:%02d:%02d", tmBuf.tm_hour, tmBuf.tm_min, tmBuf.tm_sec);
        copyStr (320, 10, dateStr);
        copyStr (330, 8, timeStr);

        writeLE32 (p.data() + 338, (uint32_t) (timeReference & 0xffffffffull));
        writeLE32 (p.data() + 342, (uint32_t) ((timeReference >> 32) & 0xffffffffull));
        writeLE16 (p.data() + 346, 1);   // BWF version 1
        return p;
    }

    bool samePos (const BlockKeyframe& a, const BlockKeyframe& b) noexcept
    {
        return std::abs (a.x - b.x) < 5.0e-4f
            && std::abs (a.y - b.y) < 5.0e-4f
            && std::abs (a.z - b.z) < 5.0e-4f
            && std::abs (a.size - b.size) < 5.0e-4f;
    }

    // Thin consecutive identical keyframes into contiguous duration spans
    std::vector<BlockKeyframe> sampleObjectKeyframes (const SessionTrack& track,
                                                      bool isStereo,
                                                      bool rightSide,
                                                      torq::Range<torq::int64> range,
                                                      double sessionSampleRate,
                                                      double stepSec)
    {
        const double totalSec = (double) torq::jmax ((torq::int64) 1, range.getLength()) / torq::jmax (1.0, sessionSampleRate);
        const bool animated = track.readsAutomation() && track.hasSurroundAutomation();

        auto evalAt = [&] (torq::int64 frame) -> BlockKeyframe
        {
            const auto pan = track.surroundPanAt (frame);
            SpatialRenderer::Vec3 v { pan.x, pan.y, pan.z };
            if (isStereo)
            {
                const auto [l, r] = SpatialRenderer::stereoObjectPositions (pan);
                v = rightSide ? r : l;
            }
            BlockKeyframe k;
            k.x = v.x;
            k.y = v.y;
            k.z = v.z;
            k.size = pan.size;
            k.gain = 1.0f;
            return k;
        };

        if (! animated)
        {
            auto k = evalAt (range.getStart());
            k.rtimeSec = 0.0;
            k.durationSec = totalSec;
            return { k };
        }

        const double step = torq::jlimit (0.010, 1.0, stepSec);
        const int numSteps = torq::jmax (1, (int) std::ceil (totalSec / step));
        std::vector<BlockKeyframe> out;
        out.reserve ((size_t) numSteps);

        for (int s = 0; s < numSteps; ++s)
        {
            const double t0 = (double) s * step;
            const double t1 = torq::jmin (totalSec, (double) (s + 1) * step);
            if (t1 <= t0 + 1.0e-7)
                break;

            const auto frame = range.getStart() + (torq::int64) std::llround (t0 * sessionSampleRate);
            auto k = evalAt (frame);
            k.rtimeSec = t0;
            k.durationSec = t1 - t0;

            if (! out.empty() && samePos (out.back(), k))
                out.back().durationSec = t1 - out.back().rtimeSec;
            else
                out.push_back (k);
        }

        if (out.empty())
        {
            auto k = evalAt (range.getStart());
            k.rtimeSec = 0.0;
            k.durationSec = totalSec;
            out.push_back (k);
        }
        return out;
    }

    // Polar (azimuth deg, elevation deg, distance) -> ADM Cartesian (X, Y, Z)
    SpatialRenderer::Vec3 polarToCartesian (float azDeg, float elDeg, float dist) noexcept
    {
        const float az = torq::degreesToRadians (azDeg);
        const float el = torq::degreesToRadians (elDeg);
        const float d = torq::jlimit (0.0f, 1.0f, std::isfinite (dist) ? dist : 1.0f);
        const float ce = std::cos (el);
        return {
            torq::jlimit (-1.0f, 1.0f, -std::sin (az) * ce * d),
            torq::jlimit (-1.0f, 1.0f,  std::cos (az) * ce * d),
            torq::jlimit (-1.0f, 1.0f,  std::sin (el) * d)
        };
    }

    // Parse axml XML into ValidationReport + optional parsed object trajectories
    struct ParsedAxml
    {
        bool ok = false;
        torq::String programmeName;
        bool hasLoudness = false;
        double integratedLoudness = -HUGE_VAL;
        double maxTruePeak = -HUGE_VAL;
        int bedChannels = 0;
        int objectChannels = 0;

        struct ParsedChannel
        {
            torq::String id;
            torq::String name;
            torq::String typeLabel;      // "0001" DirectSpeakers, "0003" Objects
            std::vector<BlockKeyframe> blocks;
        };

        struct ParsedTrackUid
        {
            torq::String uid;
            torq::String trackFormatRef;
            torq::String packFormatRef;
        };

        std::map<torq::String, ParsedChannel> channels;             // by AC_...
        std::map<torq::String, torq::String> streamToChannel;       // AS_... -> AC_...
        std::map<torq::String, torq::String> trackToStream;         // AT_... -> AS_...
        std::map<torq::String, ParsedTrackUid> trackUids;           // ATU_... -> refs
        std::map<torq::String, torq::String> objectNames;           // ATU_... -> AO name
        std::map<torq::String, BinauralMode> objectBinaural;        // ATU_... -> binaural mode
        torq::StringArray errors;
        torq::StringArray warnings;
    };

    const torq::XmlElement* findDescendantByLocalName (const torq::XmlElement& el, const torq::String& localName)
    {
        auto matches = [&] (const torq::String& tag)
        {
            if (tag == localName) return true;
            const int colon = tag.lastIndexOfChar (':');
            return colon >= 0 && tag.substring (colon + 1) == localName;
        };

        if (matches (el.getTagName()))
            return &el;

        for (auto* child : el.getChildIterator())
            if (const auto* found = findDescendantByLocalName (*child, localName))
                return found;

        return nullptr;
    }

    torq::String localTagName (const torq::XmlElement& el)
    {
        const auto tag = el.getTagName();
        const int colon = tag.lastIndexOfChar (':');
        return colon >= 0 ? tag.substring (colon + 1) : tag;
    }

    ParsedAxml parseAxmlString (const torq::String& xmlStr)
    {
        ParsedAxml out;
        if (xmlStr.isEmpty() || xmlStr.length() > 32 * 1024 * 1024)
        {
            out.errors.add ("axml chunk is empty or exceeds 32 MB limit.");
            return out;
        }

        auto doc = torq::parseXML (xmlStr);
        if (doc == nullptr)
        {
            out.errors.add ("axml chunk is not valid XML.");
            return out;
        }

        const auto* afe = findDescendantByLocalName (*doc, "audioFormatExtended");
        if (afe == nullptr)
        {
            out.errors.add ("axml missing <audioFormatExtended> root element.");
            return out;
        }

        int numProgrammes = 0;
        int numObjects = 0;

        for (auto* child : afe->getChildIterator())
        {
            const auto tag = localTagName (*child);

            if (tag == "audioProgramme")
            {
                ++numProgrammes;
                if (out.programmeName.isEmpty())
                    out.programmeName = child->getStringAttribute ("audioProgrammeName");

                if (const auto* lm = findDescendantByLocalName (*child, "loudnessMetadata"))
                {
                    if (const auto* il = findDescendantByLocalName (*lm, "integratedLoudness"))
                    {
                        out.integratedLoudness = il->getAllSubText().trim().getDoubleValue();
                        out.hasLoudness = true;
                    }
                    if (const auto* tp = findDescendantByLocalName (*lm, "maxTruePeak"))
                        out.maxTruePeak = tp->getAllSubText().trim().getDoubleValue();
                }
            }
            else if (tag == "audioObject")
            {
                ++numObjects;
                const auto objName = child->getStringAttribute ("audioObjectName");
                BinauralMode bm = BinauralMode::mid;

                for (auto* sub : child->getChildIterator())
                {
                    const auto st = localTagName (*sub);
                    if (st == "audioObjectLabel")
                    {
                        const auto txt = sub->getAllSubText().trim();
                        if (txt.startsWithIgnoreCase ("binaural:"))
                            if (const auto parsed = binauralModeNamed (txt.fromFirstOccurrenceOf (":", false, false)))
                                bm = *parsed;
                    }
                }

                for (auto* sub : child->getChildIterator())
                {
                    if (localTagName (*sub) == "audioTrackUIDRef")
                    {
                        const auto uid = sub->getAllSubText().trim();
                        if (uid.isNotEmpty())
                        {
                            out.objectNames[uid] = objName;
                            out.objectBinaural[uid] = bm;
                        }
                    }
                }
            }
            else if (tag == "audioChannelFormat")
            {
                ParsedAxml::ParsedChannel ch;
                ch.id = child->getStringAttribute ("audioChannelFormatID");
                ch.name = child->getStringAttribute ("audioChannelFormatName");
                ch.typeLabel = child->getStringAttribute ("typeLabel");
                if (ch.typeLabel.isEmpty())
                {
                    const auto td = child->getStringAttribute ("typeDefinition");
                    if (td.equalsIgnoreCase ("DirectSpeakers")) ch.typeLabel = "0001";
                    else if (td.equalsIgnoreCase ("Objects"))   ch.typeLabel = "0003";
                }

                double lastRtime = -1.0;
                for (auto* blk : child->getChildIterator())
                {
                    if (localTagName (*blk) != "audioBlockFormat")
                        continue;

                    BlockKeyframe k;
                    if (const auto rt = parseAdmTime (blk->getStringAttribute ("rtime")))
                        k.rtimeSec = *rt;
                    if (const auto dur = parseAdmTime (blk->getStringAttribute ("duration")))
                        k.durationSec = *dur;

                    if (lastRtime >= 0.0 && k.rtimeSec + 1.0e-5 < lastRtime)
                        out.warnings.add ("Non-monotonic rtime in " + ch.id);
                    lastRtime = k.rtimeSec;

                    bool cartesian = false;
                    bool hasAz = false, hasEl = false, hasDist = false;
                    float az = 0.0f, el = 0.0f, dist = 1.0f;
                    float cx = 0.0f, cy = 1.0f, cz = 0.0f;
                    float w = 0.0f, d = 0.0f, h = 0.0f;

                    for (auto* prop : blk->getChildIterator())
                    {
                        const auto pt = localTagName (*prop);
                        if (pt == "cartesian")
                        {
                            cartesian = prop->getAllSubText().trim().getIntValue() != 0;
                        }
                        else if (pt == "position")
                        {
                            const auto coord = prop->getStringAttribute ("coordinate");
                            const float val = (float) prop->getAllSubText().trim().getDoubleValue();
                            if (! std::isfinite (val)) continue;

                            if (coord == "X") { cx = val; cartesian = true; }
                            else if (coord == "Y") { cy = val; cartesian = true; }
                            else if (coord == "Z") { cz = val; cartesian = true; }
                            else if (coord == "azimuth")   { az = val; hasAz = true; }
                            else if (coord == "elevation") { el = val; hasEl = true; }
                            else if (coord == "distance")  { dist = val; hasDist = true; }
                        }
                        else if (pt == "width")  w = (float) prop->getAllSubText().trim().getDoubleValue();
                        else if (pt == "depth")  d = (float) prop->getAllSubText().trim().getDoubleValue();
                        else if (pt == "height") h = (float) prop->getAllSubText().trim().getDoubleValue();
                        else if (pt == "gain")   k.gain = (float) prop->getAllSubText().trim().getDoubleValue();
                    }

                    if (! cartesian && (hasAz || hasEl || hasDist))
                    {
                        const auto v = polarToCartesian (az, el, dist);
                        cx = v.x; cy = v.y; cz = v.z;
                    }

                    k.x = torq::jlimit (-1.0f, 1.0f, std::isfinite (cx) ? cx : 0.0f);
                    k.y = torq::jlimit (-1.0f, 1.0f, std::isfinite (cy) ? cy : 1.0f);
                    k.z = torq::jlimit (-1.0f, 1.0f, std::isfinite (cz) ? cz : 0.0f);
                    const float maxDim = torq::jmax (w, torq::jmax (d, h));
                    k.size = torq::jlimit (0.0f, 1.0f, std::isfinite (maxDim) ? maxDim : 0.0f);
                    ch.blocks.push_back (k);

                    if (ch.blocks.size() >= 65536)
                        break;
                }

                if (ch.typeLabel == "0001") ++out.bedChannels;
                else if (ch.typeLabel == "0003") ++out.objectChannels;

                if (ch.id.isNotEmpty())
                    out.channels[ch.id] = std::move (ch);
            }
            else if (tag == "audioStreamFormat")
            {
                const auto id = child->getStringAttribute ("audioStreamFormatID");
                if (const auto* ref = findDescendantByLocalName (*child, "audioChannelFormatIDRef"))
                    if (id.isNotEmpty())
                        out.streamToChannel[id] = ref->getAllSubText().trim();
            }
            else if (tag == "audioTrackFormat")
            {
                const auto id = child->getStringAttribute ("audioTrackFormatID");
                if (const auto* ref = findDescendantByLocalName (*child, "audioStreamFormatIDRef"))
                    if (id.isNotEmpty())
                        out.trackToStream[id] = ref->getAllSubText().trim();
            }
            else if (tag == "audioTrackUID")
            {
                ParsedAxml::ParsedTrackUid u;
                u.uid = child->getStringAttribute ("UID");
                if (const auto* tf = findDescendantByLocalName (*child, "audioTrackFormatIDRef"))
                    u.trackFormatRef = tf->getAllSubText().trim();
                if (const auto* pf = findDescendantByLocalName (*child, "audioPackFormatIDRef"))
                    u.packFormatRef = pf->getAllSubText().trim();
                if (u.uid.isNotEmpty())
                    out.trackUids[u.uid] = std::move (u);
            }
        }

        if (numProgrammes == 0)
            out.errors.add ("axml contains no <audioProgramme>.");
        if (numObjects == 0)
            out.errors.add ("axml contains no <audioObject>.");

        out.ok = out.errors.isEmpty();
        return out;
    }
}

//==============================================================================
torq::String formatAdmTime (double seconds)
{
    const double clamped = torq::jmax (0.0, std::isfinite (seconds) ? seconds : 0.0);
    const uint64_t totalSub = (uint64_t) std::llround (clamped * 100000.0);
    const uint64_t sub = totalSub % 100000ull;
    const uint64_t totalSec = totalSub / 100000ull;
    const uint64_t sec = totalSec % 60ull;
    const uint64_t min = (totalSec / 60ull) % 60ull;
    const uint64_t hrs = totalSec / 3600ull;

    char buf[40];
    std::snprintf (buf, sizeof (buf), "%02llu:%02llu:%02llu.%05llu",
                   (unsigned long long) hrs, (unsigned long long) min,
                   (unsigned long long) sec, (unsigned long long) sub);
    return torq::String (buf);
}

std::optional<double> parseAdmTime (const torq::String& text)
{
    const auto trimmed = text.trim();
    if (trimmed.isEmpty())
        return std::nullopt;

    // Strip optional sample-rate suffix (e.g. "00:00:01.00000S48000")
    const int sPos = trimmed.indexOfChar ('S');
    const auto core = sPos >= 0 ? trimmed.substring (0, sPos) : trimmed;

    const int c1 = core.indexOfChar (':');
    if (c1 < 0)
        return std::nullopt;
    const int c2 = core.indexOfChar (c1 + 1, ':');
    if (c2 < 0)
        return std::nullopt;

    const double h = core.substring (0, c1).getDoubleValue();
    const double m = core.substring (c1 + 1, c2).getDoubleValue();
    const double s = core.substring (c2 + 1).getDoubleValue();
    if (! std::isfinite (h) || ! std::isfinite (m) || ! std::isfinite (s) || h < 0.0 || m < 0.0 || s < 0.0)
        return std::nullopt;

    return h * 3600.0 + m * 60.0 + s;
}

torq::String buildAxml (const Metadata& meta, std::vector<ChnaEntry>& outChna)
{
    outChna.clear();
    const int sr = torq::jmax (1, meta.sampleRate);
    const double totalSec = (double) meta.numFrames / (double) sr;
    const auto endStr = formatAdmTime (totalSec);

    std::ostringstream xml;
    xml << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n";
    xml << "<ebuCoreMain xmlns:dc=\"http://purl.org/dc/elements/1.1/\" xmlns=\"urn:ebu:metadata-schema:ebuCore_2016\" xml:lang=\"en\">\n";
    xml << "  <coreMetadata>\n";
    xml << "    <format>\n";
    xml << "      <audioFormatExtended version=\"ITU-R_BS.2076-2\">\n";
    xml << "        <profileList>\n";
    xml << "          <profile profileName=\"Dolby Atmos Master ADM Profile\" profileVersion=\"1\" profileLevel=\"1\">ITU-R BS.2076-2</profile>\n";
    xml << "        </profileList>\n";

    // Build Content / Object / Pack / Channel / Stream / Track / UID sections
    std::ostringstream progRefs, contents, objects, packs, channels, streams, tracks, uids;
    uint32_t nextUid = 1;
    uint32_t nextContentId = 0x1001;
    uint32_t nextObjectId  = 0x1001;
    uint32_t nextObjFmt    = 0x1001;

    // 1. Optional 7.1.2 Bed (channels 1..10)
    if (meta.hasBed712)
    {
        const auto acoId = hexId ("ACO_", nextContentId++, 4);
        const auto aoId  = hexId ("AO_",  nextObjectId++, 4);
        const torq::String bedPackId = "AP_00011001";

        progRefs << "          <audioContentIDRef>" << acoId.toStdString() << "</audioContentIDRef>\n";

        contents << "        <audioContent audioContentID=\"" << acoId.toStdString() << "\" audioContentName=\"7.1.2 Bed\">\n"
                 << "          <audioObjectIDRef>" << aoId.toStdString() << "</audioObjectIDRef>\n"
                 << "          <loudnessMetadata/>\n"
                 << "          <dialogue mixedContentKind=\"2\">2</dialogue>\n"
                 << "        </audioContent>\n";

        objects << "        <audioObject audioObjectID=\"" << aoId.toStdString()
                << "\" audioObjectName=\"7.1.2 Bed\" start=\"00:00:00.00000\" duration=\"" << endStr.toStdString()
                << "\" interact=\"0\">\n"
                << "          <audioObjectLabel language=\"en\">binaural:" << binauralModeName (meta.bedBinauralMode).toStdString() << "</audioObjectLabel>\n"
                << "          <audioPackFormatIDRef>" << bedPackId.toStdString() << "</audioPackFormatIDRef>\n";

        packs << "        <audioPackFormat audioPackFormatID=\"" << bedPackId.toStdString()
              << "\" audioPackFormatName=\"7.1.2 Bed\" typeLabel=\"0001\" typeDefinition=\"DirectSpeakers\">\n";

        for (int ch = 0; ch < bedChannels; ++ch)
        {
            const auto& def = kBed712[ch];
            const auto atuId = hexId ("ATU_", nextUid++, 8);

            objects << "          <audioTrackUIDRef>" << atuId.toStdString() << "</audioTrackUIDRef>\n";
            packs   << "          <audioChannelFormatIDRef>" << def.channelId << "</audioChannelFormatIDRef>\n";

            channels << "        <audioChannelFormat audioChannelFormatID=\"" << def.channelId
                     << "\" audioChannelFormatName=\"" << def.name
                     << "\" typeLabel=\"0001\" typeDefinition=\"DirectSpeakers\">\n";
            if (def.isLfe)
                channels << "          <frequency typeDefinition=\"lowPass\">120</frequency>\n";
            channels << "          <audioBlockFormat audioBlockFormatID=\"AB_" << (def.channelId + 3) << "_00000001\">\n"
                     << "            <speakerLabel>" << def.speakerLabel << "</speakerLabel>\n"
                     << "            <cartesian>1</cartesian>\n"
                     << "            <position coordinate=\"X\">" << formatCoord (def.x).toStdString() << "</position>\n"
                     << "            <position coordinate=\"Y\">" << formatCoord (def.y).toStdString() << "</position>\n"
                     << "            <position coordinate=\"Z\">" << formatCoord (def.z).toStdString() << "</position>\n"
                     << "          </audioBlockFormat>\n"
                     << "        </audioChannelFormat>\n";

            streams << "        <audioStreamFormat audioStreamFormatID=\"" << def.streamId
                    << "\" audioStreamFormatName=\"PCM_" << def.name
                    << "\" formatLabel=\"0001\" formatDefinition=\"PCM\">\n"
                    << "          <audioChannelFormatIDRef>" << def.channelId << "</audioChannelFormatIDRef>\n"
                    << "          <audioPackFormatIDRef>" << bedPackId.toStdString() << "</audioPackFormatIDRef>\n"
                    << "          <audioTrackFormatIDRef>" << def.trackId << "</audioTrackFormatIDRef>\n"
                    << "        </audioStreamFormat>\n";

            tracks << "        <audioTrackFormat audioTrackFormatID=\"" << def.trackId
                   << "\" audioTrackFormatName=\"PCM_" << def.name
                   << "\" formatLabel=\"0001\" formatDefinition=\"PCM\">\n"
                   << "          <audioStreamFormatIDRef>" << def.streamId << "</audioStreamFormatIDRef>\n"
                   << "        </audioTrackFormat>\n";

            uids << "        <audioTrackUID UID=\"" << atuId.toStdString()
                 << "\" sampleRate=\"" << sr << "\" bitDepth=\"" << meta.bitsPerSample << "\">\n"
                 << "          <audioTrackFormatIDRef>" << def.trackId << "</audioTrackFormatIDRef>\n"
                 << "          <audioPackFormatIDRef>" << bedPackId.toStdString() << "</audioPackFormatIDRef>\n"
                 << "        </audioTrackUID>\n";

            outChna.push_back ({ (uint16_t) (ch + 1), atuId, def.trackId, bedPackId });
        }

        objects << "        </audioObject>\n";
        packs   << "        </audioPackFormat>\n";
    }

    // 2. Dynamic 3D Object tracks (mono or stereo-linked pairs)
    for (const auto& obj : meta.objects)
    {
        const auto safeName = escapeXml (obj.name.isNotEmpty() ? obj.name : "Object");
        const auto acoId = hexId ("ACO_", nextContentId++, 4);
        const auto aoId  = hexId ("AO_",  nextObjectId++, 4);
        const auto packId = hexId ("AP_0003", nextObjFmt, 4);

        progRefs << "          <audioContentIDRef>" << acoId.toStdString() << "</audioContentIDRef>\n";

        contents << "        <audioContent audioContentID=\"" << acoId.toStdString()
                 << "\" audioContentName=\"" << safeName.toStdString() << "\">\n"
                 << "          <audioObjectIDRef>" << aoId.toStdString() << "</audioObjectIDRef>\n"
                 << "          <loudnessMetadata/>\n"
                 << "          <dialogue mixedContentKind=\"2\">2</dialogue>\n"
                 << "        </audioContent>\n";

        objects << "        <audioObject audioObjectID=\"" << aoId.toStdString()
                << "\" audioObjectName=\"" << safeName.toStdString()
                << "\" start=\"00:00:00.00000\" duration=\"" << endStr.toStdString()
                << "\" interact=\"0\">\n"
                << "          <audioObjectLabel language=\"en\">binaural:" << binauralModeName (obj.binauralMode).toStdString() << "</audioObjectLabel>\n"
                << "          <audioPackFormatIDRef>" << packId.toStdString() << "</audioPackFormatIDRef>\n";

        packs << "        <audioPackFormat audioPackFormatID=\"" << packId.toStdString()
              << "\" audioPackFormatName=\"" << safeName.toStdString()
              << "\" typeLabel=\"0003\" typeDefinition=\"Objects\">\n";

        const int sides = obj.isStereoPair ? 2 : 1;
        for (int s = 0; s < sides; ++s)
        {
            const uint32_t chNum = nextObjFmt++;
            const auto acId  = hexId ("AC_0003", chNum, 4);
            const auto asId  = hexId ("AS_0003", chNum, 4);
            const auto atId  = hexId ("AT_0003", chNum, 4) + "_01";
            const auto atuId = hexId ("ATU_", nextUid++, 8);
            const auto chName = obj.isStereoPair ? (safeName + (s == 0 ? " L" : " R")) : safeName;
            const auto& kfs = (s == 0) ? obj.keyframesL : obj.keyframesR;

            objects << "          <audioTrackUIDRef>" << atuId.toStdString() << "</audioTrackUIDRef>\n";
            packs   << "          <audioChannelFormatIDRef>" << acId.toStdString() << "</audioChannelFormatIDRef>\n";

            channels << "        <audioChannelFormat audioChannelFormatID=\"" << acId.toStdString()
                     << "\" audioChannelFormatName=\"" << chName.toStdString()
                     << "\" typeLabel=\"0003\" typeDefinition=\"Objects\">\n";

            if (kfs.empty())
            {
                const auto abId = hexId ("AB_0003", chNum, 4) + "_00000001";
                channels << "          <audioBlockFormat audioBlockFormatID=\"" << abId.toStdString()
                         << "\" rtime=\"00:00:00.00000\" duration=\"" << endStr.toStdString() << "\">\n"
                         << "            <cartesian>1</cartesian>\n"
                         << "            <position coordinate=\"X\">0.0000</position>\n"
                         << "            <position coordinate=\"Y\">1.0000</position>\n"
                         << "            <position coordinate=\"Z\">0.0000</position>\n"
                         << "          </audioBlockFormat>\n";
            }
            else
            {
                for (size_t b = 0; b < kfs.size(); ++b)
                {
                    const auto& kf = kfs[b];
                    const auto abId = hexId ("AB_0003", chNum, 4) + "_" + hexId ("", (uint32_t) (b + 1), 8);
                    channels << "          <audioBlockFormat audioBlockFormatID=\"" << abId.toStdString()
                             << "\" rtime=\"" << formatAdmTime (kf.rtimeSec).toStdString()
                             << "\" duration=\"" << formatAdmTime (kf.durationSec).toStdString() << "\">\n"
                             << "            <cartesian>1</cartesian>\n"
                             << "            <position coordinate=\"X\">" << formatCoord (kf.x).toStdString() << "</position>\n"
                             << "            <position coordinate=\"Y\">" << formatCoord (kf.y).toStdString() << "</position>\n"
                             << "            <position coordinate=\"Z\">" << formatCoord (kf.z).toStdString() << "</position>\n";
                    if (kf.size > 1.0e-4f)
                    {
                        const auto szStr = formatUnit (kf.size).toStdString();
                        channels << "            <width>"  << szStr << "</width>\n"
                                 << "            <depth>"  << szStr << "</depth>\n"
                                 << "            <height>" << szStr << "</height>\n";
                    }
                    if (std::abs (kf.gain - 1.0f) > 1.0e-4f)
                        channels << "            <gain>" << formatUnit (kf.gain).toStdString() << "</gain>\n";
                    channels << "          </audioBlockFormat>\n";
                }
            }
            channels << "        </audioChannelFormat>\n";

            streams << "        <audioStreamFormat audioStreamFormatID=\"" << asId.toStdString()
                    << "\" audioStreamFormatName=\"PCM_" << chName.toStdString()
                    << "\" formatLabel=\"0001\" formatDefinition=\"PCM\">\n"
                    << "          <audioChannelFormatIDRef>" << acId.toStdString() << "</audioChannelFormatIDRef>\n"
                    << "          <audioPackFormatIDRef>" << packId.toStdString() << "</audioPackFormatIDRef>\n"
                    << "          <audioTrackFormatIDRef>" << atId.toStdString() << "</audioTrackFormatIDRef>\n"
                    << "        </audioStreamFormat>\n";

            tracks << "        <audioTrackFormat audioTrackFormatID=\"" << atId.toStdString()
                   << "\" audioTrackFormatName=\"PCM_" << chName.toStdString()
                   << "\" formatLabel=\"0001\" formatDefinition=\"PCM\">\n"
                   << "          <audioStreamFormatIDRef>" << asId.toStdString() << "</audioStreamFormatIDRef>\n"
                   << "        </audioTrackFormat>\n";

            uids << "        <audioTrackUID UID=\"" << atuId.toStdString()
                 << "\" sampleRate=\"" << sr << "\" bitDepth=\"" << meta.bitsPerSample << "\">\n"
                 << "          <audioTrackFormatIDRef>" << atId.toStdString() << "</audioTrackFormatIDRef>\n"
                 << "          <audioPackFormatIDRef>" << packId.toStdString() << "</audioPackFormatIDRef>\n"
                 << "        </audioTrackUID>\n";

            outChna.push_back ({ (uint16_t) (obj.firstChannelIndex + s + 1), atuId, atId, packId });
        }

        objects << "        </audioObject>\n";
        packs   << "        </audioPackFormat>\n";
    }

    // Write <audioProgramme>
    xml << "        <audioProgramme audioProgrammeID=\"APR_1001\" audioProgrammeName=\""
        << escapeXml (meta.programmeName).toStdString()
        << "\" start=\"00:00:00.00000\" end=\"" << endStr.toStdString() << "\">\n";
    xml << progRefs.str();
    if (meta.hasLoudness && std::isfinite (meta.integratedLoudness))
    {
        char lufsBuf[32], tpBuf[32];
        std::snprintf (lufsBuf, sizeof (lufsBuf), "%.2f", meta.integratedLoudness);
        std::snprintf (tpBuf, sizeof (tpBuf), "%.2f", std::isfinite (meta.maxTruePeak) ? meta.maxTruePeak : -100.0);
        xml << "          <loudnessMetadata>\n"
            << "            <integratedLoudness>" << lufsBuf << "</integratedLoudness>\n"
            << "            <maxTruePeak>" << tpBuf << "</maxTruePeak>\n"
            << "          </loudnessMetadata>\n";
    }
    xml << "        </audioProgramme>\n";
    xml << contents.str() << objects.str() << packs.str() << channels.str() << streams.str() << tracks.str() << uids.str();
    xml << "      </audioFormatExtended>\n";
    xml << "    </format>\n";
    xml << "  </coreMetadata>\n";
    xml << "</ebuCoreMain>\n";
    return torq::String (xml.str());
}

std::vector<uint8_t> serializeChna (int numTracks, const std::vector<ChnaEntry>& entries)
{
    // Exact ITU-R BS.2088 chna payload: 4-byte header + 40 bytes per AudioID entry
    const size_t count = std::min<size_t> (entries.size(), 65535u);
    std::vector<uint8_t> buf (4 + count * 40, 0);
    writeLE16 (buf.data() + 0, (uint16_t) torq::jlimit (0, 65535, numTracks));
    writeLE16 (buf.data() + 2, (uint16_t) count);

    for (size_t i = 0; i < count; ++i)
    {
        uint8_t* rec = buf.data() + 4 + i * 40;
        const auto& e = entries[i];
        writeLE16 (rec + 0, e.trackIndex);

        auto putField = [&] (size_t off, size_t maxLen, const torq::String& s)
        {
            const std::string raw = s.toStdString();
            const size_t n = std::min (raw.size(), maxLen);
            if (n > 0)
                std::memcpy (rec + off, raw.data(), n);
        };

        putField (2,  12, e.trackUid);
        putField (14, 14, e.trackFormatRef);
        putField (28, 11, e.packFormatRef);
        rec[39] = 0;   // mandatory pad byte
    }
    return buf;
}

bool parseChna (const uint8_t* data, size_t size, int& outNumTracks, std::vector<ChnaEntry>& outEntries)
{
    outNumTracks = 0;
    outEntries.clear();

    if (data == nullptr || size < 4)
        return false;

    const uint16_t numTracks = readLE16 (data + 0);
    const uint16_t numUIDs = readLE16 (data + 2);
    const size_t availRecords = (size - 4) / 40;
    const size_t count = std::min<size_t> (numUIDs, availRecords);

    if (numUIDs > availRecords || numTracks == 0 || count == 0)
        return false;

    outNumTracks = (int) numTracks;
    outEntries.reserve (count);

    auto readAscii = [] (const uint8_t* src, size_t len) -> torq::String
    {
        size_t n = 0;
        while (n < len && src[n] != 0)
            ++n;
        return torq::String (std::string (reinterpret_cast<const char*> (src), n));
    };

    for (size_t i = 0; i < count; ++i)
    {
        const uint8_t* rec = data + 4 + i * 40;
        ChnaEntry e;
        e.trackIndex = readLE16 (rec + 0);
        e.trackUid = readAscii (rec + 2, 12);
        e.trackFormatRef = readAscii (rec + 14, 14);
        e.packFormatRef = readAscii (rec + 28, 11);
        outEntries.push_back (std::move (e));
    }

    return true;
}

//==============================================================================
ValidationReport validateBytes (const uint8_t* data, size_t size)
{
    ValidationReport r;
    if (data == nullptr || size < 12)
    {
        r.errors.add ("File too small to be a RIFF/RF64/BW64 WAVE file.");
        return r;
    }

    const bool isRiff = std::memcmp (data, "RIFF", 4) == 0;
    const bool isRf64 = std::memcmp (data, "RF64", 4) == 0;
    const bool isBw64 = std::memcmp (data, "BW64", 4) == 0;
    if ((! isRiff && ! isRf64 && ! isBw64) || std::memcmp (data + 8, "WAVE", 4) != 0)
    {
        r.errors.add ("Invalid container header (expected RIFF/RF64/BW64 + WAVE).");
        return r;
    }
    r.container = isBw64 ? "BW64" : isRf64 ? "RF64" : "RIFF";

    uint64_t ds64DataSize = 0;
    std::map<std::string, uint64_t> ds64Table;
    uint16_t formatTag = 0;
    uint16_t blockAlign = 0;
    uint64_t dataBytes = 0;
    bool hasFmt = false, hasData = false;
    std::vector<ChnaEntry> chnaEntries;
    int chnaNumTracks = 0;
    torq::String axmlStr;

    size_t pos = 12;
    while (pos + 8 <= size)
    {
        const char* id = reinterpret_cast<const char*> (data + pos);
        const uint32_t ckSize32 = readLE32 (data + pos + 4);
        pos += 8;

        uint64_t ckLen = ckSize32;
        if ((isRf64 || isBw64) && ckSize32 == 0xffffffffu)
        {
            if (std::memcmp (id, "data", 4) == 0)
                ckLen = ds64DataSize;
            else if (auto it = ds64Table.find (std::string (id, 4)); it != ds64Table.end())
                ckLen = it->second;
        }

        const size_t avail = size - pos;
        if (ckLen > avail)
        {
            r.warnings.add ("Truncated chunk: " + torq::String (std::string (id, 4)));
            ckLen = avail;
        }

        if (std::memcmp (id, "ds64", 4) == 0 && ckLen >= 28)
        {
            ds64DataSize = readLE64 (data + pos + 8);
            const uint32_t tableLen = readLE32 (data + pos + 24);
            const size_t maxEntries = std::min<size_t> (tableLen, (size_t) ((ckLen - 28) / 12));
            for (size_t t = 0; t < maxEntries; ++t)
            {
                const uint8_t* te = data + pos + 28 + t * 12;
                ds64Table[std::string (reinterpret_cast<const char*> (te), 4)] = readLE64 (te + 4);
            }
        }
        else if (std::memcmp (id, "fmt ", 4) == 0 && ckLen >= 16)
        {
            hasFmt = true;
            formatTag = readLE16 (data + pos + 0);
            r.numChannels = (int) readLE16 (data + pos + 2);
            r.sampleRate = (int) readLE32 (data + pos + 4);
            blockAlign = readLE16 (data + pos + 12);
            r.bitsPerSample = (int) readLE16 (data + pos + 14);
        }
        else if (std::memcmp (id, "bext", 4) == 0 && ckLen >= 348)
        {
            r.hasBext = true;
        }
        else if (std::memcmp (id, "data", 4) == 0)
        {
            hasData = true;
            dataBytes = ckLen;
        }
        else if (std::memcmp (id, "chna", 4) == 0)
        {
            r.hasChna = parseChna (data + pos, (size_t) ckLen, chnaNumTracks, chnaEntries);
            r.numChnaEntries = (int) chnaEntries.size();
            if (! r.hasChna)
                r.errors.add ("Invalid or truncated chna chunk.");
        }
        else if (std::memcmp (id, "axml", 4) == 0)
        {
            r.hasAxml = true;
            const size_t clampedLen = std::min<size_t> ((size_t) ckLen, 32u * 1024u * 1024u);
            axmlStr = torq::String (std::string (reinterpret_cast<const char*> (data + pos), clampedLen));
        }

        const uint64_t padded = ckLen + (ckLen & 1ull);
        if (padded > size - pos)
            break;
        pos += (size_t) padded;
    }

    if (! hasFmt) r.errors.add ("Missing fmt chunk.");
    if (! hasData) r.errors.add ("Missing data chunk.");
    if (! r.hasBext) r.warnings.add ("Missing bext (Broadcast Wave) chunk.");
    if (! r.hasChna) r.errors.add ("Missing valid chna chunk.");
    if (! r.hasAxml) r.errors.add ("Missing axml (ITU-R BS.2076) chunk.");

    if (hasFmt)
    {
        if (formatTag != 1 && formatTag != 0xfffe)
            r.errors.add ("fmt chunk is not PCM (formatTag=" + torq::String (formatTag) + ").");
        if (r.numChannels <= 0 || r.numChannels > maxChannels)
            r.errors.add ("Channel count out of ADM range 1..128 (" + torq::String (r.numChannels) + ").");
        if (r.sampleRate != 48000 && r.sampleRate != 96000)
            r.warnings.add ("Non-standard ADM sample rate (" + torq::String (r.sampleRate) + " Hz; pro Atmos expects 48000 or 96000 Hz).");
        if (r.bitsPerSample != 24)
            r.warnings.add ("Non-standard ADM bit depth (" + torq::String (r.bitsPerSample) + "-bit; pro Atmos expects 24-bit PCM).");
        if (blockAlign > 0)
            r.numFrames = dataBytes / blockAlign;
    }

    if (r.hasAxml)
    {
        auto parsed = parseAxmlString (axmlStr);
        r.bedChannels = parsed.bedChannels;
        r.numObjectChannels = parsed.objectChannels;
        r.hasLoudness = parsed.hasLoudness;
        r.integratedLoudness = parsed.integratedLoudness;
        r.maxTruePeak = parsed.maxTruePeak;
        for (const auto& e : parsed.errors) r.errors.add (e);
        for (const auto& w : parsed.warnings) r.warnings.add (w);

        // Cross-check chna entries against axml audioTrackUIDs & channel count
        for (const auto& ce : chnaEntries)
        {
            if (ce.trackIndex == 0 || ce.trackIndex > r.numChannels)
                r.errors.add ("chna trackIndex out of range: " + torq::String (ce.trackIndex));
            if (parsed.trackUids.find (ce.trackUid) == parsed.trackUids.end())
                r.errors.add ("chna UID missing in axml: " + ce.trackUid);
        }
    }

    r.ok = r.errors.isEmpty();
    return r;
}

ValidationReport validateFile (const torq::File& file)
{
    ValidationReport r;
    std::ifstream in (file.getFullPathName().toStdString(), std::ios::binary | std::ios::ate);
    if (! in)
    {
        r.errors.add ("Could not open file: " + file.getFullPathName());
        return r;
    }

    const uint64_t fileSize = (uint64_t) in.tellg();
    if (fileSize < 12)
    {
        r.errors.add ("File too small to be a WAVE file.");
        return r;
    }

    in.seekg (0);
    uint8_t hdr[12];
    in.read (reinterpret_cast<char*> (hdr), 12);
    const bool isRiff = std::memcmp (hdr, "RIFF", 4) == 0;
    const bool isRf64 = std::memcmp (hdr, "RF64", 4) == 0;
    const bool isBw64 = std::memcmp (hdr, "BW64", 4) == 0;
    if ((! isRiff && ! isRf64 && ! isBw64) || std::memcmp (hdr + 8, "WAVE", 4) != 0)
    {
        r.errors.add ("Invalid container header.");
        return r;
    }
    r.container = isBw64 ? "BW64" : isRf64 ? "RF64" : "RIFF";

    // Stream chunk headers without reading multi-GB PCM data into RAM!
    uint64_t ds64DataSize = 0;
    std::map<std::string, uint64_t> ds64Table;
    uint16_t formatTag = 0, blockAlign = 0;
    uint64_t dataBytes = 0;
    bool hasFmt = false, hasData = false;
    std::vector<ChnaEntry> chnaEntries;
    int chnaNumTracks = 0;
    torq::String axmlStr;

    uint64_t pos = 12;
    while (pos + 8 <= fileSize)
    {
        in.seekg ((std::streamoff) pos);
        uint8_t ckHdr[8];
        if (! in.read (reinterpret_cast<char*> (ckHdr), 8))
            break;
        pos += 8;

        const char* id = reinterpret_cast<const char*> (ckHdr);
        const uint32_t ckSize32 = readLE32 (ckHdr + 4);
        uint64_t ckLen = ckSize32;

        if ((isRf64 || isBw64) && ckSize32 == 0xffffffffu)
        {
            if (std::memcmp (id, "data", 4) == 0)
                ckLen = ds64DataSize;
            else if (auto it = ds64Table.find (std::string (id, 4)); it != ds64Table.end())
                ckLen = it->second;
        }

        if (pos + ckLen > fileSize)
        {
            r.warnings.add ("Truncated chunk: " + torq::String (std::string (id, 4)));
            ckLen = fileSize - pos;
        }

        if (std::memcmp (id, "ds64", 4) == 0 && ckLen >= 28 && ckLen <= 1024 * 1024)
        {
            std::vector<uint8_t> b ((size_t) ckLen);
            in.read (reinterpret_cast<char*> (b.data()), (std::streamsize) ckLen);
            ds64DataSize = readLE64 (b.data() + 8);
            const uint32_t tableLen = readLE32 (b.data() + 24);
            const size_t maxEntries = std::min<size_t> (tableLen, (size_t) ((ckLen - 28) / 12));
            for (size_t t = 0; t < maxEntries; ++t)
            {
                const uint8_t* te = b.data() + 28 + t * 12;
                ds64Table[std::string (reinterpret_cast<const char*> (te), 4)] = readLE64 (te + 4);
            }
        }
        else if (std::memcmp (id, "fmt ", 4) == 0 && ckLen >= 16 && ckLen <= 4096)
        {
            std::vector<uint8_t> b ((size_t) ckLen);
            in.read (reinterpret_cast<char*> (b.data()), (std::streamsize) ckLen);
            hasFmt = true;
            formatTag = readLE16 (b.data() + 0);
            r.numChannels = (int) readLE16 (b.data() + 2);
            r.sampleRate = (int) readLE32 (b.data() + 4);
            blockAlign = readLE16 (b.data() + 12);
            r.bitsPerSample = (int) readLE16 (b.data() + 14);
        }
        else if (std::memcmp (id, "bext", 4) == 0 && ckLen >= 348)
        {
            r.hasBext = true;
        }
        else if (std::memcmp (id, "data", 4) == 0)
        {
            hasData = true;
            dataBytes = ckLen;
        }
        else if (std::memcmp (id, "chna", 4) == 0 && ckLen <= 16u * 1024u * 1024u)
        {
            std::vector<uint8_t> b ((size_t) ckLen);
            in.read (reinterpret_cast<char*> (b.data()), (std::streamsize) ckLen);
            r.hasChna = parseChna (b.data(), b.size(), chnaNumTracks, chnaEntries);
            r.numChnaEntries = (int) chnaEntries.size();
            if (! r.hasChna)
                r.errors.add ("Invalid chna chunk.");
        }
        else if (std::memcmp (id, "axml", 4) == 0 && ckLen <= 32u * 1024u * 1024u)
        {
            std::string s ((size_t) ckLen, '\0');
            in.read (s.data(), (std::streamsize) ckLen);
            r.hasAxml = true;
            axmlStr = torq::String (s);
        }

        const uint64_t padded = ckLen + (ckLen & 1ull);
        if (padded > fileSize - pos)
            break;
        pos += padded;
    }

    if (! hasFmt) r.errors.add ("Missing fmt chunk.");
    if (! hasData) r.errors.add ("Missing data chunk.");
    if (! r.hasBext) r.warnings.add ("Missing bext chunk.");
    if (! r.hasChna) r.errors.add ("Missing chna chunk.");
    if (! r.hasAxml) r.errors.add ("Missing axml chunk.");

    if (hasFmt)
    {
        if (formatTag != 1 && formatTag != 0xfffe)
            r.errors.add ("fmt chunk is not PCM.");
        if (r.numChannels <= 0 || r.numChannels > maxChannels)
            r.errors.add ("Channel count out of ADM range 1..128.");
        if (r.sampleRate != 48000 && r.sampleRate != 96000)
            r.warnings.add ("Sample rate is not 48000 or 96000 Hz.");
        if (r.bitsPerSample != 24)
            r.warnings.add ("Bit depth is not 24-bit PCM.");
        if (blockAlign > 0)
            r.numFrames = dataBytes / blockAlign;
    }

    if (r.hasAxml)
    {
        auto parsed = parseAxmlString (axmlStr);
        r.bedChannels = parsed.bedChannels;
        r.numObjectChannels = parsed.objectChannels;
        r.hasLoudness = parsed.hasLoudness;
        r.integratedLoudness = parsed.integratedLoudness;
        r.maxTruePeak = parsed.maxTruePeak;
        for (const auto& e : parsed.errors) r.errors.add (e);
        for (const auto& w : parsed.warnings) r.warnings.add (w);

        for (const auto& ce : chnaEntries)
        {
            if (ce.trackIndex == 0 || ce.trackIndex > r.numChannels)
                r.errors.add ("chna trackIndex out of range.");
            if (parsed.trackUids.find (ce.trackUid) == parsed.trackUids.end())
                r.errors.add ("chna UID missing in axml: " + ce.trackUid);
        }
    }

    r.ok = r.errors.isEmpty();
    return r;
}

//==============================================================================
struct StreamingWriter::Impl
{
    std::ofstream out;
    int numChannels = 0;
    int sampleRate = 48000;
    int bitsPerSample = 24;
    bool forceRf64 = false;
    bool useBw64 = false;
    uint64_t dataChunkOffset = 0;
    uint64_t dataBytesWritten = 0;
    std::vector<uint8_t> scratch;
    bool isOpen = false;
};

StreamingWriter::StreamingWriter() : impl (std::make_unique<Impl>()) {}
StreamingWriter::~StreamingWriter() = default;

bool StreamingWriter::open (const torq::File& target, int numChannels, int sampleRate, int bitsPerSample,
                            uint64_t timeReference, const torq::String& description,
                            bool forceRf64, bool useBw64)
{
    if (numChannels <= 0 || numChannels > maxChannels || sampleRate <= 0 || bitsPerSample != 24)
        return false;

    target.getParentDirectory().createDirectory();
    impl->out.open (target.getFullPathName().toStdString(), std::ios::binary | std::ios::trunc);
    if (! impl->out)
        return false;

    impl->numChannels = numChannels;
    impl->sampleRate = sampleRate;
    impl->bitsPerSample = bitsPerSample;
    impl->forceRf64 = forceRf64;
    impl->useBw64 = useBw64;
    impl->dataBytesWritten = 0;
    framesWritten = 0;
    promoted64 = false;

    // 1. RIFF header (12 bytes)
    uint8_t riff[12];
    std::memcpy (riff, "RIFF", 4);
    writeLE32 (riff + 4, 0);
    std::memcpy (riff + 8, "WAVE", 4);
    impl->out.write (reinterpret_cast<const char*> (riff), 12);

    // 2. 48-byte JUNK placeholder (promotable in-place to ds64 with 1 chunkSize64 entry = 40 payload + 8 header)
    uint8_t junk[48] {};
    std::memcpy (junk, "JUNK", 4);
    writeLE32 (junk + 4, 40);
    impl->out.write (reinterpret_cast<const char*> (junk), 48);

    // 3. Canonical 16-byte WAVE_FORMAT_PCM fmt chunk (required by ITU-R BS.2088 & Dolby Atmos Renderer)
    uint8_t fmt[24];
    std::memcpy (fmt, "fmt ", 4);
    writeLE32 (fmt + 4, 16);
    const uint16_t blockAlign = (uint16_t) (numChannels * 3);
    const uint32_t byteRate = (uint32_t) sampleRate * (uint32_t) blockAlign;
    writeLE16 (fmt + 8, 1);                          // WAVE_FORMAT_PCM
    writeLE16 (fmt + 10, (uint16_t) numChannels);
    writeLE32 (fmt + 12, (uint32_t) sampleRate);
    writeLE32 (fmt + 16, byteRate);
    writeLE16 (fmt + 20, blockAlign);
    writeLE16 (fmt + 22, 24);
    impl->out.write (reinterpret_cast<const char*> (fmt), 24);

    // 4. 602-byte EBU Tech 3285 v1 bext chunk
    auto bext = buildBextChunk (description, "Torqwave", timeReference);
    uint8_t bextHdr[8];
    std::memcpy (bextHdr, "bext", 4);
    writeLE32 (bextHdr + 4, (uint32_t) bext.size());
    impl->out.write (reinterpret_cast<const char*> (bextHdr), 8);
    impl->out.write (reinterpret_cast<const char*> (bext.data()), (std::streamsize) bext.size());

    // 5. data chunk header
    impl->dataChunkOffset = (uint64_t) impl->out.tellp();
    uint8_t dataHdr[8];
    std::memcpy (dataHdr, "data", 4);
    writeLE32 (dataHdr + 4, 0);
    impl->out.write (reinterpret_cast<const char*> (dataHdr), 8);

    impl->isOpen = impl->out.good();
    return impl->isOpen;
}

bool StreamingWriter::writeBlock (const float* const* channels, int numFrames)
{
    if (! impl->isOpen || channels == nullptr || numFrames <= 0)
        return false;

    const int nCh = impl->numChannels;
    const size_t totalBytes = (size_t) numFrames * (size_t) nCh * 3u;
    if (impl->scratch.size() < totalBytes)
        impl->scratch.resize (totalBytes);

    uint8_t* dst = impl->scratch.data();
    for (int f = 0; f < numFrames; ++f)
    {
        for (int ch = 0; ch < nCh; ++ch)
        {
            const float s = channels[ch] != nullptr ? torq::jlimit (-1.0f, 1.0f, channels[ch][f]) : 0.0f;
            const int32_t q = torq::jlimit (-8388608, 8388607, (int32_t) std::llround ((double) s * 8388607.0));
            dst[0] = (uint8_t) (q & 0xff);
            dst[1] = (uint8_t) ((q >> 8) & 0xff);
            dst[2] = (uint8_t) ((q >> 16) & 0xff);
            dst += 3;
        }
    }

    impl->out.write (reinterpret_cast<const char*> (impl->scratch.data()), (std::streamsize) totalBytes);
    impl->dataBytesWritten += totalBytes;
    framesWritten += (uint64_t) numFrames;
    return impl->out.good();
}

bool StreamingWriter::finalize (const Metadata& meta, torq::String* errorOut)
{
    if (! impl->isOpen)
    {
        if (errorOut) *errorOut = "ADM BWF writer is not open.";
        return false;
    }

    // Pad odd data chunk length
    if ((impl->dataBytesWritten & 1ull) != 0)
    {
        const uint8_t zero = 0;
        impl->out.write (reinterpret_cast<const char*> (&zero), 1);
    }

    // 6. Write axml chunk
    std::vector<ChnaEntry> chnaEntries;
    Metadata finalMeta = meta;
    finalMeta.numFrames = framesWritten;
    finalMeta.numChannels = impl->numChannels;
    finalMeta.sampleRate = impl->sampleRate;
    finalMeta.bitsPerSample = impl->bitsPerSample;

    const std::string axmlUtf8 = buildAxml (finalMeta, chnaEntries).toStdString();
    uint8_t ckHdr[8];
    std::memcpy (ckHdr, "axml", 4);
    writeLE32 (ckHdr + 4, (uint32_t) axmlUtf8.size());
    impl->out.write (reinterpret_cast<const char*> (ckHdr), 8);
    impl->out.write (axmlUtf8.data(), (std::streamsize) axmlUtf8.size());
    if ((axmlUtf8.size() & 1u) != 0)
    {
        const uint8_t zero = 0;
        impl->out.write (reinterpret_cast<const char*> (&zero), 1);
    }

    // 7. Write chna chunk
    auto chnaPayload = serializeChna (impl->numChannels, chnaEntries);
    std::memcpy (ckHdr, "chna", 4);
    writeLE32 (ckHdr + 4, (uint32_t) chnaPayload.size());
    impl->out.write (reinterpret_cast<const char*> (ckHdr), 8);
    impl->out.write (reinterpret_cast<const char*> (chnaPayload.data()), (std::streamsize) chnaPayload.size());
    if ((chnaPayload.size() & 1u) != 0)
    {
        const uint8_t zero = 0;
        impl->out.write (reinterpret_cast<const char*> (&zero), 1);
    }

    const uint64_t endPos = (uint64_t) impl->out.tellp();
    const uint64_t riffSize = endPos - 8ull;
    const bool need64 = impl->forceRf64 || impl->useBw64 || riffSize > 0xffffffffull || impl->dataBytesWritten > 0xffffffffull;
    promoted64 = need64;

    if (need64)
    {
        // Promote RIFF -> RF64 (or BW64) and overwrite JUNK placeholder with ds64
        uint8_t top[12];
        std::memcpy (top, impl->useBw64 ? "BW64" : "RF64", 4);
        writeLE32 (top + 4, 0xffffffffu);
        std::memcpy (top + 8, "WAVE", 4);
        impl->out.seekp (0);
        impl->out.write (reinterpret_cast<const char*> (top), 12);

        // ds64 chunk (28 bytes base payload + 0 table entries, leaving 12-byte JUNK if needed -> actually write 40-byte payload with 1 table entry for axml so exact 48 bytes!)
        uint8_t ds64[48] {};
        std::memcpy (ds64, "ds64", 4);
        writeLE32 (ds64 + 4, 40);
        writeLE64 (ds64 + 8, riffSize);
        writeLE64 (ds64 + 16, impl->dataBytesWritten);
        writeLE64 (ds64 + 24, framesWritten);
        writeLE32 (ds64 + 32, 1);                      // 1 entry in chunkSize64 table (axml)
        std::memcpy (ds64 + 36, "axml", 4);
        writeLE64 (ds64 + 40, (uint64_t) axmlUtf8.size());
        impl->out.write (reinterpret_cast<const char*> (ds64), 48);

        impl->out.seekp ((std::streamoff) (impl->dataChunkOffset + 4));
        uint8_t ffff[4];
        writeLE32 (ffff, 0xffffffffu);
        impl->out.write (reinterpret_cast<const char*> (ffff), 4);
    }
    else
    {
        uint8_t sz[4];
        writeLE32 (sz, (uint32_t) riffSize);
        impl->out.seekp (4);
        impl->out.write (reinterpret_cast<const char*> (sz), 4);

        writeLE32 (sz, (uint32_t) impl->dataBytesWritten);
        impl->out.seekp ((std::streamoff) (impl->dataChunkOffset + 4));
        impl->out.write (reinterpret_cast<const char*> (sz), 4);
    }

    impl->out.flush();
    const bool ok = impl->out.good();
    impl->out.close();
    impl->isOpen = false;
    if (! ok && errorOut)
        *errorOut = "I/O error while finalizing ADM BWF file.";
    return ok;
}

//==============================================================================
ExportResult exportSession (const SessionState& state,
                            torq::Range<torq::int64> range,
                            const torq::File& target,
                            const ExportOptions& options,
                            SessionMixer::Inserts* inserts,
                            const std::function<bool (float progress)>& progress)
{
    ExportResult res;
    if (range.isEmpty())
    {
        res.error = "Nothing to export: session range is empty.";
        return res;
    }

    const double sessionRate = torq::jmax (8000.0, state.sampleRate);
    const int outRate = (options.targetSampleRate == 96000) ? 96000 : 48000;
    const bool needResample = ! torq::exactlyEqual (sessionRate, (double) outRate);

    // Partition active audible tracks into Bed tracks vs Discrete 3D Object tracks
    std::vector<const SessionTrack*> bedTracks;
    std::vector<const SessionTrack*> objTracks;

    for (const auto& t : state.tracks)
    {
        if (t.isMaster || t.isControl() || t.isBus || t.deviceOutput >= 0)
            continue;
        if (state.isMuted (t))
            continue;
        if (state.anySolo() && ! state.isSoloed (t) && ! state.isSoloSafe (t))
            continue;

        // Only tracks feeding the main mix (outputBusId == 0) become direct objects; bus-fed tracks sum via their bus into bed
        if (t.spatialRole == SpatialRole::object && t.outputBusId == 0)
            objTracks.push_back (&t);
        else
            bedTracks.push_back (&t);
    }

    // Build Metadata object layout and enforce 128-channel ADM cap
    Metadata meta;
    meta.programmeName = options.programmeName.isNotEmpty() ? options.programmeName : "Torqwave Spatial Mix";
    meta.sampleRate = outRate;
    meta.bitsPerSample = 24;
    meta.timeReference = options.timeReferenceSamples;
    meta.hasBed712 = options.includeBed712;

    int nextChannel = meta.hasBed712 ? bedChannels : 0;
    for (const auto* t : objTracks)
    {
        const bool stereoObj = t->spatialObjectStereo;
        const int needed = stereoObj ? 2 : 1;
        if (nextChannel + needed > maxChannels)
        {
            res.error = "Session exceeds 128-channel ADM BWF limit (7.1.2 bed + 118 object channels). Switch excess tracks to Bed mode.";
            return res;
        }

        ObjectTrackDesc d;
        d.name = t->name.isNotEmpty() ? t->name : ("Object " + torq::String ((int) meta.objects.size() + 1));
        d.firstChannelIndex = nextChannel;
        d.isStereoPair = stereoObj;
        d.binauralMode = t->binauralMode;
        d.keyframesL = sampleObjectKeyframes (*t, stereoObj, false, range, sessionRate, options.keyframeStepSec);
        if (stereoObj)
            d.keyframesR = sampleObjectKeyframes (*t, true, true, range, sessionRate, options.keyframeStepSec);

        nextChannel += needed;
        meta.objects.push_back (std::move (d));
    }

    const int totalChannels = torq::jmax (1, nextChannel);
    res.numChannels = totalChannels;
    res.numObjectTracks = (int) meta.objects.size();
    res.sampleRate = outRate;

    // Render each object track discretely (with its own FX & volume/folder/VCA) and the Bed sum cleanly
    // First prepare an isolated Bed-only state (mute object tracks so buses/master only carry Bed tracks)
    SessionState bedState = state;
    bedState.spatial = true;
    bedState.spatialMonitor = SpatialMonitorMode::spatial712;
    for (auto& t : bedState.tracks)
        if (t.spatialRole == SpatialRole::object && t.outputBusId == 0 && ! t.isBus && ! t.isControl())
            t.mute = true;

    StreamingWriter writer;
    if (! writer.open (target, totalChannels, outRate, 24, options.timeReferenceSamples,
                       meta.programmeName, options.forceRf64, options.useBw64Header))
    {
        res.error = "Could not open ADM BWF target for writing: " + target.getFullPathName();
        return res;
    }

    constexpr int blockFrames = 2048;
    const torq::int64 totalSessionFrames = range.getLength();

    // Prepare isolated per-object states (each soloing a single object track at stereo output so its FX + gain + VCA + folder apply faithfully)
    std::vector<SessionState> objStates;
    objStates.reserve (objTracks.size());
    for (const auto* ot : objTracks)
    {
        SessionState s = state;
        s.spatial = false;
        s.surround = false;
        s.sevenOne = false;
        for (auto& tr : s.tracks)
        {
            if (tr.isMaster || tr.isControl())
                continue;
            const bool keep = (tr.id == ot->id);
            tr.mute = ! keep;
            tr.solo = false;
            if (keep)
                tr.pan = 0.0f;   // 3D panning lives in ADM axml metadata, not baked into stereo pan
        }
        objStates.push_back (std::move (s));
    }

    // Prepare a 7.1.4 loudness monitor accumulation buffer (downsampled to block-by-block ITU-R BS.1770-4 via Loudness::measure on composite 7.1.4)
    SpatialRenderer::Engine loudnessRenderer;
    loudnessRenderer.prepare ((double) outRate, blockFrames * 2);

    // To keep memory tiny even on long exports, render in chunks of ~4 seconds (192,000 frames) and stream to disk!
    // Each chunk is resampled cleanly if sessionRate != outRate.
    const torq::int64 chunkSessionFrames = (torq::int64) std::llround (sessionRate * 2.0);
    torq::AudioBuffer<float> loudnessComposite;
    torq::AudioBuffer<float> bedChunk, objChunk;

    // Accumulate full 7.1.4 composite ONLY when <= 10 minutes (~500 MB max); otherwise sample loudness incrementally.
    // Better yet: stream a lightweight 12-ch 7.1.4 ITU-R BS.1770-4 K-weighted meter per block!
    const int lCh = Surround::sevenOneFourChannels;
    const int stepLen = (int) std::llround ((double) outRate / 10.0);
    std::vector<double> stepPowers;
    double curStepEnergy = 0.0;
    int curStepCount = 0;
    double maxAbsPeak = 0.0;

    // Simple 2-stage K-weighting per channel for exact BS.1770-4 streaming loudness
    struct KFilter
    {
        double b0=1, b1=0, b2=0, a1=0, a2=0, z1=0, z2=0;
        double tick (double x) noexcept { const double y = b0*x + z1; z1 = b1*x - a1*y + z2; z2 = b2*x - a2*y; return y; }
    };
    auto makeK = [] (double rate)
    {
        std::pair<KFilter, KFilter> f;
        {
            const double f0 = 1681.974450955533, gDb = 3.999843853973347, q = 0.7071752369554196;
            const double k = std::tan (torq::MathConstants<double>::pi * f0 / rate);
            const double vh = std::pow (10.0, gDb / 20.0), vb = std::pow (vh, 0.4996667741545416);
            const double a0 = 1.0 + k / q + k * k;
            f.first = { (vh + vb * k / q + k * k) / a0, 2.0 * (k * k - vh) / a0, (vh - vb * k / q + k * k) / a0,
                        2.0 * (k * k - 1.0) / a0, (1.0 - k / q + k * k) / a0, 0, 0 };
        }
        {
            const double f0 = 38.13547087602444, q = 0.5003270373238773;
            const double k = std::tan (torq::MathConstants<double>::pi * f0 / rate);
            const double a0 = 1.0 + k / q + k * k;
            f.second = { 1.0 / a0, -2.0 / a0, 1.0 / a0, 2.0 * (k * k - 1.0) / a0, (1.0 - k / q + k * k) / a0, 0, 0 };
        }
        return f;
    };
    std::vector<std::pair<KFilter, KFilter>> kFilters ((size_t) lCh);
    for (int c = 0; c < lCh; ++c) kFilters[(size_t) c] = makeK ((double) outRate);

    SessionMixer::Buffers bedBuffers;
    bedBuffers.reserve (blockFrames);
    bedBuffers.surroundChannel = 2;     // write all 10 7.1.2 channels in file order into bedChunk
    bedBuffers.interfaceChannel = -1;

    std::vector<SessionMixer::Buffers> objBuffers (objTracks.size());
    for (auto& b : objBuffers)
    {
        b.reserve (blockFrames);
        b.surroundChannel = -1;
        b.interfaceChannel = -1;
    }

    // Prime mixers once at range.getStart() when inserts are active
    if (inserts != nullptr)
        SessionMixer::prime (bedState, range.getStart(), bedBuffers, *inserts);

    torq::AudioBuffer<float> outBlock;
    torq::AudioBuffer<float> rig714 (lCh, blockFrames * 2);

    torq::int64 done = 0;
    while (done < totalSessionFrames)
    {
        if (progress != nullptr && ! progress ((float) done / (float) torq::jmax ((torq::int64) 1, totalSessionFrames)))
        {
            res.error = "Export cancelled.";
            return res;
        }

        const int thisSessFrames = (int) torq::jmin ((torq::int64) blockFrames, totalSessionFrames - done);
        const torq::int64 framePos = range.getStart() + done;

        // Render Bed (7.1.2)
        if (meta.hasBed712)
        {
            bedChunk.setSize (bedChannels, thisSessFrames, false, true, true);
            SessionMixer::render (bedState, framePos, bedChunk, 0, thisSessFrames, bedBuffers, inserts);
        }

        // Render each Object track
        std::vector<torq::AudioBuffer<float>> objChunks (objTracks.size());
        for (size_t oi = 0; oi < objTracks.size(); ++oi)
        {
            objChunks[oi].setSize (2, thisSessFrames, false, true, true);
            SessionMixer::render (objStates[oi], framePos, objChunks[oi], 0, thisSessFrames, objBuffers[oi], nullptr);
        }

        // Assemble full channel block (resampled to outRate if session rate != outRate)
        int writeFrames = thisSessFrames;
        if (needResample)
        {
            const auto resampleBuf = [&] (const torq::AudioBuffer<float>& src)
            {
                auto snap = AudioEdits::fromBuffer (torq::AudioBuffer<float> (src));
                auto conv = SampleRateConverter::convert (*snap, sessionRate, (double) outRate);
                torq::AudioBuffer<float> dst (conv->getNumChannels(), (int) conv->getNumFrames());
                conv->read (dst, 0, 0, dst.getNumSamples());
                return dst;
            };

            if (meta.hasBed712)
            {
                bedChunk = resampleBuf (bedChunk);
                writeFrames = bedChunk.getNumSamples();
            }
            for (size_t oi = 0; oi < objTracks.size(); ++oi)
            {
                objChunks[oi] = resampleBuf (objChunks[oi]);
                writeFrames = objChunks[oi].getNumSamples();
            }
        }

        outBlock.setSize (totalChannels, writeFrames, false, true, true);
        if (meta.hasBed712)
        {
            const int n = torq::jmin (writeFrames, bedChunk.getNumSamples());
            for (int ch = 0; ch < bedChannels; ++ch)
                outBlock.copyFrom (ch, 0, bedChunk, ch, 0, n);
        }

        for (size_t oi = 0; oi < objTracks.size(); ++oi)
        {
            const auto& d = meta.objects[oi];
            const int n = torq::jmin (writeFrames, objChunks[oi].getNumSamples());
            if (d.isStereoPair)
            {
                outBlock.copyFrom (d.firstChannelIndex,     0, objChunks[oi], 0, 0, n);
                outBlock.copyFrom (d.firstChannelIndex + 1, 0, objChunks[oi], 1, 0, n);
            }
            else
            {
                float* dst = outBlock.getWritePointer (d.firstChannelIndex);
                const float* l = objChunks[oi].getReadPointer (0);
                const float* r = objChunks[oi].getReadPointer (1);
                for (int i = 0; i < n; ++i)
                    dst[i] = 0.5f * (l[i] + r[i]);
            }
        }

        if (! writer.writeBlock (outBlock.getArrayOfReadPointers(), writeFrames))
        {
            res.error = "Failed writing PCM block to ADM BWF file.";
            return res;
        }

        // Render composite 7.1.4 for BS.1770-4 loudness & peak check
        if (rig714.getNumSamples() < writeFrames)
        {
            rig714.setSize (lCh, writeFrames, false, true, true);
            loudnessRenderer.prepare ((double) outRate, writeFrames);
        }
        loudnessRenderer.beginBlock (writeFrames);
        if (meta.hasBed712)
            loudnessRenderer.addBed712 (outBlock.getArrayOfReadPointers(), writeFrames, meta.bedBinauralMode);

        for (size_t oi = 0; oi < objTracks.size(); ++oi)
        {
            const auto& d = meta.objects[oi];
            const auto pStart = objTracks[oi]->surroundPanAt (framePos);
            const auto pEnd   = objTracks[oi]->surroundPanAt (framePos + thisSessFrames);
            const float* pL = outBlock.getReadPointer (d.firstChannelIndex);
            const float* pR = d.isStereoPair ? outBlock.getReadPointer (d.firstChannelIndex + 1) : nullptr;
            loudnessRenderer.addObject (pL, pR, d.isStereoPair, pStart, pEnd,
                                        SpatialMonitorMode::spatial714, d.binauralMode, writeFrames, objTracks[oi]->id);
        }
        loudnessRenderer.finishBlock (rig714, SpatialMonitorMode::spatial714, writeFrames, nullptr);

        // Stream K-weighted BS.1770-4 energy & peak
        for (int i = 0; i < writeFrames; ++i)
        {
            double frameEnergy = 0.0;
            for (int c = 0; c < lCh; ++c)
            {
                const double s = (double) rig714.getSample (c, i);
                maxAbsPeak = torq::jmax (maxAbsPeak, std::abs (s));
                if (c == 3) continue;   // LFE excluded from BS.1770-4
                const double w = (c == 4 || c == 5) ? 1.41 : 1.0;
                const double kw = kFilters[(size_t) c].second.tick (kFilters[(size_t) c].first.tick (s));
                frameEnergy += w * kw * kw;
            }
            curStepEnergy += frameEnergy;
            if (++curStepCount >= stepLen)
            {
                stepPowers.push_back (curStepEnergy / (double) curStepCount);
                curStepEnergy = 0.0;
                curStepCount = 0;
            }
        }

        done += thisSessFrames;
        (void) chunkSessionFrames;
    }

    if (curStepCount > 0)
        stepPowers.push_back (curStepEnergy / (double) curStepCount);

    // ITU-R BS.1770-4 gated integrated loudness (400 ms blocks = 4 x 100 ms steps)
    double integratedLufs = -HUGE_VAL;
    if (! stepPowers.empty())
    {
        std::vector<double> blocks;
        if (stepPowers.size() >= 4)
        {
            for (size_t i = 0; i + 4 <= stepPowers.size(); ++i)
                blocks.push_back (0.25 * (stepPowers[i] + stepPowers[i + 1] + stepPowers[i + 2] + stepPowers[i + 3]));
        }
        else
        {
            double sum = 0.0;
            for (double p : stepPowers) sum += p;
            blocks.push_back (sum / (double) stepPowers.size());
        }

        const double absThresh = std::pow (10.0, (-70.0 + 0.691) / 10.0);
        double ungatedSum = 0.0;
        int ungatedCount = 0;
        for (double b : blocks)
            if (b > absThresh) { ungatedSum += b; ++ungatedCount; }

        if (ungatedCount > 0)
        {
            const double relThresh = (ungatedSum / (double) ungatedCount) * std::pow (10.0, -10.0 / 10.0);
            double gatedSum = 0.0;
            int gatedCount = 0;
            for (double b : blocks)
                if (b > absThresh && b > relThresh) { gatedSum += b; ++gatedCount; }
            if (gatedCount > 0)
                integratedLufs = -0.691 + 10.0 * std::log10 (gatedSum / (double) gatedCount);
        }
    }

    const double maxTpDb = maxAbsPeak > 1.0e-6 ? 20.0 * std::log10 (maxAbsPeak) : -100.0;
    meta.integratedLoudness = std::isfinite (integratedLufs) ? integratedLufs : -70.0;
    meta.maxTruePeak = maxTpDb;
    meta.hasLoudness = std::isfinite (integratedLufs);

    torq::String finErr;
    if (! writer.finalize (meta, &finErr))
    {
        res.error = finErr.isNotEmpty() ? finErr : "Could not finalize ADM BWF file.";
        return res;
    }

    res.numFrames = writer.getFramesWritten();
    res.fileSizeBytes = (uint64_t) target.getSize();
    res.used64BitHeader = writer.used64BitContainer();
    res.integratedLoudness = integratedLufs;
    res.maxTruePeak = maxTpDb;
    res.meetsAtmosLoudnessSpec = (! std::isfinite (integratedLufs) || integratedLufs <= -18.0) && maxTpDb <= -1.0;

    if (progress != nullptr)
        progress (1.0f);

    return res;
}

//==============================================================================
ImportedSession importFile (const torq::File& file,
                            const std::function<bool (float progress)>& progress)
{
    ImportedSession res;
    auto report = validateFile (file);
    if (! report.ok)
    {
        res.error = "Invalid ADM BWF file: " + report.errors.joinIntoString ("; ");
        return res;
    }

    std::ifstream in (file.getFullPathName().toStdString(), std::ios::binary | std::ios::ate);
    if (! in)
    {
        res.error = "Could not open ADM BWF file.";
        return res;
    }

    const uint64_t fileSize = (uint64_t) in.tellg();
    in.seekg (0);
    uint8_t hdr[12];
    in.read (reinterpret_cast<char*> (hdr), 12);
    const bool is64 = std::memcmp (hdr, "RF64", 4) == 0 || std::memcmp (hdr, "BW64", 4) == 0;

    uint64_t ds64DataSize = 0;
    std::map<std::string, uint64_t> ds64Table;
    uint64_t dataOffset = 0, dataBytes = 0;
    int numChannels = 0, sampleRate = 48000, bitsPerSample = 24;
    std::vector<ChnaEntry> chnaEntries;
    int chnaNumTracks = 0;
    torq::String axmlStr;

    uint64_t pos = 12;
    while (pos + 8 <= fileSize)
    {
        in.seekg ((std::streamoff) pos);
        uint8_t ck[8];
        if (! in.read (reinterpret_cast<char*> (ck), 8)) break;
        pos += 8;

        const char* id = reinterpret_cast<const char*> (ck);
        const uint32_t sz32 = readLE32 (ck + 4);
        uint64_t ckLen = sz32;
        if (is64 && sz32 == 0xffffffffu)
        {
            if (std::memcmp (id, "data", 4) == 0) ckLen = ds64DataSize;
            else if (auto it = ds64Table.find (std::string (id, 4)); it != ds64Table.end()) ckLen = it->second;
        }
        if (pos + ckLen > fileSize) ckLen = fileSize - pos;

        if (std::memcmp (id, "ds64", 4) == 0 && ckLen >= 28 && ckLen <= 1024 * 1024)
        {
            std::vector<uint8_t> b ((size_t) ckLen);
            in.read (reinterpret_cast<char*> (b.data()), (std::streamsize) ckLen);
            ds64DataSize = readLE64 (b.data() + 8);
            const uint32_t tLen = readLE32 (b.data() + 24);
            const size_t maxE = std::min<size_t> (tLen, (size_t) ((ckLen - 28) / 12));
            for (size_t t = 0; t < maxE; ++t)
            {
                const uint8_t* te = b.data() + 28 + t * 12;
                ds64Table[std::string (reinterpret_cast<const char*> (te), 4)] = readLE64 (te + 4);
            }
        }
        else if (std::memcmp (id, "fmt ", 4) == 0 && ckLen >= 16)
        {
            uint8_t b[16];
            in.read (reinterpret_cast<char*> (b), 16);
            numChannels = (int) readLE16 (b + 2);
            sampleRate = (int) readLE32 (b + 4);
            bitsPerSample = (int) readLE16 (b + 14);
        }
        else if (std::memcmp (id, "data", 4) == 0)
        {
            dataOffset = pos;
            dataBytes = ckLen;
        }
        else if (std::memcmp (id, "chna", 4) == 0 && ckLen <= 16u * 1024u * 1024u)
        {
            std::vector<uint8_t> b ((size_t) ckLen);
            in.read (reinterpret_cast<char*> (b.data()), (std::streamsize) ckLen);
            parseChna (b.data(), b.size(), chnaNumTracks, chnaEntries);
        }
        else if (std::memcmp (id, "axml", 4) == 0 && ckLen <= 32u * 1024u * 1024u)
        {
            std::string s ((size_t) ckLen, '\0');
            in.read (s.data(), (std::streamsize) ckLen);
            axmlStr = torq::String (s);
        }

        const uint64_t pad = ckLen + (ckLen & 1ull);
        if (pad > fileSize - pos) break;
        pos += pad;
    }

    if (numChannels <= 0 || numChannels > maxChannels || bitsPerSample != 24 || dataBytes == 0)
    {
        res.error = "Unsupported PCM layout in ADM BWF (expected 1..128 channels, 24-bit PCM).";
        return res;
    }

    const uint64_t bytesPerFrame = (uint64_t) numChannels * 3ull;
    const uint64_t numFrames = dataBytes / bytesPerFrame;
    if (numFrames == 0 || numFrames > 144000000ull)   // guard against extreme corrupt headers (>50 min @ 48k)
    {
        res.error = "ADM BWF frame count out of safe import bounds.";
        return res;
    }

    auto parsed = parseAxmlString (axmlStr);
    res.state = SessionState::newEmpty ((double) sampleRate);
    res.state.spatial = true;
    res.state.spatialMonitor = SpatialMonitorMode::binaural;
    res.metadata.programmeName = parsed.programmeName;
    res.metadata.sampleRate = sampleRate;
    res.metadata.numChannels = numChannels;
    res.metadata.numFrames = numFrames;
    res.metadata.hasLoudness = parsed.hasLoudness;
    res.metadata.integratedLoudness = parsed.integratedLoudness;
    res.metadata.maxTruePeak = parsed.maxTruePeak;

    // Decode all channels cleanly in streaming chunks
    std::vector<torq::AudioBuffer<float>> chanBufs ((size_t) numChannels);
    for (int ch = 0; ch < numChannels; ++ch)
        chanBufs[(size_t) ch].setSize (1, (int) numFrames, false, true, true);

    constexpr uint64_t readChunk = 4096;
    std::vector<uint8_t> raw ((size_t) (readChunk * bytesPerFrame));
    in.seekg ((std::streamoff) dataOffset);

    uint64_t readDone = 0;
    while (readDone < numFrames)
    {
        if (progress != nullptr && ! progress ((float) readDone / (float) numFrames * 0.8f))
        {
            res.error = "Import cancelled.";
            return res;
        }

        const uint64_t n = std::min (readChunk, numFrames - readDone);
        in.read (reinterpret_cast<char*> (raw.data()), (std::streamsize) (n * bytesPerFrame));
        const uint8_t* src = raw.data();
        for (uint64_t f = 0; f < n; ++f)
        {
            for (int ch = 0; ch < numChannels; ++ch)
            {
                int32_t v = (int32_t) src[0] | ((int32_t) src[1] << 8) | ((int32_t) ((int8_t) src[2]) << 16);
                chanBufs[(size_t) ch].setSample (0, (int) (readDone + f), (float) ((double) v / 8388608.0));
                src += 3;
            }
        }
        readDone += n;
    }

    // Classify channels via chna -> axml
    std::vector<int> bedIdx;
    struct ObjImport
    {
        int chIdx;
        torq::String name;
        torq::String packId;
        BinauralMode bm;
        const ParsedAxml::ParsedChannel* chDef;
    };
    std::vector<ObjImport> objImports;

    for (const auto& ce : chnaEntries)
    {
        const int idx = (int) ce.trackIndex - 1;
        if (idx < 0 || idx >= numChannels)
            continue;

        torq::String acId;
        if (auto itT = parsed.trackToStream.find (ce.trackFormatRef); itT != parsed.trackToStream.end())
            if (auto itS = parsed.streamToChannel.find (itT->second); itS != parsed.streamToChannel.end())
                acId = itS->second;

        const ParsedAxml::ParsedChannel* chDef = nullptr;
        if (auto itC = parsed.channels.find (acId); itC != parsed.channels.end())
            chDef = &itC->second;

        const bool isBed = (chDef != nullptr && chDef->typeLabel == "0001")
                        || ce.packFormatRef.startsWith ("AP_0001");

        if (isBed)
        {
            bedIdx.push_back (idx);
        }
        else
        {
            ObjImport oi;
            oi.chIdx = idx;
            oi.name = parsed.objectNames.count (ce.trackUid) ? parsed.objectNames[ce.trackUid]
                    : (chDef != nullptr && chDef->name.isNotEmpty() ? chDef->name : ("Object " + torq::String (idx + 1)));
            oi.packId = ce.packFormatRef;
            oi.bm = parsed.objectBinaural.count (ce.trackUid) ? parsed.objectBinaural[ce.trackUid] : BinauralMode::mid;
            oi.chDef = chDef;
            objImports.push_back (std::move (oi));
        }
    }

    // Create bed track(s): pack 5.1 (6ch) or 7.1 (8ch) or L/R stereo bed + heights into Torqwave tracks
    if (bedIdx.size() >= 2)
    {
        auto& bedTrack = res.state.addTrack();
        bedTrack.name = "7.1.2 Bed";
        bedTrack.spatialRole = SpatialRole::bed;
        const int takeCh = (bedIdx.size() >= 8) ? 8 : (bedIdx.size() >= 6) ? 6 : 2;
        bedTrack.sevenOne = (takeCh == 8);
        bedTrack.fiveOne  = (takeCh == 6);

        torq::AudioBuffer<float> bedBuf (takeCh, (int) numFrames);
        for (int c = 0; c < takeCh; ++c)
            bedBuf.copyFrom (c, 0, chanBufs[(size_t) bedIdx[(size_t) c]], 0, 0, (int) numFrames);

        auto snap = AudioEdits::fromBuffer (std::move (bedBuf));
        SessionEdits::addClip (res.state, (int) res.state.tracks.size() - 1, file, snap, 0);

        // If 7.1.2 has height pair (Ltm/Rtm at bedIdx[8..9]), import as overhead stereo bed track
        if (bedIdx.size() >= 10)
        {
            auto& topTrack = res.state.addTrack();
            topTrack.name = "Bed Heights (Ltm/Rtm)";
            topTrack.spatialRole = SpatialRole::bed;
            topTrack.surroundPan = { 0.0f, 0.0f, 1.0f, SurroundPan::lfeOff, 1.0f, 0.0f };
            torq::AudioBuffer<float> topBuf (2, (int) numFrames);
            topBuf.copyFrom (0, 0, chanBufs[(size_t) bedIdx[8]], 0, 0, (int) numFrames);
            topBuf.copyFrom (1, 0, chanBufs[(size_t) bedIdx[9]], 0, 0, (int) numFrames);
            auto topSnap = AudioEdits::fromBuffer (std::move (topBuf));
            SessionEdits::addClip (res.state, (int) res.state.tracks.size() - 1, file, topSnap, 0);
        }
    }

    // Create discrete 3D Object tracks (merging stereo pairs sharing the same AP_0003xxxx packId!)
    size_t oi = 0;
    while (oi < objImports.size())
    {
        const bool pair = (oi + 1 < objImports.size() && objImports[oi].packId.isNotEmpty()
                           && objImports[oi].packId == objImports[oi + 1].packId);
        const auto& a = objImports[oi];

        auto& tr = res.state.addTrack();
        tr.name = a.name;
        tr.spatialRole = SpatialRole::object;
        tr.binauralMode = a.bm;
        tr.spatialObjectStereo = pair;

        torq::AudioBuffer<float> buf (pair ? 2 : 1, (int) numFrames);
        buf.copyFrom (0, 0, chanBufs[(size_t) a.chIdx], 0, 0, (int) numFrames);
        if (pair)
            buf.copyFrom (1, 0, chanBufs[(size_t) objImports[oi + 1].chIdx], 0, 0, (int) numFrames);

        auto snap = AudioEdits::fromBuffer (std::move (buf));
        SessionEdits::addClip (res.state, (int) res.state.tracks.size() - 1, file, snap, 0);

        // Apply static pan and/or time-varying X/Y/Z/size automation envelopes
        if (a.chDef != nullptr && ! a.chDef->blocks.empty())
        {
            const auto& blocksA = a.chDef->blocks;
            const auto* blocksB = (pair && objImports[oi + 1].chDef != nullptr && ! objImports[oi + 1].chDef->blocks.empty())
                                      ? &objImports[oi + 1].chDef->blocks : nullptr;

            auto midpointAt = [&] (size_t idx) -> SurroundPan
            {
                const auto& ka = blocksA[std::min (idx, blocksA.size() - 1)];
                SurroundPan p;
                if (blocksB != nullptr)
                {
                    const auto& kb = (*blocksB)[std::min (idx, blocksB->size() - 1)];
                    p.x = 0.5f * (ka.x + kb.x);
                    p.y = 0.5f * (ka.y + kb.y);
                    p.z = 0.5f * (ka.z + kb.z);
                    p.width = torq::jlimit (0.0f, 1.0f, std::abs (kb.x - ka.x) / (2.0f * 0.57735027f));
                    p.size = 0.5f * (ka.size + kb.size);
                }
                else
                {
                    p.x = ka.x; p.y = ka.y; p.z = ka.z; p.width = 0.0f; p.size = ka.size;
                }
                return p;
            };

            tr.surroundPan = midpointAt (0);

            if (blocksA.size() > 1)
            {
                Envelope ex, ey, ez, es;
                for (size_t b = 0; b < blocksA.size(); ++b)
                {
                    const auto frame = (torq::int64) std::llround (blocksA[b].rtimeSec * (double) sampleRate);
                    const auto p = midpointAt (b);
                    ex.points.push_back ({ frame, p.x });
                    ey.points.push_back ({ frame, p.y });
                    ez.points.push_back ({ frame, p.z });
                    es.points.push_back ({ frame, p.size });
                }
                tr.surroundEnvelopes[0] = std::move (ex);
                tr.surroundEnvelopes[1] = std::move (ey);
                tr.surroundEnvelopes[4] = std::move (ez);
                tr.surroundEnvelopes[5] = std::move (es);
            }
        }

        oi += pair ? 2 : 1;
    }

    res.state.addMaster();
    if (progress != nullptr)
        progress (1.0f);

    return res;
}
}
