#include "AdmBwf.h"
#include "AudioEdits.h"
#include "Loudness.h"
#include "SampleRateConverter.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <map>
#include <numeric>
#include <set>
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

    constexpr uint8_t kPcmSubFormatGuid[16] = {
        0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00,
        0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71
    };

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

    // Truncate a UTF-8 string cleanly at codepoint boundaries to at most maxBytes bytes
    torq::String truncateUtf8 (const torq::String& s, size_t maxBytes, const char* fallback)
    {
        std::string raw = s.trim().toStdString();
        if (raw.empty())
            raw = fallback;
        if (raw.size() <= maxBytes)
            return torq::String (raw);

        size_t len = maxBytes;
        // Back up past any UTF-8 continuation bytes (10xxxxxx)
        while (len > 0 && ((static_cast<unsigned char> (raw[len]) & 0xc0u) == 0x80u))
            --len;
        if (len == 0)
            return torq::String (fallback);
        return torq::String (raw.substr (0, len));
    }

    // Case-insensitive ADM ID normalization (lowercase) per ITU-R BS.2076 ADM-004
    std::string normId (const torq::String& s)
    {
        std::string out = s.trim().toStdString();
        for (char& c : out)
            c = (char) std::tolower ((unsigned char) c);
        return out;
    }

    std::string normIdStr (const std::string& s)
    {
        std::string out = s;
        for (char& c : out)
            c = (char) std::tolower ((unsigned char) c);
        return out;
    }

    bool isHexChars (const std::string& s, size_t pos, size_t len) noexcept
    {
        if (pos + len > s.size())
            return false;
        for (size_t i = 0; i < len; ++i)
        {
            const unsigned char c = (unsigned char) s[pos + i];
            const bool hex = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
            if (! hex)
                return false;
        }
        return true;
    }

    uint32_t parseHexSpan (const std::string& s, size_t pos, size_t len) noexcept
    {
        uint32_t v = 0;
        for (size_t i = 0; i < len; ++i)
        {
            const unsigned char c = (unsigned char) s[pos + i];
            uint32_t d = 0;
            if (c >= '0' && c <= '9') d = (uint32_t) (c - '0');
            else if (c >= 'a' && c <= 'f') d = 10u + (uint32_t) (c - 'a');
            else if (c >= 'A' && c <= 'F') d = 10u + (uint32_t) (c - 'A');
            v = (v << 4) | d;
        }
        return v;
    }

    // Strict ADM-002 / ADM-003 ID pattern validators
    bool isValidAprId (const std::string& s) noexcept
    {
        return s.size() == 8 && s.compare (0, 4, "apr_") == 0 && isHexChars (s, 4, 4) && parseHexSpan (s, 4, 4) >= 0x1000u;
    }

    bool isValidAcoId (const std::string& s) noexcept
    {
        return s.size() == 8 && s.compare (0, 4, "aco_") == 0 && isHexChars (s, 4, 4) && parseHexSpan (s, 4, 4) >= 0x1000u;
    }

    bool isValidAoId (const std::string& s) noexcept
    {
        return s.size() == 7 && s.compare (0, 3, "ao_") == 0 && isHexChars (s, 3, 4) && parseHexSpan (s, 3, 4) >= 0x1000u;
    }

    bool isValidApId (const std::string& s) noexcept
    {
        return s.size() == 11 && s.compare (0, 3, "ap_") == 0 && isHexChars (s, 3, 8)
            && parseHexSpan (s, 3, 4) != 0u && parseHexSpan (s, 7, 4) != 0u;
    }

    bool isValidAcId (const std::string& s) noexcept
    {
        return s.size() == 11 && s.compare (0, 3, "ac_") == 0 && isHexChars (s, 3, 8)
            && parseHexSpan (s, 3, 4) != 0u && parseHexSpan (s, 7, 4) != 0u;
    }

    bool isValidAbId (const std::string& s) noexcept
    {
        return s.size() == 20 && s.compare (0, 3, "ab_") == 0 && s[11] == '_'
            && isHexChars (s, 3, 8) && isHexChars (s, 12, 8)
            && parseHexSpan (s, 3, 4) != 0u && parseHexSpan (s, 7, 4) != 0u && parseHexSpan (s, 12, 8) >= 1u;
    }

    bool isValidAsId (const std::string& s) noexcept
    {
        return s.size() == 11 && s.compare (0, 3, "as_") == 0 && isHexChars (s, 3, 8)
            && parseHexSpan (s, 3, 4) != 0u && parseHexSpan (s, 7, 4) != 0u;
    }

    bool isValidAtId (const std::string& s) noexcept
    {
        return s.size() == 14 && s.compare (0, 3, "at_") == 0 && s[11] == '_'
            && isHexChars (s, 3, 8) && isHexChars (s, 12, 2)
            && parseHexSpan (s, 3, 4) != 0u && parseHexSpan (s, 7, 4) != 0u && parseHexSpan (s, 12, 2) >= 1u;
    }

    bool isValidAcPcmTrackRef (const std::string& s) noexcept
    {
        return s.size() == 14 && s.compare (0, 3, "ac_") == 0 && s.compare (11, 3, "_00") == 0
            && isHexChars (s, 3, 8) && parseHexSpan (s, 3, 4) != 0u && parseHexSpan (s, 7, 4) != 0u;
    }

    bool isValidAtuId (const std::string& s) noexcept
    {
        return s.size() == 12 && s.compare (0, 4, "atu_") == 0 && isHexChars (s, 4, 8) && parseHexSpan (s, 4, 8) >= 1u;
    }

    torq::String hexId (const char* prefix, uint32_t value, int hexDigits)
    {
        char buf[32];
        std::snprintf (buf, sizeof (buf), "%s%0*x", prefix, hexDigits, value);
        return torq::String (buf);
    }

    torq::String formatCoord (float v)
    {
        double clamped = (double) torq::jlimit (-1.0f, 1.0f, std::isfinite (v) ? v : 0.0f);
        if (std::abs (clamped) < 0.00005)
            clamped = 0.0; // normalize -0.0000 -> 0.0000 per DOLBY-001
        char buf[32];
        std::snprintf (buf, sizeof (buf), "%.4f", clamped);
        return torq::String (buf);
    }

    torq::String formatUnit (float v)
    {
        double clamped = (double) torq::jlimit (0.0f, 1.0f, std::isfinite (v) ? v : 0.0f);
        if (clamped < 0.00005)
            clamped = 0.0;
        char buf[32];
        std::snprintf (buf, sizeof (buf), "%.4f", clamped);
        return torq::String (buf);
    }

    torq::String formatGainLinear (float v)
    {
        // ADM-009 / DOLBY-011: do not clamp > 1.0 linear gains
        double g = (std::isfinite (v) && v > 0.0f) ? (double) v : 0.0;
        if (g < 1.0e-6)
            g = 0.0;
        char buf[32];
        std::snprintf (buf, sizeof (buf), "%.6f", g);
        return torq::String (buf);
    }

    //==========================================================================
    // Dolby Atmos Master ADM Profile v1.1 custom RoomCentric* 7.1.2 bed (Tables 2-11, 2-14)
    //==========================================================================
    struct DolbyBedChannelDef
    {
        const char* channelId;
        const char* blockId;
        const char* streamId;
        const char* trackId;
        const char* name;
        const char* speakerLabel;
        float x, y, z;
        bool isLfe;
    };

    static constexpr DolbyBedChannelDef kDolbyBed712[bedChannels] = {
        { "AC_00011001", "AB_00011001_00000001", "AS_00011001", "AT_00011001_01", "RoomCentricLeft",              "RC_L",   -1.0f,  1.0f,  0.0f, false },
        { "AC_00011002", "AB_00011002_00000001", "AS_00011002", "AT_00011002_01", "RoomCentricRight",             "RC_R",    1.0f,  1.0f,  0.0f, false },
        { "AC_00011003", "AB_00011003_00000001", "AS_00011003", "AT_00011003_01", "RoomCentricCenter",            "RC_C",    0.0f,  1.0f,  0.0f, false },
        { "AC_00011004", "AB_00011004_00000001", "AS_00011004", "AT_00011004_01", "RoomCentricLFE",               "RC_LFE", -1.0f,  1.0f, -1.0f, true  },
        { "AC_00011005", "AB_00011005_00000001", "AS_00011005", "AT_00011005_01", "RoomCentricLeftSideSurround",  "RC_Lss", -1.0f,  0.0f,  0.0f, false },
        { "AC_00011006", "AB_00011006_00000001", "AS_00011006", "AT_00011006_01", "RoomCentricRightSideSurround", "RC_Rss",  1.0f,  0.0f,  0.0f, false },
        { "AC_00011007", "AB_00011007_00000001", "AS_00011007", "AT_00011007_01", "RoomCentricLeftRearSurround",  "RC_Lrs", -1.0f, -1.0f,  0.0f, false },
        { "AC_00011008", "AB_00011008_00000001", "AS_00011008", "AT_00011008_01", "RoomCentricRightRearSurround", "RC_Rrs",  1.0f, -1.0f,  0.0f, false },
        { "AC_00011009", "AB_00011009_00000001", "AS_00011009", "AT_00011009_01", "RoomCentricLeftTopSurround",   "RC_Lts", -1.0f,  0.0f,  1.0f, false },
        { "AC_0001100a", "AB_0001100a_00000001", "AS_0001100a", "AT_0001100a_01", "RoomCentricRightTopSurround",  "RC_Rts",  1.0f,  0.0f,  1.0f, false }
    };

    // Allowed Dolby Profile v1.1 bed speaker label sequences (DOLBY-007 / DOLBY-008)
    bool isAllowedDolbyBedLabels (const std::vector<std::string>& labels)
    {
        static const std::vector<std::vector<std::string>> kAllowed = {
            { "RC_L", "RC_R" },
            { "RC_L", "RC_R", "RC_C" },
            { "RC_L", "RC_R", "RC_C", "RC_Ls", "RC_Rs" },
            { "RC_L", "RC_R", "RC_C", "RC_LFE", "RC_Ls", "RC_Rs" },
            { "RC_L", "RC_R", "RC_C", "RC_Lss", "RC_Rss", "RC_Lrs", "RC_Rrs" },
            { "RC_L", "RC_R", "RC_C", "RC_LFE", "RC_Lss", "RC_Rss", "RC_Lrs", "RC_Rrs" },
            { "RC_L", "RC_R", "RC_C", "RC_Lss", "RC_Rss", "RC_Lrs", "RC_Rrs", "RC_Lts", "RC_Rts" },
            { "RC_L", "RC_R", "RC_C", "RC_LFE", "RC_Lss", "RC_Rss", "RC_Lrs", "RC_Rrs", "RC_Lts", "RC_Rts" }
        };
        for (const auto& set : kAllowed)
            if (set == labels)
                return true;
        return false;
    }

    struct DolbySpeakerSpec
    {
        const char* label;
        const char* chName;
        float x, y, z;
    };

    static constexpr DolbySpeakerSpec kDolbySpeakers[] = {
        { "RC_L",   "RoomCentricLeft",              -1.0f,  1.0f,  0.0f },
        { "RC_R",   "RoomCentricRight",              1.0f,  1.0f,  0.0f },
        { "RC_C",   "RoomCentricCenter",             0.0f,  1.0f,  0.0f },
        { "RC_LFE", "RoomCentricLFE",               -1.0f,  1.0f, -1.0f },
        { "RC_Ls",  "RoomCentricLeftSurround",      -1.0f, -1.0f,  0.0f },
        { "RC_Rs",  "RoomCentricRightSurround",      1.0f, -1.0f,  0.0f },
        { "RC_Lss", "RoomCentricLeftSideSurround",  -1.0f,  0.0f,  0.0f },
        { "RC_Rss", "RoomCentricRightSideSurround",  1.0f,  0.0f,  0.0f },
        { "RC_Lrs", "RoomCentricLeftRearSurround",  -1.0f, -1.0f,  0.0f },
        { "RC_Rrs", "RoomCentricRightRearSurround",  1.0f, -1.0f,  0.0f },
        { "RC_Lts", "RoomCentricLeftTopSurround",   -1.0f,  0.0f,  1.0f },
        { "RC_Rts", "RoomCentricRightTopSurround",   1.0f,  0.0f,  1.0f }
    };

    const DolbySpeakerSpec* findDolbySpeaker (const std::string& label) noexcept
    {
        for (const auto& s : kDolbySpeakers)
            if (label == s.label)
                return &s;
        return nullptr;
    }

    //==========================================================================
    // ITU-R BS.2094-2 Common Definitions Embedded Table (CD-001..CD-008)
    //==========================================================================
    torq::String stripBs2094Urn (const torq::String& label)
    {
        const auto trimmed = label.trim();
        const std::string s = trimmed.toStdString();
        static constexpr const char* kPrefixes[] = {
            "urn:itu:bs:2051:0:speaker:",
            "urn:itu:bs:2051:0:pack:",
            "urn:itu:bs:2094:0:speaker:",
            "urn:itu:bs:2094:0:pack:"
        };
        const std::string low = normIdStr (s);
        for (const char* p : kPrefixes)
        {
            const size_t n = std::strlen (p);
            if (low.size() > n && low.compare (0, n, p) == 0)
                return torq::String (s.substr (n));
        }
        return trimmed;
    }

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

    struct CommonChannelDef
    {
        uint16_t code;         // xxxx in AC_0001xxxx (0001..07FF polar, 0800..0FFF cartesian)
        const char* name;
        const char* label;
        bool cartesian;
        float c0, c1, c2;      // (az, el, 1.0) if polar; (x, y, z) if cartesian
        bool isLfe;
    };

    // Exact ITU-R BS.2094-2 Table 1A (Polar) and Table 1B (Cartesian)
    // Note: Deprecated AC_0001001a and AC_0001001b are excluded per CD-004.
    static constexpr CommonChannelDef kBs2094Channels[] = {
        // Table 1A: Polar (0x0001..0x002c)
        { 0x0001, "FrontLeft",            "M+030",  false,   30.0f,   0.0f, 1.0f, false },
        { 0x0002, "FrontRight",           "M-030",  false,  -30.0f,   0.0f, 1.0f, false },
        { 0x0003, "FrontCentre",          "M+000",  false,    0.0f,   0.0f, 1.0f, false },
        { 0x0004, "LowFrequencyEffects",  "LFE",    false,    0.0f, -30.0f, 1.0f, true  },
        { 0x0005, "SurroundLeft",         "M+110",  false,  110.0f,   0.0f, 1.0f, false },
        { 0x0006, "SurroundRight",        "M-110",  false, -110.0f,   0.0f, 1.0f, false },
        { 0x0007, "FrontLeftOfCentre",    "M+022",  false,   22.5f,   0.0f, 1.0f, false },
        { 0x0008, "FrontRightOfCentre",   "M-022",  false,  -22.5f,   0.0f, 1.0f, false },
        { 0x0009, "BackCentre",           "M+180",  false,  180.0f,   0.0f, 1.0f, false },
        { 0x000a, "SideLeft",             "M+090",  false,   90.0f,   0.0f, 1.0f, false },
        { 0x000b, "SideRight",            "M-090",  false,  -90.0f,   0.0f, 1.0f, false },
        { 0x000c, "TopCentre",            "T+000",  false,    0.0f,  90.0f, 1.0f, false },
        { 0x000d, "TopFrontLeft",         "U+030",  false,   30.0f,  30.0f, 1.0f, false },
        { 0x000e, "TopFrontCentre",       "U+000",  false,    0.0f,  30.0f, 1.0f, false },
        { 0x000f, "TopFrontRight",        "U-030",  false,  -30.0f,  30.0f, 1.0f, false },
        { 0x0010, "TopSurroundLeft",      "U+110",  false,  110.0f,  30.0f, 1.0f, false },
        { 0x0011, "TopBackCentre",        "U+180",  false,  180.0f,  30.0f, 1.0f, false },
        { 0x0012, "TopSurroundRight",     "U-110",  false, -110.0f,  30.0f, 1.0f, false },
        { 0x0013, "TopSideLeft",          "U+090",  false,   90.0f,  30.0f, 1.0f, false },
        { 0x0014, "TopSideRight",         "U-090",  false,  -90.0f,  30.0f, 1.0f, false },
        { 0x0015, "BottomFrontCentre",    "B+000",  false,    0.0f, -30.0f, 1.0f, false },
        { 0x0016, "BottomFrontLeftMid",   "B+045",  false,   45.0f, -30.0f, 1.0f, false },
        { 0x0017, "BottomFrontRightMid",  "B-045",  false,  -45.0f, -30.0f, 1.0f, false },
        { 0x0018, "FrontLeftWide",        "M+060",  false,   60.0f,   0.0f, 1.0f, false },
        { 0x0019, "FrontRightWide",       "M-060",  false,  -60.0f,   0.0f, 1.0f, false },
        { 0x001c, "BackLeftMid",          "M+135",  false,  135.0f,   0.0f, 1.0f, false },
        { 0x001d, "BackRightMid",         "M-135",  false, -135.0f,   0.0f, 1.0f, false },
        { 0x001e, "TopBackLeftMid",       "U+135",  false,  135.0f,  30.0f, 1.0f, false },
        { 0x001f, "TopBackRightMid",      "U-135",  false, -135.0f,  30.0f, 1.0f, false },
        { 0x0020, "LowFrequencyEffects1", "LFE1",   false,   45.0f, -30.0f, 1.0f, true  },
        { 0x0021, "LowFrequencyEffects2", "LFE2",   false,  -45.0f, -30.0f, 1.0f, true  },
        { 0x0022, "TopFrontLeftMid",      "U+045",  false,   45.0f,  30.0f, 1.0f, false },
        { 0x0023, "TopFrontRightMid",     "U-045",  false,  -45.0f,  30.0f, 1.0f, false },
        { 0x0024, "FrontLeftScreen",      "M+SC",   false,   25.0f,   0.0f, 1.0f, false },
        { 0x0025, "FrontRightScreen",     "M-SC",   false,  -25.0f,   0.0f, 1.0f, false },
        { 0x0026, "FrontLeftMid",         "M+045",  false,   45.0f,   0.0f, 1.0f, false },
        { 0x0027, "FrontRightMid",        "M-045",  false,  -45.0f,   0.0f, 1.0f, false },
        { 0x0028, "UpperTopBackCentre",   "UH+180", false,  180.0f,  45.0f, 1.0f, false },
        { 0x0029, "BackLeft",             "M+150",  false,  150.0f,   0.0f, 1.0f, false },
        { 0x002a, "BackRight",            "M-150",  false, -150.0f,   0.0f, 1.0f, false },
        { 0x002b, "BottomFrontLeft",      "B+030",  false,   30.0f, -30.0f, 1.0f, false },
        { 0x002c, "BottomFrontRight",     "B-030",  false,  -30.0f, -30.0f, 1.0f, false },

        // Table 1B: Cartesian virtual cube (0x0801..0x082a)
        { 0x0801, "FrontLeft_Cart",           "M_FL",    true, -1.0f,  1.0f,  0.0f, false },
        { 0x0802, "FrontRight_Cart",          "M_FR",    true,  1.0f,  1.0f,  0.0f, false },
        { 0x0803, "FrontCentre_Cart",         "M_FC",    true,  0.0f,  1.0f,  0.0f, false },
        { 0x0804, "LowFrequencyEffects_Cart", "LFE",     true,  0.0f,  1.0f, -1.0f, true  },
        { 0x0805, "BackLeft_Cart",            "M_BL",    true, -1.0f, -1.0f,  0.0f, false },
        { 0x0806, "BackRight_Cart",           "M_BR",    true,  1.0f, -1.0f,  0.0f, false },
        { 0x0807, "FrontLeftCentreMid_Cart",  "M_FL50",  true, -0.5f,  1.0f,  0.0f, false },
        { 0x0808, "FrontRightCentreMid_Cart", "M_FR50",  true,  0.5f,  1.0f,  0.0f, false },
        { 0x0809, "BackCentre_Cart",          "M_BC",    true,  0.0f, -1.0f,  0.0f, false },
        { 0x080a, "SideLeft_Cart",            "M_SL",    true, -1.0f,  0.0f,  0.0f, false },
        { 0x080b, "SideRight_Cart",           "M_SR",    true,  1.0f,  0.0f,  0.0f, false },
        { 0x080c, "TopCentre_Cart",           "U_TC",    true,  0.0f,  0.0f,  1.0f, false },
        { 0x080d, "TopFrontLeft_Cart",        "U_FL",    true, -1.0f,  1.0f,  1.0f, false },
        { 0x080e, "TopFrontCentre_Cart",      "U_FC",    true,  0.0f,  1.0f,  1.0f, false },
        { 0x080f, "TopFrontRight_Cart",       "U_FR",    true,  1.0f,  1.0f,  1.0f, false },
        { 0x0810, "TopBackLeft_Cart",         "U_BL",    true, -1.0f, -1.0f,  1.0f, false },
        { 0x0811, "TopBackCentre_Cart",       "U_BC",    true,  0.0f, -1.0f,  1.0f, false },
        { 0x0812, "TopBackRight_Cart",        "U_BR",    true,  1.0f, -1.0f,  1.0f, false },
        { 0x0813, "TopSideLeft_Cart",         "U_SL",    true, -1.0f,  0.0f,  1.0f, false },
        { 0x0814, "TopSideRight_Cart",        "U_SR",    true,  1.0f,  0.0f,  1.0f, false },
        { 0x0815, "BottomFrontCentre_Cart",   "B_FC",    true,  0.0f,  1.0f, -1.0f, false },
        { 0x0816, "BottomFrontLeft_Cart",     "B_FL",    true, -1.0f,  1.0f, -1.0f, false },
        { 0x0817, "BottomFrontRight_Cart",    "B_FR",    true,  1.0f,  1.0f, -1.0f, false },
        { 0x0818, "FrontSideLeftFar_Cart",    "M_FSL67", true, -1.0f,  0.667f, 0.0f, false },
        { 0x0819, "FrontSideRightFar_Cart",   "M_FSR67", true,  1.0f,  0.667f, 0.0f, false },
        { 0x0820, "LowFrequencyEffects1_Cart","LFE1",    true, -1.0f,  1.0f, -1.0f, true  },
        { 0x0821, "LowFrequencyEffects2_Cart","LFE2",    true,  1.0f,  1.0f, -1.0f, true  },
        { 0x0824, "FrontLeftScreen_Cart",     "M_FLSc",  true, -0.5f,  1.0f,  0.0f, false },
        { 0x0825, "FrontRightScreen_Cart",    "M_FRSc",  true,  0.5f,  1.0f,  0.0f, false },
        { 0x0828, "TopBackCentreFar_Cart",    "U_BC67",  true,  0.0f, -0.667f, 1.0f, false },
        { 0x0829, "BackLeftCentreMid_Cart",   "M_BL50",  true, -0.5f, -1.0f,  0.0f, false },
        { 0x082a, "BackRightCentreMid_Cart",  "M_BR50",  true,  0.5f, -1.0f,  0.0f, false }
    };

    // BS.2094-2 Cartesian 7.1.2 ordered channel IDs for ITU BS.2076-3 export (AP_00010816)
    static constexpr uint16_t kBs2094Bed712Cart[bedChannels] = {
        0x0801, 0x0802, 0x0803, 0x0804, 0x080a, 0x080b, 0x0805, 0x0806, 0x0813, 0x0814
    };

    struct CommonPackDef
    {
        uint16_t code;
        const char* name;
        int numChannels;
        uint16_t channels[16];
    };

    // Exact ITU-R BS.2094-2 Tables 2A & 2B for key layouts (CD-003; AP_00010011 deprecated & excluded per CD-004)
    static constexpr CommonPackDef kBs2094Packs[] = {
        // Polar packs
        { 0x0001, "mono_(0+1+0)",              1, { 0x0003 } },
        { 0x0002, "stereo_(0+2+0)",            2, { 0x0001, 0x0002 } },
        { 0x000a, "3.0_(0+3+0)",               3, { 0x0001, 0x0002, 0x0003 } },
        { 0x000c, "5.0_(0+5+0)",               5, { 0x0001, 0x0002, 0x0003, 0x0005, 0x0006 } },
        { 0x0003, "5.1_(0+5+0)",               6, { 0x0001, 0x0002, 0x0003, 0x0004, 0x0005, 0x0006 } },
        { 0x001b, "7.0back_(0+7+0)",           7, { 0x0001, 0x0002, 0x0003, 0x000a, 0x000b, 0x001c, 0x001d } },
        { 0x000f, "7.1back_(0+7+0)",           8, { 0x0001, 0x0002, 0x0003, 0x0004, 0x000a, 0x000b, 0x001c, 0x001d } },
        { 0x0016, "9.1topside_7.1.2_(2+7+0)", 10, { 0x0001, 0x0002, 0x0003, 0x0004, 0x000a, 0x000b, 0x001c, 0x001d, 0x0013, 0x0014 } },
        { 0x0005, "9.1_5.1.4_(4+5+0)",        10, { 0x0001, 0x0002, 0x0003, 0x0004, 0x0005, 0x0006, 0x000d, 0x000f, 0x0010, 0x0012 } },
        { 0x0017, "11.1_7.1.4_(4+7+0)",       12, { 0x0001, 0x0002, 0x0003, 0x0004, 0x000a, 0x000b, 0x001c, 0x001d, 0x0022, 0x0023, 0x001e, 0x001f } },
        { 0x0019, "15.1_9.1.6_(6+9+0)",       16, { 0x0001, 0x0002, 0x0003, 0x0004, 0x000a, 0x000b, 0x001c, 0x001d, 0x0018, 0x0019, 0x0022, 0x0023, 0x0013, 0x0014, 0x001e, 0x001f } },
        // Cartesian packs
        { 0x0801, "mono_(0+1+0)",              1, { 0x0803 } },
        { 0x0802, "stereo_(0+2+0)",            2, { 0x0801, 0x0802 } },
        { 0x080a, "3.0_(0+3+0)",               3, { 0x0801, 0x0802, 0x0803 } },
        { 0x080c, "5.0_(0+5+0)",               5, { 0x0801, 0x0802, 0x0803, 0x0805, 0x0806 } },
        { 0x0803, "5.1_(0+5+0)",               6, { 0x0801, 0x0802, 0x0803, 0x0804, 0x0805, 0x0806 } },
        { 0x081b, "7.0back_(0+7+0)",           7, { 0x0801, 0x0802, 0x0803, 0x080a, 0x080b, 0x0805, 0x0806 } },
        { 0x080f, "7.1back_(0+7+0)",           8, { 0x0801, 0x0802, 0x0803, 0x0804, 0x080a, 0x080b, 0x0805, 0x0806 } },
        { 0x0816, "9.1topside_7.1.2_(2+7+0)", 10, { 0x0801, 0x0802, 0x0803, 0x0804, 0x080a, 0x080b, 0x0805, 0x0806, 0x0813, 0x0814 } },
        { 0x0805, "9.1_5.1.4_(4+5+0)",        10, { 0x0801, 0x0802, 0x0803, 0x0804, 0x0805, 0x0806, 0x080d, 0x080f, 0x0810, 0x0812 } },
        { 0x0817, "11.1_7.1.4_(4+7+0)",       12, { 0x0801, 0x0802, 0x0803, 0x0804, 0x080a, 0x080b, 0x0805, 0x0806, 0x080d, 0x080f, 0x0810, 0x0812 } },
        { 0x0819, "15.1_9.1.6_(6+9+0)",       16, { 0x0801, 0x0802, 0x0803, 0x0804, 0x080a, 0x080b, 0x0805, 0x0806, 0x0818, 0x0819, 0x080d, 0x080f, 0x0813, 0x0814, 0x0810, 0x0812 } }
    };

    const CommonChannelDef* findBs2094Channel (const std::string& acNorm) noexcept
    {
        if (acNorm.size() != 11 || acNorm.compare (0, 7, "ac_0001") != 0 || ! isHexChars (acNorm, 7, 4))
            return nullptr;
        const uint16_t code = (uint16_t) parseHexSpan (acNorm, 7, 4);
        for (const auto& c : kBs2094Channels)
            if (c.code == code)
                return &c;
        return nullptr;
    }

    const CommonPackDef* findBs2094Pack (const std::string& apNorm) noexcept
    {
        if (apNorm.size() != 11 || apNorm.compare (0, 7, "ap_0001") != 0 || ! isHexChars (apNorm, 7, 4))
            return nullptr;
        const uint16_t code = (uint16_t) parseHexSpan (apNorm, 7, 4);
        for (const auto& p : kBs2094Packs)
            if (p.code == code)
                return &p;
        return nullptr;
    }

    //==========================================================================
    // BWF v2 bext encoding / validation (BW64-012, BASE-001)
    //==========================================================================
    int16_t encodeBextLoudness (double val, double minV, double maxV) noexcept
    {
        if (! std::isfinite (val) || val < minV || val > maxV)
            return (int16_t) 0x7fff;
        const double sgn = (val < 0.0) ? -1.0 : 1.0;
        const int scaled = (int) std::trunc (val * 100.0 + sgn * 0.5);
        const int minI = (int) std::llround (minV * 100.0);
        const int maxI = (int) std::llround (maxV * 100.0);
        return (int16_t) torq::jlimit (minI, maxI, scaled);
    }

    std::vector<uint8_t> buildBextChunk (const torq::String& description,
                                         const torq::String& originator,
                                         uint64_t timeReference,
                                         const torq::String& originationDateOverride,
                                         const torq::String& originationTimeOverride)
    {
        // EBU Tech 3285 v2 bext payload = 602 bytes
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

        if (originationDateOverride.isNotEmpty() && originationTimeOverride.isNotEmpty())
        {
            copyStr (320, 10, originationDateOverride);
            copyStr (330, 8, originationTimeOverride);
        }
        else
        {
            std::time_t now = std::time (nullptr);
            std::tm tmBuf {};
           #if defined(_WIN32)
            gmtime_s (&tmBuf, &now);
           #else
            gmtime_r (&now, &tmBuf);
           #endif
            char dateStr[40], timeStr[32];
            std::snprintf (dateStr, sizeof (dateStr), "%04d-%02d-%02d", tmBuf.tm_year + 1900, tmBuf.tm_mon + 1, tmBuf.tm_mday);
            std::snprintf (timeStr, sizeof (timeStr), "%02d:%02d:%02d", tmBuf.tm_hour, tmBuf.tm_min, tmBuf.tm_sec);
            copyStr (320, 10, originationDateOverride.isNotEmpty() ? originationDateOverride : torq::String (dateStr));
            copyStr (330, 8,  originationTimeOverride.isNotEmpty() ? originationTimeOverride : torq::String (timeStr));
        }

        writeLE32 (p.data() + 338, (uint32_t) (timeReference & 0xffffffffull));
        writeLE32 (p.data() + 342, (uint32_t) ((timeReference >> 32) & 0xffffffffull));
        writeLE16 (p.data() + 346, 2);   // BWF Version 2 (EBU Tech 3285 v2)

        // Initialize all 5 loudness fields to 0x7FFF (unused sentinel)
        for (int i = 0; i < 5; ++i)
            writeLE16 (p.data() + 412 + (size_t) i * 2u, 0x7fffu);

        // Reserved bytes [422..601] (180 bytes) remain 0x00
        return p;
    }

    struct ParsedBext
    {
        bool valid = false;
        uint16_t version = 0;
        uint64_t timeReference = 0;
        bool hasLoudness = false;
        double integratedLoudness = -HUGE_VAL;
        double loudnessRange = -HUGE_VAL;
        double maxTruePeak = -HUGE_VAL;
        double maxMomentary = -HUGE_VAL;
        double maxShortTerm = -HUGE_VAL;
        bool reservedAllZero = true;
    };

    ParsedBext parseBextPayload (const uint8_t* p, size_t len, torq::StringArray* warnings)
    {
        ParsedBext b;
        if (p == nullptr || len < 602)
        {
            if (warnings != nullptr)
                warnings->add ("bext chunk shorter than 602-byte EBU Tech 3285 header.");
            return b;
        }
        b.valid = true;
        b.timeReference = readLE64 (p + 338);
        b.version = readLE16 (p + 346);

        for (size_t i = 422; i < 602; ++i)
        {
            if (p[i] != 0)
            {
                b.reservedAllZero = false;
                break;
            }
        }
        if (! b.reservedAllZero && warnings != nullptr)
            warnings->add ("bext Reserved bytes [422..601] are not all zero.");

        if (b.version >= 2)
        {
            auto readField = [&] (size_t off, int minV, int maxV, double& dst) -> bool
            {
                const int16_t raw = (int16_t) readLE16 (p + off);
                if (raw == 0x7fff)
                    return false;
                if (raw < minV || raw > maxV)
                    return false;
                dst = (double) raw / 100.0;
                return true;
            };
            if (readField (412, -9999, 9999, b.integratedLoudness))
                b.hasLoudness = true;
            (void) readField (414, 0, 9999, b.loudnessRange);
            (void) readField (416, -9999, 9999, b.maxTruePeak);
            (void) readField (418, -9999, 9999, b.maxMomentary);
            (void) readField (420, -9999, 9999, b.maxShortTerm);
        }
        return b;
    }

    //==========================================================================
    // Stateful Kaiser-sinc streaming resampler (DOLBY-019: zero boundary clicks,
    // exact output frame count without cumulative rounding drift)
    //==========================================================================
    class StreamingResampler
    {
    public:
        StreamingResampler (int numChannels, double inRate, double outRate)
            : channels (torq::jmax (1, numChannels)), srcRate (inRate), dstRate (outRate)
        {
            const double minRatio = torq::jmin (1.0, outRate / inRate);
            const double cutoff = 0.5 * (0.455 + 0.5) * minRatio;
            const double transition = (0.5 - 0.455) * minRatio;
            const double attenDb = 110.0;
            const double length = (attenDb - 7.95) / (14.36 * transition);
            const double beta = 0.1102 * (attenDb - 8.7);

            half = torq::jlimit (16, 128, (int) std::ceil (length * 0.5));
            taps = 2 * half;

            auto isWhole = [] (double r) { return std::abs (r - std::round (r)) < 1.0e-9 && r >= 1.0; };
            if (isWhole (inRate) && isWhole (outRate))
            {
                const int64_t inI = (int64_t) std::llround (inRate);
                const int64_t outI = (int64_t) std::llround (outRate);
                const int64_t g = std::gcd (inI, outI);
                up = outI / g;
                down = inI / g;
                exact = (up <= 4096);
            }
            phases = exact ? (int) up : 4096;
            const int rows = exact ? phases : phases + 1;
            table.resize ((size_t) rows * (size_t) taps);

            auto besselI0 = [] (double x)
            {
                double sum = 1.0, term = 1.0;
                for (int k = 1; k < 200; ++k)
                {
                    term *= (x / (2.0 * k)) * (x / (2.0 * k));
                    sum += term;
                    if (term < sum * 1.0e-16)
                        break;
                }
                return sum;
            };
            const double i0Beta = besselI0 (beta);
            std::vector<double> coeffs ((size_t) taps);
            for (int p = 0; p < rows; ++p)
            {
                double sum = 0.0;
                for (int k = 0; k < taps; ++k)
                {
                    const double x = (double) p / (double) phases + (double) (half - 1 - k);
                    const double r = x / (double) half;
                    const double w = std::abs (r) >= 1.0 ? 0.0 : besselI0 (beta * std::sqrt (1.0 - r * r)) / i0Beta;
                    const double u = 2.0 * cutoff * x;
                    const double sinc = std::abs (u) < 1.0e-12 ? 1.0
                        : std::sin (torq::MathConstants<double>::pi * u) / (torq::MathConstants<double>::pi * u);
                    coeffs[(size_t) k] = 2.0 * cutoff * sinc * w;
                    sum += coeffs[(size_t) k];
                }
                for (int k = 0; k < taps; ++k)
                    table[(size_t) p * (size_t) taps + (size_t) k] = (float) (coeffs[(size_t) k] / sum);
            }

            // Initialize history buffers with `half` leading zeros for centered linear-phase filtering
            history.assign ((size_t) channels, std::vector<float> ((size_t) half, 0.0f));
            bufBaseFrame = -half;
        }

        void push (const torq::AudioBuffer<float>& input, int numInFrames, torq::AudioBuffer<float>& output)
        {
            if (numInFrames <= 0)
            {
                output.setSize (channels, 0, false, false, true);
                return;
            }

            const int copyCh = torq::jmin (channels, input.getNumChannels());
            for (int c = 0; c < channels; ++c)
            {
                auto& h = history[(size_t) c];
                const size_t oldSz = h.size();
                h.resize (oldSz + (size_t) numInFrames, 0.0f);
                if (c < copyCh)
                    std::memcpy (h.data() + oldSz, input.getReadPointer (c), (size_t) numInFrames * sizeof (float));
            }
            totalInFrames += numInFrames;

            // Evaluate all output frames whose rightmost tap (i + half) is strictly available (< totalInFrames)
            const int64_t availEndFrame = bufBaseFrame + (int64_t) history[0].size();
            int64_t endOut = totalOutFrames;
            while (true)
            {
                const int64_t i = inputIndexFor (endOut);
                if (i + half >= availEndFrame)
                    break;
                ++endOut;
            }

            emitRange (totalOutFrames, endOut, output);
            totalOutFrames = endOut;
            compact();
        }

        void flush (torq::AudioBuffer<float>& output)
        {
            const int64_t targetTotalOut = exact
                ? (totalInFrames * up + down - 1) / down
                : (int64_t) std::ceil ((double) totalInFrames * dstRate / srcRate);

            if (totalOutFrames >= targetTotalOut)
            {
                output.setSize (channels, 0, false, false, true);
                return;
            }

            // Append enough trailing zeros to cover the last filter half-width
            const int64_t lastNeededI = inputIndexFor (targetTotalOut - 1);
            const int64_t neededEnd = lastNeededI + half + 4;
            const int64_t curEnd = bufBaseFrame + (int64_t) history[0].size();
            if (neededEnd > curEnd)
            {
                const size_t pad = (size_t) (neededEnd - curEnd);
                for (auto& h : history)
                    h.insert (h.end(), pad, 0.0f);
            }

            emitRange (totalOutFrames, targetTotalOut, output);
            totalOutFrames = targetTotalOut;
            compact();
        }

    private:
        int64_t inputIndexFor (int64_t outIdx) const noexcept
        {
            if (exact)
                return (outIdx * down) / up;
            return (int64_t) std::floor ((double) outIdx * (srcRate / dstRate));
        }

        void emitRange (int64_t firstOut, int64_t lastOut, torq::AudioBuffer<float>& output) const
        {
            const int nOut = (int) torq::jmax<int64_t> (0, lastOut - firstOut);
            output.setSize (channels, nOut, false, false, true);
            if (nOut == 0)
                return;

            for (int c = 0; c < channels; ++c)
            {
                const float* h = history[(size_t) c].data();
                float* dst = output.getWritePointer (c);
                for (int k = 0; k < nOut; ++k)
                {
                    const int64_t n = firstOut + k;
                    if (exact)
                    {
                        const int64_t t = n * down;
                        const int64_t i = t / up;
                        const int p = (int) (t % up);
                        const float* row = table.data() + (size_t) p * (size_t) taps;
                        const int64_t startIdx = (i - half + 1) - bufBaseFrame;
                        double acc = 0.0;
                        const float* src = h + startIdx;
                        for (int j = 0; j < taps; ++j)
                            acc += (double) row[j] * (double) src[j];
                        dst[k] = (float) acc;
                    }
                    else
                    {
                        const double t = (double) n * (srcRate / dstRate);
                        const int64_t i = (int64_t) std::floor (t);
                        const double pos = (t - (double) i) * (double) phases;
                        const int p = torq::jmin (phases - 1, (int) pos);
                        const double a = pos - (double) p;
                        const float* r0 = table.data() + (size_t) p * (size_t) taps;
                        const float* r1 = table.data() + (size_t) (p + 1) * (size_t) taps;
                        const int64_t startIdx = (i - half + 1) - bufBaseFrame;
                        const float* src = h + startIdx;
                        double s0 = 0.0, s1 = 0.0;
                        for (int j = 0; j < taps; ++j)
                        {
                            const double sv = (double) src[j];
                            s0 += (double) r0[j] * sv;
                            s1 += (double) r1[j] * sv;
                        }
                        dst[k] = (float) (s0 + a * (s1 - s0));
                    }
                }
            }
        }

        void compact()
        {
            const int64_t nextI = inputIndexFor (totalOutFrames);
            const int64_t keepFrom = nextI - half;
            const int64_t drop = keepFrom - bufBaseFrame;
            if (drop > 4096 && drop < (int64_t) history[0].size())
            {
                for (auto& h : history)
                    h.erase (h.begin(), h.begin() + (ptrdiff_t) drop);
                bufBaseFrame += drop;
            }
        }

        int channels = 1;
        double srcRate = 48000.0;
        double dstRate = 48000.0;
        int half = 32;
        int taps = 64;
        int phases = 1;
        bool exact = false;
        int64_t up = 1;
        int64_t down = 1;
        std::vector<float> table;
        std::vector<std::vector<float>> history;
        int64_t bufBaseFrame = 0;
        int64_t totalInFrames = 0;
        int64_t totalOutFrames = 0;
    };

    //==========================================================================
    // ITU-R BS.1770-5 Annex 1 K-weighting + Annex 2 4x True-Peak (48-tap FIR)
    //==========================================================================
    struct Bs1770KFilter
    {
        double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;
        double z1 = 0.0, z2 = 0.0;

        double tick (double x) noexcept
        {
            const double y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            return y;
        }
    };

    std::pair<Bs1770KFilter, Bs1770KFilter> makeBs1770KFilters (double rate) noexcept
    {
        std::pair<Bs1770KFilter, Bs1770KFilter> f;
        if (std::abs (rate - 48000.0) < 0.5)
        {
            // Exact normative ITU-R BS.1770-5 Table 1 (Stage 1) and Table 2 (Stage 2) coefficients at 48 kHz
            f.first  = { 1.53512485958697, -2.69169618940638, 1.19839281085285,
                        -1.69065929318241,  0.73248077421585, 0.0, 0.0 };
            f.second = { 1.0, -2.0, 1.0,
                        -1.99004745483398,  0.99007225036621, 0.0, 0.0 };
            return f;
        }

        // Redesign matching the 48 kHz BS.1770-5 frequency response for other sample rates (e.g. 96 kHz)
        {
            const double f0 = 1681.974450955533, gDb = 3.999843853973347, q = 0.7071752369554196;
            const double k = std::tan (torq::MathConstants<double>::pi * f0 / rate);
            const double vh = std::pow (10.0, gDb / 20.0);
            const double vb = std::pow (vh, 0.4996667741545416);
            const double a0 = 1.0 + k / q + k * k;
            f.first = { (vh + vb * k / q + k * k) / a0, 2.0 * (k * k - vh) / a0, (vh - vb * k / q + k * k) / a0,
                        2.0 * (k * k - 1.0) / a0, (1.0 - k / q + k * k) / a0, 0.0, 0.0 };
        }
        {
            const double f0 = 38.13547087602444, q = 0.5003270373238773;
            const double k = std::tan (torq::MathConstants<double>::pi * f0 / rate);
            const double a0 = 1.0 + k / q + k * k;
            // Match Table 2's unnormalized [1, -2, 1] passband gain (a0_48 = 1.0049950268)
            const double k48 = std::tan (torq::MathConstants<double>::pi * f0 / 48000.0);
            const double a0_48 = 1.0 + k48 / q + k48 * k48;
            const double gain = a0_48 / a0;
            f.second = { gain, -2.0 * gain, gain,
                         2.0 * (k * k - 1.0) / a0, (1.0 - k / q + k * k) / a0, 0.0, 0.0 };
        }
        return f;
    }

    // Exact ITU-R BS.1770-5 Annex 2 48-tap 4-phase FIR interpolating filter (4x oversampling)
    struct Bs1770TruePeak4x
    {
        static constexpr double kCoeffs[4][12] = {
            {  0.0017089843750,  0.0109863281250, -0.0196533203125,  0.0332031250000,
              -0.0594482421875,  0.1373291015625,  0.9721679687500, -0.1022949218750,
               0.0476074218750, -0.0266113281250,  0.0148925781250, -0.0083007812500 },
            { -0.0291748046875,  0.0292968750000, -0.0517578125000,  0.0891113281250,
              -0.1665039062500,  0.4650878906250,  0.7797851562500, -0.2003173828125,
               0.1015625000000, -0.0582275390625,  0.0330810546875, -0.0189208984375 },
            { -0.0189208984375,  0.0330810546875, -0.0582275390625,  0.1015625000000,
              -0.2003173828125,  0.7797851562500,  0.4650878906250, -0.1665039062500,
               0.0891113281250, -0.0517578125000,  0.0292968750000, -0.0291748046875 },
            { -0.0083007812500,  0.0148925781250, -0.0266113281250,  0.0476074218750,
              -0.1022949218750,  0.9721679687500,  0.1373291015625, -0.0594482421875,
               0.0332031250000, -0.0196533203125,  0.0109863281250,  0.0017089843750 }
        };

        double delay[12] {};
        int pos = 0;

        double tick (double x) noexcept
        {
            delay[pos] = x;
            double peak = std::abs (x);
            for (int ph = 0; ph < 4; ++ph)
            {
                double acc = 0.0;
                int idx = pos;
                for (int k = 0; k < 12; ++k)
                {
                    acc += kCoeffs[ph][k] * delay[idx];
                    if (--idx < 0) idx = 11;
                }
                peak = torq::jmax (peak, std::abs (acc));
            }
            if (++pos >= 12) pos = 0;
            return peak;
        }
    };

    //==========================================================================
    // Quantized keyframe sampling (ADM-006: zero rounding overlap/gap)
    //==========================================================================
    bool samePos (const BlockKeyframe& a, const BlockKeyframe& b) noexcept
    {
        return std::abs (a.x - b.x) < 5.0e-4f
            && std::abs (a.y - b.y) < 5.0e-4f
            && std::abs (a.z - b.z) < 5.0e-4f
            && std::abs (a.size - b.size) < 5.0e-4f
            && std::abs (a.gain - b.gain) < 5.0e-4f;
    }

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
            k.width = pan.size;
            k.depth = pan.size;
            k.height = pan.size;
            k.gain = 1.0f;
            return k;
        };

        if (! animated)
        {
            auto k = evalAt (range.getStart());
            k.rtimeSec = 0.0;
            k.durationSec = totalSec;
            k.hasRtime = true;
            k.hasDuration = true;
            return { k };
        }

        // Quantize to 10 us ticks (100000 ticks/sec) so decimal 5-digit formatting has zero overlap/gap
        constexpr double kTicksPerSec = 100000.0;
        const uint64_t totalTicks = torq::jmax<uint64_t> (1ull, (uint64_t) std::llround (totalSec * kTicksPerSec));
        const double step = torq::jlimit (0.005, 1.0, stepSec);
        const uint64_t stepTicks = torq::jmax<uint64_t> (1ull, (uint64_t) std::llround (step * kTicksPerSec));

        std::vector<BlockKeyframe> out;
        uint64_t t0Ticks = 0;
        while (t0Ticks < totalTicks)
        {
            const uint64_t t1Ticks = std::min (totalTicks, t0Ticks + stepTicks);
            const double t0 = (double) t0Ticks / kTicksPerSec;
            const double t1 = (double) t1Ticks / kTicksPerSec;

            const auto frame = range.getStart() + (torq::int64) std::llround (t0 * sessionSampleRate);
            auto k = evalAt (frame);
            k.rtimeSec = t0;
            k.durationSec = (double) (t1Ticks - t0Ticks) / kTicksPerSec;
            k.hasRtime = true;
            k.hasDuration = true;

            if (! out.empty() && samePos (out.back(), k))
                out.back().durationSec = t1 - out.back().rtimeSec;
            else
                out.push_back (k);

            t0Ticks = t1Ticks;
        }

        if (out.empty())
        {
            auto k = evalAt (range.getStart());
            k.rtimeSec = 0.0;
            k.durationSec = totalSec;
            k.hasRtime = true;
            k.hasDuration = true;
            out.push_back (k);
        }
        return out;
    }

    //==========================================================================
    // Dolby Profile v1.1 Zone Exclusion Set Verification (DOLBY-012)
    //==========================================================================
    struct ZoneBox
    {
        float minX, maxX, minY, maxY, minZ, maxZ;
    };

    bool boxClose (const ZoneBox& a, const ZoneBox& b) noexcept
    {
        constexpr float tol = 1.0e-3f;
        return std::abs (a.minX - b.minX) <= tol && std::abs (a.maxX - b.maxX) <= tol
            && std::abs (a.minY - b.minY) <= tol && std::abs (a.maxY - b.maxY) <= tol
            && std::abs (a.minZ - b.minZ) <= tol && std::abs (a.maxZ - b.maxZ) <= tol;
    }

    bool isAllowedDolbyZoneExclusion (const std::map<std::string, ZoneBox>& zones)
    {
        if (zones.empty())
            return false;

        auto remaining = zones;
        // Optional elevation pair ZB + ZT
        const bool hasZB = remaining.count ("ZB") > 0;
        const bool hasZT = remaining.count ("ZT") > 0;
        if (hasZB != hasZT)
            return false;
        if (hasZB)
        {
            if (! boxClose (remaining["ZB"], { -1.0f, 1.0f, -1.0f, 1.0f, -1.0f, -0.4995f })
                || ! boxClose (remaining["ZT"], { -1.0f, 1.0f, -1.0f, 1.0f, 0.4995f, 1.0f }))
                return false;
            remaining.erase ("ZB");
            remaining.erase ("ZT");
        }
        if (remaining.empty())
            return true;

        // Check against the 5 allowed basic Dolby zone sets
        if (remaining.size() == 1 && remaining.count ("ZM1")
            && boxClose (remaining["ZM1"], { -1.0f, 1.0f, -1.0f, -0.41934f, -0.499f, 0.499f }))
            return true;
        if (remaining.size() == 2 && remaining.count ("ZM2L") && remaining.count ("ZM2R")
            && boxClose (remaining["ZM2L"], { -1.0f, -0.75806f, -0.41934f, 0.83871f, -0.499f, 0.499f })
            && boxClose (remaining["ZM2R"], {  0.75806f, 1.0f, -0.41934f, 0.83871f, -0.499f, 0.499f }))
            return true;
        if (remaining.size() == 4 && remaining.count ("ZM3L") && remaining.count ("ZM3Lss")
            && remaining.count ("ZM3R") && remaining.count ("ZM3Rss")
            && boxClose (remaining["ZM3L"],   { -1.0f, -0.16129f,  0.5f,    1.0f,     -0.499f, 0.499f })
            && boxClose (remaining["ZM3Lss"], { -1.0f, -0.51611f, -0.707f,  0.49999f, -0.499f, 0.499f })
            && boxClose (remaining["ZM3R"],   {  0.16129f, 1.0f,   0.5f,    1.0f,     -0.499f, 0.499f })
            && boxClose (remaining["ZM3Rss"], {  0.51611f, 1.0f,  -0.707f,  0.49999f, -0.499f, 0.499f }))
            return true;
        if (remaining.size() == 1 && remaining.count ("ZM4")
            && boxClose (remaining["ZM4"], { -1.0f, 1.0f, -1.0f, 0.83871f, -0.499f, 0.499f }))
            return true;
        if (remaining.size() == 1 && remaining.count ("ZM5")
            && boxClose (remaining["ZM5"], { -1.0f, 1.0f, 0.5f, 1.0f, -0.499f, 0.499f }))
            return true;

        return false;
    }

    //==========================================================================
    // XML Helpers & Full ADM Parser (BS.2076-0/2/3 + BS.2094-2 + Dolby v1.1)
    //==========================================================================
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

    bool attrSetSubsetOf (const torq::XmlElement& el, const std::set<std::string>& allowed, std::string& badAttr)
    {
        const int n = el.getNumAttributes();
        for (int i = 0; i < n; ++i)
        {
            const std::string name = el.getAttributeName (i).toStdString();
            if (allowed.find (name) == allowed.end())
            {
                badAttr = name;
                return false;
            }
        }
        return true;
    }

    struct ParsedAxml
    {
        bool ok = false;
        torq::String admVersion;
        torq::String programmeName;
        std::string selectedProgrammeId;
        double programmeStartSec = 0.0;
        double programmeEndSec = 0.0;
        bool hasProgrammeBounds = false;
        bool hasLoudness = false;
        double integratedLoudness = -HUGE_VAL;
        double maxTruePeak = -HUGE_VAL;
        double loudnessRange = -HUGE_VAL;
        double maxMomentary = -HUGE_VAL;
        double maxShortTerm = -HUGE_VAL;
        double dialogueLoudness = -HUGE_VAL;
        torq::String loudnessRendererName;
        bool hasRefScreen = false;
        double refScreenWidth = 58.0;
        double refScreenAspect = 1.78;
        int bedChannels = 0;
        int objectChannels = 0;
        int numProgrammes = 0;
        int numContents = 0;
        int numAudioObjects = 0;
        int numBedObjects = 0;
        int numDynamicObjects = 0;
        int numPacks = 0;
        int numChannels = 0;
        int numStreams = 0;
        int numTracks = 0;

        struct ParsedProgramme
        {
            std::string id;
            torq::String name;
            double startSec = 0.0;
            double endSec = 0.0;
            bool hasStart = false;
            bool hasEnd = false;
            std::vector<std::string> contentRefs;
            bool hasLoudness = false;
            double integrated = -HUGE_VAL;
            double maxTp = -HUGE_VAL;
            double lra = -HUGE_VAL;
            double maxM = -HUGE_VAL;
            double maxS = -HUGE_VAL;
            double dial = -HUGE_VAL;
            torq::String rendererName;
        };

        struct ParsedContent
        {
            std::string id;
            torq::String name;
            std::vector<std::string> objectRefs;
        };

        struct ParsedObject
        {
            std::string id;
            torq::String name;
            double startSec = 0.0;
            double durationSec = -1.0;
            bool hasStart = false;
            bool hasDuration = false;
            float gain = 1.0f;
            int importance = 10;
            bool headLocked = false;
            BinauralMode binaural = BinauralMode::mid;
            std::vector<std::string> packRefs;
            std::vector<std::string> uidRefs;
        };

        struct ParsedPack
        {
            std::string id;
            torq::String name;
            std::string typeLabel;
            std::vector<std::string> channelRefs;
        };

        struct ParsedChannel
        {
            std::string id;
            torq::String name;
            std::string typeLabel;      // "0001" DirectSpeakers, "0003" Objects, etc.
            torq::String speakerLabel;  // stripped of BS.2094 URN
            bool isLfe = false;
            bool isCommonDef = false;
            std::vector<BlockKeyframe> blocks;
        };

        struct ParsedTrackUid
        {
            std::string uid;
            std::string trackFormatRef;
            std::string packFormatRef;
            std::string channelFormatRef; // BS.2076-2/3 direct PCM shortcut
            int sampleRate = 0;
            int bitDepth = 0;
        };

        std::vector<ParsedProgramme> programmes;
        std::map<std::string, ParsedContent> contents;
        std::map<std::string, ParsedObject> objects;
        std::map<std::string, ParsedPack> packs;
        std::map<std::string, ParsedChannel> channels;         // keyed by lowercase AC_...
        std::map<std::string, std::string> streamToChannel;    // lowercase AS_... -> lowercase AC_...
        std::map<std::string, std::string> trackToStream;      // lowercase AT_... -> lowercase AS_...
        std::map<std::string, ParsedTrackUid> trackUids;       // lowercase ATU_... -> refs
        std::map<std::string, std::string> uidToObjectId;      // lowercase ATU_... -> lowercase AO_...
        std::map<std::string, std::string> objectToContentId;  // lowercase AO_... -> lowercase ACO_...
        std::set<std::string> activeObjectIds;                 // reachable from lowest audioProgrammeID
        torq::StringArray errors;
        torq::StringArray warnings;

        const ParsedChannel* resolveChannel (const std::string& acKey, std::map<std::string, ParsedChannel>& commonCache) const
        {
            if (auto it = channels.find (acKey); it != channels.end())
                return &it->second;

            if (auto itC = commonCache.find (acKey); itC != commonCache.end())
                return &itC->second;

            if (const auto* cd = findBs2094Channel (acKey))
            {
                ParsedChannel pc;
                pc.id = acKey;
                pc.name = cd->name;
                pc.typeLabel = "0001";
                pc.speakerLabel = cd->label;
                pc.isLfe = cd->isLfe;
                pc.isCommonDef = true;
                BlockKeyframe k;
                if (cd->cartesian)
                {
                    k.x = cd->c0; k.y = cd->c1; k.z = cd->c2;
                }
                else
                {
                    const auto v = polarToCartesian (cd->c0, cd->c1, cd->c2);
                    k.x = v.x; k.y = v.y; k.z = v.z;
                }
                pc.blocks.push_back (k);
                auto [ins, _] = commonCache.emplace (acKey, std::move (pc));
                return &ins->second;
            }
            return nullptr;
        }
    };

    float parseGainElement (const torq::XmlElement& el, bool strictDolby, torq::StringArray& errors)
    {
        const double raw = el.getAllSubText().trim().getDoubleValue();
        if (! std::isfinite (raw))
            return 1.0f;

        const auto unit = el.getStringAttribute ("gainUnit").trim();
        if (strictDolby && unit.isNotEmpty())
            errors.add ("Dolby Profile v1.1 forbids gain@gainUnit attribute.");

        if (unit.equalsIgnoreCase ("dB"))
            return (float) std::pow (10.0, raw / 20.0);

        return (float) torq::jmax (0.0, raw);
    }

    ParsedAxml parseAxmlString (const torq::String& xmlStr,
                                ValidationProfile profile = ValidationProfile::permissive,
                                double essenceDurationSec = -1.0,
                                int fmtSampleRate = 0,
                                int fmtBitsPerSample = 0)
    {
        ParsedAxml out;
        const bool strictDolby = (profile == ValidationProfile::dolbyAtmosV1_1);
        const bool strictItu   = (profile == ValidationProfile::ituBs2076_3);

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

        out.admVersion = afe->getStringAttribute ("version").trim();
        if (out.admVersion.isEmpty())
            out.admVersion = "ITU-R_BS.2076-0";

        if (strictDolby)
        {
            if (afe->hasAttribute ("version"))
                out.errors.add ("Dolby Profile v1.1 forbids audioFormatExtended@version attribute.");
            std::string badAttr;
            if (! attrSetSubsetOf (*afe, {}, badAttr))
                out.errors.add ("Dolby Profile v1.1 forbids audioFormatExtended@" + torq::String (badAttr));
        }
        else if (strictItu)
        {
            if (out.admVersion != "ITU-R_BS.2076-3")
                out.errors.add ("ITU-R BS.2076-3 requires audioFormatExtended@version=\"ITU-R_BS.2076-3\".");
        }

        auto checkDolbyName = [&] (const torq::String& val, const char* what)
        {
            if (! strictDolby) return;
            const size_t n = val.toStdString().size();
            if (n < 1 || n > 64)
                out.errors.add (torq::String ("Dolby Profile v1.1 requires ") + what + " length in 1..64 bytes.");
        };

        // Keep track of stream/track names for DOLBY-009 cross-check
        std::map<std::string, torq::String> streamNames;
        std::map<std::string, torq::String> trackNames;
        std::map<std::string, std::string> streamToPack;
        std::map<std::string, std::string> streamToTrack;

        for (auto* child : afe->getChildIterator())
        {
            const auto tag = localTagName (*child);

            if (strictDolby)
            {
                static const std::set<std::string> kDolbyAfeChildren = {
                    "audioProgramme", "audioContent", "audioObject",
                    "audioPackFormat", "audioChannelFormat",
                    "audioStreamFormat", "audioTrackFormat", "audioTrackUID"
                };
                if (kDolbyAfeChildren.find (tag.toStdString()) == kDolbyAfeChildren.end())
                {
                    out.errors.add ("Dolby Profile v1.1 forbids element <" + tag + "> in audioFormatExtended.");
                    continue;
                }
            }

            if (tag == "audioProgramme")
            {
                ++out.numProgrammes;
                ParsedAxml::ParsedProgramme prg;
                const auto rawId = child->getStringAttribute ("audioProgrammeID").trim();
                prg.id = normId (rawId);
                if (! isValidAprId (prg.id))
                    out.errors.add ("Invalid audioProgrammeID: " + rawId);
                prg.name = child->getStringAttribute ("audioProgrammeName");
                checkDolbyName (prg.name, "audioProgrammeName");

                if (strictDolby)
                {
                    std::string bad;
                    if (! attrSetSubsetOf (*child, { "audioProgrammeID", "audioProgrammeName", "start", "end" }, bad))
                        out.errors.add ("Dolby Profile v1.1 forbids audioProgramme@" + torq::String (bad));
                    if (prg.id != "apr_1001")
                        out.errors.add ("Dolby Profile v1.1 requires audioProgrammeID=\"APR_1001\".");
                    if (! child->hasAttribute ("start") || ! child->hasAttribute ("end"))
                        out.errors.add ("Dolby Profile v1.1 requires start and end attributes on audioProgramme.");
                }

                if (const auto st = parseAdmTime (child->getStringAttribute ("start")))
                {
                    prg.startSec = *st;
                    prg.hasStart = true;
                }
                if (const auto en = parseAdmTime (child->getStringAttribute ("end")))
                {
                    prg.endSec = *en;
                    prg.hasEnd = true;
                }

                for (auto* sub : child->getChildIterator())
                {
                    const auto st = localTagName (*sub);
                    if (strictDolby && st != "audioContentIDRef" && st != "audioProgrammeReferenceScreen")
                        out.errors.add ("Dolby Profile v1.1 forbids <" + st + "> inside audioProgramme.");

                    if (st == "audioContentIDRef")
                    {
                        const auto ref = normId (sub->getAllSubText());
                        if (! ref.empty())
                            prg.contentRefs.push_back (ref);
                    }
                    else if (st == "loudnessMetadata")
                    {
                        if (const auto* il = findDescendantByLocalName (*sub, "integratedLoudness"))
                        {
                            prg.integrated = il->getAllSubText().trim().getDoubleValue();
                            prg.hasLoudness = true;
                        }
                        if (const auto* tp = findDescendantByLocalName (*sub, "maxTruePeak"))
                            prg.maxTp = tp->getAllSubText().trim().getDoubleValue();
                        if (const auto* lr = findDescendantByLocalName (*sub, "loudnessRange"))
                            prg.lra = lr->getAllSubText().trim().getDoubleValue();
                        if (const auto* mm = findDescendantByLocalName (*sub, "maxMomentary"))
                            prg.maxM = mm->getAllSubText().trim().getDoubleValue();
                        if (const auto* ms = findDescendantByLocalName (*sub, "maxShortTerm"))
                            prg.maxS = ms->getAllSubText().trim().getDoubleValue();
                        if (const auto* dl = findDescendantByLocalName (*sub, "dialogueLoudness"))
                            prg.dial = dl->getAllSubText().trim().getDoubleValue();
                        if (const auto* ren = findDescendantByLocalName (*sub, "renderer"))
                        {
                            if (const auto* rn = findDescendantByLocalName (*ren, "name"))
                                prg.rendererName = rn->getAllSubText().trim();
                        }
                    }
                    else if (st == "audioProgrammeReferenceScreen")
                    {
                        out.hasRefScreen = true;
                        for (auto* sc : sub->getChildIterator())
                        {
                            const auto sct = localTagName (*sc);
                            if (strictDolby)
                            {
                                if (sct != "screenWidth" || sc->getStringAttribute ("coordinate") != "X")
                                    out.errors.add ("Dolby Profile v1.1 audioProgrammeReferenceScreen allows only <screenWidth coordinate=\"X\">.");
                            }
                            if (sct == "screenWidth")
                                out.refScreenWidth = sc->getAllSubText().trim().getDoubleValue();
                            else if (sct == "aspectRatio")
                                out.refScreenAspect = sc->getAllSubText().trim().getDoubleValue();
                        }
                    }
                }

                out.programmes.push_back (std::move (prg));
            }
            else if (tag == "audioContent")
            {
                ++out.numContents;
                ParsedAxml::ParsedContent c;
                const auto rawId = child->getStringAttribute ("audioContentID").trim();
                c.id = normId (rawId);
                if (! isValidAcoId (c.id))
                    out.errors.add ("Invalid audioContentID: " + rawId);
                c.name = child->getStringAttribute ("audioContentName");
                checkDolbyName (c.name, "audioContentName");

                if (strictDolby)
                {
                    std::string bad;
                    if (! attrSetSubsetOf (*child, { "audioContentID", "audioContentName" }, bad))
                        out.errors.add ("Dolby Profile v1.1 forbids audioContent@" + torq::String (bad));
                }

                int dialogueCount = 0;
                for (auto* sub : child->getChildIterator())
                {
                    const auto st = localTagName (*sub);
                    if (strictDolby && st != "audioObjectIDRef" && st != "dialogue")
                        out.errors.add ("Dolby Profile v1.1 forbids <" + st + "> inside audioContent.");

                    if (st == "audioObjectIDRef")
                    {
                        const auto ref = normId (sub->getAllSubText());
                        if (! ref.empty())
                        {
                            c.objectRefs.push_back (ref);
                            out.objectToContentId[ref] = c.id;
                        }
                    }
                    else if (st == "dialogue")
                    {
                        ++dialogueCount;
                        if (strictDolby)
                        {
                            const auto txt = sub->getAllSubText().trim();
                            const auto mck = sub->getStringAttribute ("mixedContentKind").trim();
                            if (txt != "2" || mck != "0")
                                out.errors.add ("Dolby Profile v1.1 requires <dialogue mixedContentKind=\"0\">2</dialogue>.");
                        }
                    }
                }
                if (strictDolby && dialogueCount != 1)
                    out.errors.add ("Dolby Profile v1.1 requires exactly 1 <dialogue> inside audioContent.");

                if (! c.id.empty())
                    out.contents[c.id] = std::move (c);
            }
            else if (tag == "audioObject")
            {
                ++out.numAudioObjects;
                ParsedAxml::ParsedObject obj;
                const auto rawId = child->getStringAttribute ("audioObjectID").trim();
                obj.id = normId (rawId);
                if (! isValidAoId (obj.id))
                    out.errors.add ("Invalid audioObjectID: " + rawId);
                obj.name = child->getStringAttribute ("audioObjectName");
                checkDolbyName (obj.name, "audioObjectName");

                if (strictDolby)
                {
                    std::string bad;
                    if (! attrSetSubsetOf (*child, { "audioObjectID", "audioObjectName", "start", "duration" }, bad))
                        out.errors.add ("Dolby Profile v1.1 forbids audioObject@" + torq::String (bad));
                    if (! child->hasAttribute ("start") || ! child->hasAttribute ("duration"))
                        out.errors.add ("Dolby Profile v1.1 requires start and duration on audioObject.");
                }

                // DOLBY-017: tolerate legacy ebuCore_2014 startTime on read
                auto startAttr = child->getStringAttribute ("start");
                if (startAttr.isEmpty())
                    startAttr = child->getStringAttribute ("startTime");
                if (const auto st = parseAdmTime (startAttr))
                {
                    obj.startSec = *st;
                    obj.hasStart = true;
                }
                if (const auto du = parseAdmTime (child->getStringAttribute ("duration")))
                {
                    obj.durationSec = *du;
                    obj.hasDuration = true;
                }
                if (child->hasAttribute ("importance"))
                {
                    obj.importance = child->getIntAttribute ("importance", 10);
                    if (obj.importance < 0 || obj.importance > 10)
                        out.warnings.add ("audioObject importance out of [0,10]: " + rawId);
                }

                for (auto* sub : child->getChildIterator())
                {
                    const auto st = localTagName (*sub);
                    if (strictDolby && st != "audioPackFormatIDRef" && st != "audioTrackUIDRef")
                        out.errors.add ("Dolby Profile v1.1 forbids <" + st + "> inside audioObject.");

                    if (st == "audioPackFormatIDRef")
                    {
                        const auto ref = normId (sub->getAllSubText());
                        if (! ref.empty()) obj.packRefs.push_back (ref);
                    }
                    else if (st == "audioTrackUIDRef")
                    {
                        const auto ref = normId (sub->getAllSubText());
                        if (! ref.empty())
                        {
                            obj.uidRefs.push_back (ref);
                            out.uidToObjectId[ref] = obj.id;
                        }
                    }
                    else if (st == "gain")
                    {
                        obj.gain = parseGainElement (*sub, strictDolby, out.errors);
                    }
                    else if (st == "headLocked")
                    {
                        obj.headLocked = sub->getAllSubText().trim().getIntValue() != 0;
                    }
                    else if (st == "headphoneVirtualise")
                    {
                        const int bypass = sub->getIntAttribute ("bypass", 0);
                        if (bypass != 0)
                            obj.binaural = BinauralMode::off;
                    }
                    else if (st == "audioObjectLabel")
                    {
                        // Permissive legacy read tolerance only (never written anymore)
                        const auto txt = sub->getAllSubText().trim();
                        if (txt.startsWithIgnoreCase ("binaural:"))
                            if (const auto parsed = binauralModeNamed (txt.fromFirstOccurrenceOf (":", false, false)))
                                obj.binaural = *parsed;
                    }
                }

                if (strictDolby && obj.packRefs.size() != 1)
                    out.errors.add ("Dolby Profile v1.1 requires exactly 1 audioPackFormatIDRef per audioObject.");

                if (! obj.id.empty())
                    out.objects[obj.id] = std::move (obj);
            }
            else if (tag == "audioPackFormat")
            {
                ++out.numPacks;
                ParsedAxml::ParsedPack pk;
                const auto rawId = child->getStringAttribute ("audioPackFormatID").trim();
                pk.id = normId (rawId);
                if (! isValidApId (pk.id))
                    out.errors.add ("Invalid audioPackFormatID: " + rawId);
                pk.name = stripBs2094Urn (child->getStringAttribute ("audioPackFormatName"));
                checkDolbyName (pk.name, "audioPackFormatName");

                if (strictDolby)
                {
                    std::string bad;
                    if (! attrSetSubsetOf (*child, { "audioPackFormatID", "audioPackFormatName", "typeLabel", "typeDefinition" }, bad))
                        out.errors.add ("Dolby Profile v1.1 forbids audioPackFormat@" + torq::String (bad));
                }

                pk.typeLabel = child->getStringAttribute ("typeLabel").trim().toStdString();
                if (pk.typeLabel.empty() && pk.id.size() >= 7)
                    pk.typeLabel = pk.id.substr (3, 4);

                for (auto* sub : child->getChildIterator())
                {
                    const auto st = localTagName (*sub);
                    if (strictDolby && st != "audioChannelFormatIDRef")
                        out.errors.add ("Dolby Profile v1.1 forbids <" + st + "> inside audioPackFormat.");
                    if (st == "audioChannelFormatIDRef")
                    {
                        const auto ref = normId (sub->getAllSubText());
                        if (! ref.empty()) pk.channelRefs.push_back (ref);
                    }
                }

                if (strictDolby)
                {
                    if (pk.typeLabel != "0001" && pk.typeLabel != "0003")
                        out.errors.add ("Dolby Profile v1.1 allows only DirectSpeakers (0001) and Objects (0003) packs.");
                    if (pk.id.size() == 11 && parseHexSpan (pk.id, 7, 4) < 0x1001u)
                        out.errors.add ("Dolby Profile v1.1 requires custom audioPackFormatID (xxxx >= 1001): " + rawId);
                    if (pk.typeLabel == "0003" && pk.channelRefs.size() != 1)
                        out.errors.add ("Dolby Profile v1.1 requires exactly 1 audioChannelFormatIDRef per Objects audioPackFormat.");
                    if (pk.typeLabel == "0001" && (pk.channelRefs.empty() || pk.channelRefs.size() > 10))
                        out.errors.add ("Dolby Profile v1.1 requires 1..10 audioChannelFormatIDRef per DirectSpeakers audioPackFormat.");
                }

                if (! pk.id.empty())
                    out.packs[pk.id] = std::move (pk);
            }
            else if (tag == "audioChannelFormat")
            {
                ++out.numChannels;
                ParsedAxml::ParsedChannel ch;
                const auto rawId = child->getStringAttribute ("audioChannelFormatID").trim();
                ch.id = normId (rawId);
                if (! isValidAcId (ch.id))
                    out.errors.add ("Invalid audioChannelFormatID: " + rawId);
                ch.name = child->getStringAttribute ("audioChannelFormatName");
                checkDolbyName (ch.name, "audioChannelFormatName");

                if (strictDolby)
                {
                    std::string bad;
                    if (! attrSetSubsetOf (*child, { "audioChannelFormatID", "audioChannelFormatName", "typeLabel", "typeDefinition" }, bad))
                        out.errors.add ("Dolby Profile v1.1 forbids audioChannelFormat@" + torq::String (bad));
                }

                ch.typeLabel = child->getStringAttribute ("typeLabel").trim().toStdString();
                if (ch.typeLabel.empty())
                {
                    // CD-008: prefer ID's yyyy field when typeLabel is omitted (guards against BS.2094-2 §4.5 Binaural typo)
                    if (ch.id.size() >= 7 && isHexChars (ch.id, 3, 4))
                        ch.typeLabel = ch.id.substr (3, 4);
                    else
                    {
                        const auto td = child->getStringAttribute ("typeDefinition");
                        if (td.equalsIgnoreCase ("DirectSpeakers")) ch.typeLabel = "0001";
                        else if (td.equalsIgnoreCase ("Matrix"))    ch.typeLabel = "0002";
                        else if (td.equalsIgnoreCase ("Objects"))   ch.typeLabel = "0003";
                        else if (td.equalsIgnoreCase ("HOA"))       ch.typeLabel = "0004";
                        else if (td.equalsIgnoreCase ("Binaural"))  ch.typeLabel = "0005";
                    }
                }

                if (strictDolby)
                {
                    if (ch.typeLabel != "0001" && ch.typeLabel != "0003")
                        out.errors.add ("Dolby Profile v1.1 forbids audioChannelFormat typeLabel=" + torq::String (ch.typeLabel));
                    if (ch.id.size() == 11 && parseHexSpan (ch.id, 7, 4) < 0x1001u)
                        out.errors.add ("Dolby Profile v1.1 requires custom audioChannelFormatID (xxxx >= 1001): " + rawId);
                }

                double lastEnd = -1.0;
                uint32_t blockIdx = 0;

                for (auto* blk : child->getChildIterator())
                {
                    const auto btag = localTagName (*blk);
                    if (btag == "frequency")
                    {
                        if (strictDolby)
                            out.errors.add ("Dolby Profile v1.1 forbids <frequency> in audioChannelFormat.");
                        if (blk->getStringAttribute ("typeDefinition").equalsIgnoreCase ("lowPass"))
                        {
                            const double hz = blk->getAllSubText().trim().getDoubleValue();
                            if (hz > 0.0 && hz <= 120.5)
                                ch.isLfe = true;
                        }
                        continue;
                    }
                    if (btag != "audioBlockFormat")
                    {
                        if (strictDolby)
                            out.errors.add ("Dolby Profile v1.1 forbids <" + btag + "> inside audioChannelFormat.");
                        continue;
                    }

                    ++blockIdx;
                    const auto rawAbId = blk->getStringAttribute ("audioBlockFormatID").trim();
                    const auto abNorm = normId (rawAbId);
                    if (! isValidAbId (abNorm))
                        out.errors.add ("Invalid audioBlockFormatID: " + rawAbId);
                    else if (ch.id.size() == 11 && abNorm.compare (3, 8, ch.id, 3, 8) != 0)
                        out.errors.add ("audioBlockFormatID prefix does not match parent audioChannelFormatID: " + rawAbId);

                    BlockKeyframe k;
                    const auto rtimeStr = blk->getStringAttribute ("rtime").trim();
                    const auto durStr   = blk->getStringAttribute ("duration").trim();

                    if (rtimeStr.isNotEmpty())
                    {
                        if (strictDolby && rtimeStr.containsChar ('S'))
                            out.errors.add ("Dolby Profile v1.1 forbids S-fractional time: " + rtimeStr);
                        if (const auto rt = parseAdmTime (rtimeStr))
                        {
                            k.rtimeSec = *rt;
                            k.hasRtime = true;
                        }
                    }
                    if (durStr.isNotEmpty())
                    {
                        if (strictDolby && durStr.containsChar ('S'))
                            out.errors.add ("Dolby Profile v1.1 forbids S-fractional time: " + durStr);
                        if (const auto dur = parseAdmTime (durStr))
                        {
                            k.durationSec = *dur;
                            k.hasDuration = true;
                        }
                    }

                    if (strictDolby)
                    {
                        if (ch.typeLabel == "0001")
                        {
                            std::string bad;
                            if (! attrSetSubsetOf (*blk, { "audioBlockFormatID" }, bad))
                                out.errors.add ("Dolby Profile v1.1 forbids DirectSpeakers block attribute @" + torq::String (bad));
                        }
                        else if (ch.typeLabel == "0003")
                        {
                            std::string bad;
                            if (! attrSetSubsetOf (*blk, { "audioBlockFormatID", "rtime", "duration" }, bad))
                                out.errors.add ("Dolby Profile v1.1 forbids Objects block attribute @" + torq::String (bad));
                            if (! k.hasRtime || ! k.hasDuration)
                                out.errors.add ("Dolby Profile v1.1 requires rtime and duration on Objects audioBlockFormat.");
                        }
                    }

                    if (lastEnd >= 0.0 && k.hasRtime && k.rtimeSec + 1.0e-5 < lastEnd)
                    {
                        if (strictDolby || strictItu)
                            out.errors.add ("Overlapping audioBlockFormat in " + rawId);
                        else
                            out.warnings.add ("Overlapping audioBlockFormat in " + rawId);
                    }
                    if (k.hasRtime && k.hasDuration)
                        lastEnd = k.rtimeSec + k.durationSec;

                    bool cartesian = false;
                    bool hasCartesianEl = false;
                    bool hasX = false, hasY = false, hasZ = false;
                    bool hasAz = false, hasEl = false, hasDist = false;
                    float az = 0.0f, el = 0.0f, dist = 1.0f;
                    float cx = 0.0f, cy = 0.0f, cz = 0.0f;
                    bool hasW = false, hasD = false, hasH = false;
                    float w = 0.0f, d = 0.0f, h = 0.0f;
                    bool hasGain = false;
                    torq::String interpStr;

                    for (auto* prop : blk->getChildIterator())
                    {
                        const auto pt = localTagName (*prop);

                        if (strictDolby)
                        {
                            if (ch.typeLabel == "0001")
                            {
                                if (pt != "speakerLabel" && pt != "cartesian" && pt != "position")
                                    out.errors.add ("Dolby Profile v1.1 forbids <" + pt + "> in DirectSpeakers block.");
                            }
                            else
                            {
                                static const std::set<std::string> kAllowedObjBlock = {
                                    "cartesian", "position", "width", "depth", "height",
                                    "diffuse", "channelLock", "gain", "importance",
                                    "jumpPosition", "zoneExclusion"
                                };
                                if (kAllowedObjBlock.find (pt.toStdString()) == kAllowedObjBlock.end())
                                    out.errors.add ("Dolby Profile v1.1 forbids <" + pt + "> in Objects block.");
                            }
                        }

                        if (pt == "cartesian")
                        {
                            cartesian = prop->getAllSubText().trim().getIntValue() != 0;
                            hasCartesianEl = true;
                        }
                        else if (pt == "speakerLabel")
                        {
                            ch.speakerLabel = stripBs2094Urn (prop->getAllSubText());
                            const auto up = ch.speakerLabel.toUpperCase();
                            if (up == "LFE" || up == "LFE1" || up == "LFE2" || up == "RC_LFE")
                                ch.isLfe = true;
                        }
                        else if (pt == "position")
                        {
                            // ADM-008: ignore bound="min" / bound="max" when extracting nominal coordinates
                            if (prop->hasAttribute ("bound"))
                            {
                                if (strictDolby)
                                    out.errors.add ("Dolby Profile v1.1 forbids position@bound attribute.");
                                continue;
                            }
                            const auto coord = prop->getStringAttribute ("coordinate");
                            const float val = (float) prop->getAllSubText().trim().getDoubleValue();
                            if (! std::isfinite (val)) continue;

                            if (coord == "X") { cx = val; hasX = true; cartesian = true; }
                            else if (coord == "Y") { cy = val; hasY = true; cartesian = true; }
                            else if (coord == "Z") { cz = val; hasZ = true; cartesian = true; }
                            else if (coord == "azimuth")   { az = val; hasAz = true; }
                            else if (coord == "elevation") { el = val; hasEl = true; }
                            else if (coord == "distance")  { dist = val; hasDist = true; }
                        }
                        else if (pt == "width")  { w = (float) prop->getAllSubText().trim().getDoubleValue(); hasW = true; }
                        else if (pt == "depth")  { d = (float) prop->getAllSubText().trim().getDoubleValue(); hasD = true; }
                        else if (pt == "height") { h = (float) prop->getAllSubText().trim().getDoubleValue(); hasH = true; }
                        else if (pt == "gain")
                        {
                            k.gain = parseGainElement (*prop, strictDolby, out.errors);
                            hasGain = true;
                        }
                        else if (pt == "diffuse")
                        {
                            const float dv = (float) prop->getAllSubText().trim().getDoubleValue();
                            if (std::isfinite (dv))
                            {
                                k.diffuse = torq::jlimit (0.0f, 1.0f, dv);
                                k.hasDiffuse = true;
                                if (strictDolby && std::abs (dv) > 1.0e-5f && std::abs (dv - 1.0f) > 1.0e-5f)
                                    out.errors.add ("Dolby Profile v1.1 requires diffuse in {0, 1}.");
                            }
                        }
                        else if (pt == "importance")
                        {
                            k.importance = prop->getAllSubText().trim().getIntValue();
                            k.hasImportance = true;
                            if (k.importance < 0 || k.importance > 10)
                                out.warnings.add ("audioBlockFormat importance out of [0,10].");
                        }
                        else if (pt == "channelLock")
                        {
                            k.channelLock = prop->getAllSubText().trim().getIntValue() != 0;
                            if (prop->hasAttribute ("maxDistance"))
                            {
                                if (strictDolby)
                                    out.errors.add ("Dolby Profile v1.1 forbids channelLock@maxDistance.");
                                k.channelLockMaxDistance = prop->getDoubleAttribute ("maxDistance", -1.0);
                            }
                        }
                        else if (pt == "jumpPosition")
                        {
                            k.hasJumpPosition = true;
                            k.jumpPosition = prop->getAllSubText().trim().getIntValue();
                            interpStr = prop->getStringAttribute ("interpolationLength").trim();
                            if (interpStr.isNotEmpty())
                            {
                                if (const auto il = parseAdmTime (interpStr))
                                    k.interpolationLengthSec = *il;
                            }
                            if (strictItu && k.jumpPosition == 1 && k.hasDuration
                                && k.interpolationLengthSec > k.durationSec + 1.0e-6)
                                out.errors.add ("ITU-R BS.2076-3 forbids interpolationLength > block duration.");
                        }
                        else if (pt == "zoneExclusion")
                        {
                            if (strictDolby)
                            {
                                std::map<std::string, ZoneBox> zmap;
                                for (auto* zn : prop->getChildIterator())
                                {
                                    if (localTagName (*zn) != "zone") continue;
                                    const std::string zname = zn->getAllSubText().trim().toStdString();
                                    ZoneBox zb {
                                        (float) zn->getDoubleAttribute ("minX", 0.0),
                                        (float) zn->getDoubleAttribute ("maxX", 0.0),
                                        (float) zn->getDoubleAttribute ("minY", 0.0),
                                        (float) zn->getDoubleAttribute ("maxY", 0.0),
                                        (float) zn->getDoubleAttribute ("minZ", 0.0),
                                        (float) zn->getDoubleAttribute ("maxZ", 0.0)
                                    };
                                    zmap[zname] = zb;
                                }
                                if (! isAllowedDolbyZoneExclusion (zmap))
                                    out.errors.add ("Dolby Profile v1.1 invalid zoneExclusion set.");
                            }
                        }
                    }

                    if (strictDolby)
                    {
                        if (! hasCartesianEl || ! cartesian)
                            out.errors.add ("Dolby Profile v1.1 requires <cartesian>1</cartesian>.");
                        if (! hasX || ! hasY || ! hasZ)
                            out.errors.add ("Dolby Profile v1.1 requires X, Y, and Z positions on every block.");
                        if (cx < -1.0001f || cx > 1.0001f || cy < -1.0001f || cy > 1.0001f || cz < -1.0001f || cz > 1.0001f)
                            out.errors.add ("Dolby Profile v1.1 position out of [-1.0, 1.0].");

                        if (ch.typeLabel == "0003")
                        {
                            if ((hasW || hasD || hasH) && ! (hasW && hasD && hasH))
                                out.errors.add ("Dolby Profile v1.1 requires width, depth, and height all-or-none.");
                            if (hasW && hasD && hasH
                                && (std::abs (w - d) > 1.0e-4f || std::abs (w - h) > 1.0e-4f || w < -1.0e-4f || w > 1.0001f))
                                out.errors.add ("Dolby Profile v1.1 requires width == depth == height in [0.0, 1.0].");
                            if (k.hasImportance && k.importance == 0 && (! hasGain || std::abs (k.gain) > 1.0e-6f))
                                out.errors.add ("Dolby Profile v1.1 requires gain=0.0 when importance=0.");
                            if (! k.hasJumpPosition || k.jumpPosition != 1)
                                out.errors.add ("Dolby Profile v1.1 requires <jumpPosition>1</jumpPosition> on Objects blocks.");
                            else
                            {
                                const bool isFirst = (blockIdx == 1);
                                const double expected = isFirst ? 0.0 : 0.005208;
                                if (interpStr.isEmpty() || std::abs (k.interpolationLengthSec - expected) > 1.0e-6)
                                    out.errors.add (torq::String ("Dolby Profile v1.1 requires interpolationLength=")
                                                    + (isFirst ? "0.000000" : "0.005208") + " on block " + torq::String ((int) blockIdx));
                            }
                        }
                    }

                    if (! cartesian && (hasAz || hasEl || hasDist))
                    {
                        const auto v = polarToCartesian (az, el, dist);
                        cx = v.x; cy = v.y; cz = v.z;
                    }
                    else if (! cartesian && ! hasX && ! hasY && ! hasZ)
                    {
                        cx = 0.0f; cy = 1.0f; cz = 0.0f;
                    }

                    k.x = torq::jlimit (-1.0f, 1.0f, std::isfinite (cx) ? cx : 0.0f);
                    k.y = torq::jlimit (-1.0f, 1.0f, std::isfinite (cy) ? cy : 0.0f);
                    k.z = torq::jlimit (-1.0f, 1.0f, std::isfinite (cz) ? cz : 0.0f);

                    // ADM-012: polar width/height are in degrees [0, 360], Cartesian are in [0, 1]
                    const float normW = cartesian ? w : (w / 360.0f);
                    const float normH = cartesian ? h : (h / 360.0f);
                    const float normD = d;
                    k.width  = torq::jlimit (0.0f, 1.0f, std::isfinite (normW) ? normW : 0.0f);
                    k.depth  = torq::jlimit (0.0f, 1.0f, std::isfinite (normD) ? normD : 0.0f);
                    k.height = torq::jlimit (0.0f, 1.0f, std::isfinite (normH) ? normH : 0.0f);
                    k.size   = torq::jmax (k.width, torq::jmax (k.depth, k.height));

                    // DOLBY-010: no hardcoded 65,536 truncation cap (bounded by 32 MB XML cap)
                    ch.blocks.push_back (k);
                }

                // ADM-006: every audioChannelFormat must contain >= 1 audioBlockFormat;
                // if > 1 block, every block must have both rtime and duration
                if (ch.blocks.empty())
                    out.errors.add ("audioChannelFormat has no audioBlockFormat: " + rawId);
                else if (ch.blocks.size() > 1)
                {
                    for (const auto& b : ch.blocks)
                    {
                        if (! b.hasRtime || ! b.hasDuration)
                        {
                            out.errors.add ("Multi-block audioChannelFormat missing rtime/duration: " + rawId);
                            break;
                        }
                    }
                }

                if (strictDolby && ch.typeLabel == "0001")
                {
                    if (ch.blocks.size() != 1)
                        out.errors.add ("Dolby Profile v1.1 requires exactly 1 block per DirectSpeakers channel: " + rawId);
                    else
                    {
                        const auto* spec = findDolbySpeaker (ch.speakerLabel.toStdString());
                        if (spec == nullptr)
                            out.errors.add ("Dolby Profile v1.1 invalid bed speakerLabel: " + ch.speakerLabel);
                        else
                        {
                            if (ch.name != spec->chName)
                                out.errors.add ("Dolby Profile v1.1 bed channel name mismatch (" + ch.name + " vs " + spec->chName + ").");
                            const auto& b0 = ch.blocks[0];
                            if (std::abs (b0.x - spec->x) > 1e-3f || std::abs (b0.y - spec->y) > 1e-3f || std::abs (b0.z - spec->z) > 1e-3f)
                                out.errors.add ("Dolby Profile v1.1 bed coordinates mismatch for " + ch.speakerLabel);
                        }
                    }
                }

                if (ch.typeLabel == "0001") ++out.bedChannels;
                else if (ch.typeLabel == "0003") ++out.objectChannels;

                if (! ch.id.empty())
                    out.channels[ch.id] = std::move (ch);
            }
            else if (tag == "audioStreamFormat")
            {
                ++out.numStreams;
                const auto rawId = child->getStringAttribute ("audioStreamFormatID").trim();
                const auto id = normId (rawId);
                if (! isValidAsId (id))
                    out.errors.add ("Invalid audioStreamFormatID: " + rawId);
                const auto name = child->getStringAttribute ("audioStreamFormatName");
                checkDolbyName (name, "audioStreamFormatName");
                streamNames[id] = name;

                std::string acRef, apRef, atRef;
                for (auto* sub : child->getChildIterator())
                {
                    const auto st = localTagName (*sub);
                    if (st == "audioChannelFormatIDRef") acRef = normId (sub->getAllSubText());
                    else if (st == "audioPackFormatIDRef") apRef = normId (sub->getAllSubText());
                    else if (st == "audioTrackFormatIDRef") atRef = normId (sub->getAllSubText());
                }

                if (strictDolby)
                {
                    if (child->getStringAttribute ("formatLabel") != "0001"
                        || child->getStringAttribute ("formatDefinition") != "PCM")
                        out.errors.add ("Dolby Profile v1.1 requires PCM audioStreamFormat.");
                    if (acRef.empty() || apRef.empty() || atRef.empty())
                        out.errors.add ("Dolby Profile v1.1 requires AC, AP, and AT refs in audioStreamFormat: " + rawId);
                }
                else if (strictItu && ! acRef.empty() && ! apRef.empty())
                {
                    out.errors.add ("ITU-R BS.2076-3 forbids both audioChannelFormatIDRef and audioPackFormatIDRef in audioStreamFormat.");
                }

                if (! id.empty())
                {
                    if (! acRef.empty()) out.streamToChannel[id] = acRef;
                    if (! apRef.empty()) streamToPack[id] = apRef;
                    if (! atRef.empty()) streamToTrack[id] = atRef;
                }
            }
            else if (tag == "audioTrackFormat")
            {
                ++out.numTracks;
                const auto rawId = child->getStringAttribute ("audioTrackFormatID").trim();
                const auto id = normId (rawId);
                if (! isValidAtId (id))
                    out.errors.add ("Invalid audioTrackFormatID: " + rawId);
                const auto name = child->getStringAttribute ("audioTrackFormatName");
                checkDolbyName (name, "audioTrackFormatName");
                trackNames[id] = name;

                if (const auto* ref = findDescendantByLocalName (*child, "audioStreamFormatIDRef"))
                {
                    const auto asRef = normId (ref->getAllSubText());
                    if (! id.empty() && ! asRef.empty())
                    {
                        out.trackToStream[id] = asRef;
                        if (id.size() == 14 && asRef.size() == 11 && id.compare (3, 8, asRef, 3, 8) != 0)
                            out.errors.add ("audioTrackFormatID prefix does not match audioStreamFormatIDRef: " + rawId);
                    }
                }
                if (strictDolby)
                {
                    if (child->getStringAttribute ("formatLabel") != "0001"
                        || child->getStringAttribute ("formatDefinition") != "PCM")
                        out.errors.add ("Dolby Profile v1.1 requires PCM audioTrackFormat.");
                    if (id.size() == 14 && id.compare (11, 3, "_01") != 0)
                        out.errors.add ("Dolby Profile v1.1 requires audioTrackFormatID _01 suffix: " + rawId);
                }
            }
            else if (tag == "audioTrackUID")
            {
                ParsedAxml::ParsedTrackUid u;
                const auto rawId = child->getStringAttribute ("UID").trim();
                u.uid = normId (rawId);
                if (! isValidAtuId (u.uid))
                    out.errors.add ("Invalid audioTrackUID: " + rawId);
                u.sampleRate = child->getIntAttribute ("sampleRate", 0);
                u.bitDepth   = child->getIntAttribute ("bitDepth", 0);

                for (auto* sub : child->getChildIterator())
                {
                    const auto st = localTagName (*sub);
                    if (st == "audioTrackFormatIDRef")        u.trackFormatRef   = normId (sub->getAllSubText());
                    else if (st == "audioPackFormatIDRef")    u.packFormatRef    = normId (sub->getAllSubText());
                    else if (st == "audioChannelFormatIDRef") u.channelFormatRef = normId (sub->getAllSubText());
                }

                if (strictDolby)
                {
                    if (! u.channelFormatRef.empty())
                        out.errors.add ("Dolby Profile v1.1 forbids direct audioChannelFormatIDRef in audioTrackUID.");
                    if (u.trackFormatRef.empty() || u.packFormatRef.empty())
                        out.errors.add ("Dolby Profile v1.1 requires audioTrackFormatIDRef and audioPackFormatIDRef in audioTrackUID.");
                    if (u.sampleRate == 0 || u.bitDepth == 0)
                        out.errors.add ("Dolby Profile v1.1 requires sampleRate and bitDepth on audioTrackUID.");
                    if (fmtSampleRate > 0 && u.sampleRate != fmtSampleRate)
                        out.errors.add ("audioTrackUID@sampleRate does not match fmt chunk.");
                    if (fmtBitsPerSample > 0 && u.bitDepth != fmtBitsPerSample)
                        out.errors.add ("audioTrackUID@bitDepth does not match fmt chunk.");
                }

                if (! u.uid.empty())
                    out.trackUids[u.uid] = std::move (u);
            }
        }

        if (out.numProgrammes == 0)
            out.errors.add ("axml contains no <audioProgramme>.");
        if (out.numAudioObjects == 0)
            out.errors.add ("axml contains no <audioObject>.");

        // ADM-016: select lowest audioProgrammeID as default programme
        if (! out.programmes.empty())
        {
            const ParsedAxml::ParsedProgramme* best = &out.programmes[0];
            for (const auto& p : out.programmes)
                if (p.id < best->id)
                    best = &p;

            out.selectedProgrammeId = best->id;
            out.programmeName = best->name;
            out.hasProgrammeBounds = best->hasStart && best->hasEnd;
            out.programmeStartSec = best->startSec;
            out.programmeEndSec = best->endSec;
            out.hasLoudness = best->hasLoudness;
            out.integratedLoudness = best->integrated;
            out.maxTruePeak = best->maxTp;
            out.loudnessRange = best->lra;
            out.maxMomentary = best->maxM;
            out.maxShortTerm = best->maxS;
            out.dialogueLoudness = best->dial;
            out.loudnessRendererName = best->rendererName;

            for (const auto& cref : best->contentRefs)
                if (auto itC = out.contents.find (cref); itC != out.contents.end())
                    for (const auto& oref : itC->second.objectRefs)
                        out.activeObjectIds.insert (oref);
        }

        // Count bed vs dynamic objects, and resolve BS.2094-2 common definition bed channel counts when not inline
        int inlineBedChannels = out.bedChannels;
        int resolvedCommonBedChannels = 0;
        std::set<uint32_t> reservedAoIds;

        for (const auto& [aoId, obj] : out.objects)
        {
            bool isBedObj = false;
            bool isDynObj = false;
            for (const auto& pref : obj.packRefs)
            {
                if (pref.size() >= 7 && pref.compare (0, 7, "ap_0001") == 0)
                {
                    isBedObj = true;
                    if (out.packs.find (pref) == out.packs.end())
                    {
                        if (const auto* cp = findBs2094Pack (pref))
                            resolvedCommonBedChannels += cp->numChannels;
                    }
                }
                else if (pref.size() >= 7 && pref.compare (0, 7, "ap_0003") == 0)
                {
                    isDynObj = true;
                }
            }
            if (isBedObj) ++out.numBedObjects;
            if (isDynObj) ++out.numDynamicObjects;

            // ADM-006: check channel blocks do not end past audioObject end time
            if (obj.hasDuration && obj.durationSec >= 0.0)
            {
                const double objEnd = obj.startSec + obj.durationSec;
                for (const auto& pref : obj.packRefs)
                {
                    if (auto itP = out.packs.find (pref); itP != out.packs.end())
                    {
                        for (const auto& cref : itP->second.channelRefs)
                        {
                            if (auto itCh = out.channels.find (cref); itCh != out.channels.end() && ! itCh->second.blocks.empty())
                            {
                                const auto& last = itCh->second.blocks.back();
                                if (last.hasRtime && last.hasDuration && (last.rtimeSec + last.durationSec) > objEnd + 2.0e-3)
                                {
                                    if (strictDolby || strictItu)
                                        out.errors.add ("audioBlockFormat ends past parent audioObject end time in " + torq::String (cref));
                                    else
                                        out.warnings.add ("audioBlockFormat ends past parent audioObject end time in " + torq::String (cref));
                                }
                            }
                        }
                    }
                }
            }

            if (strictDolby && isValidAoId (aoId))
            {
                const uint32_t aoNum = parseHexSpan (aoId, 3, 4);
                if (isBedObj)
                {
                    if (obj.uidRefs.empty() || obj.uidRefs.size() > 10)
                        out.errors.add ("Dolby Profile v1.1 bed audioObject must have 1..10 audioTrackUIDRef.");
                    for (size_t r = 1; r < obj.uidRefs.size(); ++r)
                        reservedAoIds.insert (aoNum + (uint32_t) r);

                    // Validate allowed Dolby bed configuration and exact channel order
                    if (! obj.packRefs.empty())
                    {
                        if (auto itP = out.packs.find (obj.packRefs[0]); itP != out.packs.end())
                        {
                            std::vector<std::string> labels;
                            for (const auto& cref : itP->second.channelRefs)
                                if (auto itC = out.channels.find (cref); itC != out.channels.end())
                                    labels.push_back (itC->second.speakerLabel.toStdString());
                            if (! isAllowedDolbyBedLabels (labels))
                                out.errors.add ("Dolby Profile v1.1 bed channel configuration/order is not one of the 8 allowed bed layouts.");
                        }
                    }
                }
                else if (isDynObj)
                {
                    if (aoNum < 0x100bu || aoNum > 0x1080u)
                        out.errors.add ("Dolby Profile v1.1 requires dynamic Object audioObjectID in AO_100b..AO_1080.");
                    if (obj.uidRefs.size() != 1)
                        out.errors.add ("Dolby Profile v1.1 requires exactly 1 audioTrackUIDRef per dynamic Object audioObject.");
                }
            }
        }

        if (inlineBedChannels == 0 && resolvedCommonBedChannels > 0)
            out.bedChannels = resolvedCommonBedChannels;

        if (strictDolby)
        {
            // DOLBY-003 counts
            if (out.numProgrammes != 1)
                out.errors.add ("Dolby Profile v1.1 requires exactly 1 audioProgramme.");
            if (out.numBedObjects > 64)
                out.errors.add ("Dolby Profile v1.1 allows at most 64 bed audioObjects.");
            if (out.numDynamicObjects > 118)
                out.errors.add ("Dolby Profile v1.1 allows at most 118 dynamic Objects.");
            const int elements = out.numBedObjects + out.numDynamicObjects;
            if (elements < 1 || elements > maxElements)
                out.errors.add ("Dolby Profile v1.1 requires 1..123 combined elements (beds + objects).");

            // DOLBY-015 prohibited AO_wwww reservation check
            for (const auto& [aoId, obj] : out.objects)
            {
                if (isValidAoId (aoId))
                {
                    const uint32_t aoNum = parseHexSpan (aoId, 3, 4);
                    if (reservedAoIds.count (aoNum) > 0)
                        out.errors.add ("Dolby Profile v1.1 prohibits audioObjectID " + torq::String (aoId) + " (reserved by bed tracks).");
                }
            }

            // DOLBY-009 naming check: AS == "PCM_" + AC, AT == AS
            for (const auto& [asId, acId] : out.streamToChannel)
            {
                if (auto itCh = out.channels.find (acId); itCh != out.channels.end())
                {
                    const torq::String expected = "PCM_" + itCh->second.name;
                    if (streamNames[asId] != expected)
                        out.errors.add ("Dolby Profile v1.1 audioStreamFormatName mismatch for " + torq::String (asId));
                }
                if (auto itAt = streamToTrack.find (asId); itAt != streamToTrack.end())
                {
                    if (trackNames[itAt->second] != streamNames[asId])
                        out.errors.add ("Dolby Profile v1.1 audioTrackFormatName must match audioStreamFormatName.");
                }
            }

            // DOLBY-014 essence duration match
            if (essenceDurationSec >= 0.0 && out.hasProgrammeBounds)
            {
                const double prgDur = out.programmeEndSec - out.programmeStartSec;
                if (std::abs (prgDur - essenceDurationSec) > 0.005)
                    out.errors.add ("Dolby Profile v1.1 audioProgramme duration does not match PCM essence duration.");
            }
        }

        out.ok = out.errors.isEmpty();
        return out;
    }

    // Helper: resolve a chna entry's AC channel ID across AT->AS->AC, AC_..._00, ATU->AC, and BS.2094 common PCM
    std::string resolveChnaChannelId (const ChnaEntry& ce, const ParsedAxml& parsed)
    {
        const std::string trNorm = normId (ce.trackFormatRef);
        const std::string uidNorm = normId (ce.trackUid);

        // 1. BS.2088-1/2 PCM shortcut: AC_yyyyxxxx_00 -> AC_yyyyxxxx
        if (isValidAcPcmTrackRef (trNorm))
            return trNorm.substr (0, 11);

        // 2. BS.2076-2/3 direct <audioChannelFormatIDRef> inside <audioTrackUID>
        if (auto itU = parsed.trackUids.find (uidNorm); itU != parsed.trackUids.end())
            if (! itU->second.channelFormatRef.empty())
                return itU->second.channelFormatRef;

        // 3. Classic AT -> AS -> AC lookup in axml
        if (auto itT = parsed.trackToStream.find (trNorm); itT != parsed.trackToStream.end())
            if (auto itS = parsed.streamToChannel.find (itT->second); itS != parsed.streamToChannel.end())
                return itS->second;

        // 4. BS.2094-2 Common Definition PCM shortcut: AT_0001xxxx_01 -> AC_0001xxxx (CD-006)
        if (trNorm.size() == 14 && trNorm.compare (0, 7, "at_0001") == 0 && trNorm.compare (11, 3, "_01") == 0)
        {
            const std::string acCand = "ac_" + trNorm.substr (3, 8);
            if (findBs2094Channel (acCand) != nullptr)
                return acCand;
        }

        return {};
    }
}

//==============================================================================
torq::String formatAdmTime (double seconds, int fractionalDigits)
{
    const int digits = torq::jlimit (5, 9, fractionalDigits);
    const double clamped = torq::jmax (0.0, std::isfinite (seconds) ? seconds : 0.0);
    uint64_t scale = 1;
    for (int i = 0; i < digits; ++i)
        scale *= 10ull;

    const uint64_t totalSub = (uint64_t) std::llround (clamped * (double) scale);
    const uint64_t sub = totalSub % scale;
    const uint64_t totalSec = totalSub / scale;
    const uint64_t sec = totalSec % 60ull;
    const uint64_t min = (totalSec / 60ull) % 60ull;
    const uint64_t hrs = totalSec / 3600ull;

    char buf[48];
    std::snprintf (buf, sizeof (buf), "%02llu:%02llu:%02llu.%0*llu",
                   (unsigned long long) hrs, (unsigned long long) min,
                   (unsigned long long) sec, digits, (unsigned long long) sub);
    return torq::String (buf);
}

std::optional<double> parseAdmTime (const torq::String& text)
{
    const auto trimmed = text.trim();
    const std::string s = trimmed.toStdString();
    if (s.empty() || s.size() > 64)
        return std::nullopt;

    auto parseUint = [] (const std::string& str, size_t pos, size_t len, uint64_t& outVal) -> bool
    {
        if (len == 0 || len > 18 || pos + len > str.size())
            return false;
        uint64_t v = 0;
        for (size_t i = 0; i < len; ++i)
        {
            const char c = str[pos + i];
            if (c < '0' || c > '9')
                return false;
            v = v * 10ull + (uint64_t) (c - '0');
        }
        outVal = v;
        return true;
    };

    auto parseNonNegDecimal = [] (const std::string& str, size_t pos, size_t len, double& outVal) -> bool
    {
        if (len == 0 || pos + len > str.size())
            return false;
        bool seenDot = false;
        bool seenDigit = false;
        for (size_t i = 0; i < len; ++i)
        {
            const char c = str[pos + i];
            if (c >= '0' && c <= '9')
                seenDigit = true;
            else if (c == '.' && ! seenDot)
                seenDot = true;
            else
                return false;
        }
        if (! seenDigit)
            return false;
        try
        {
            const double v = std::stod (str.substr (pos, len));
            if (! std::isfinite (v) || v < 0.0)
                return false;
            outVal = v;
            return true;
        }
        catch (...)
        {
            return false;
        }
    };

    const size_t sPos = s.find ('S');
    const size_t c1   = s.find (':');

    // Case 1 & 2: Exact fractional sample notation ('S') per ADM-005
    if (sPos != std::string::npos)
    {
        uint64_t denom = 0;
        if (! parseUint (s, sPos + 1, s.size() - sPos - 1, denom) || denom == 0)
            return std::nullopt;

        if (c1 == std::string::npos)
        {
            // Short form: zzzzzSfffff (z >= 0, f > 0, z may exceed f)
            uint64_t numer = 0;
            if (! parseUint (s, 0, sPos, numer))
                return std::nullopt;
            return (double) numer / (double) denom;
        }

        // Long form: hh:mm:ss.zzzzzSfffff
        const size_t c2 = s.find (':', c1 + 1);
        if (c2 == std::string::npos || c2 >= sPos)
            return std::nullopt;
        const size_t dot = s.find ('.', c2 + 1);
        if (dot == std::string::npos || dot >= sPos)
            return std::nullopt;

        uint64_t h = 0, m = 0, sec = 0, numer = 0;
        if (! parseUint (s, 0, c1, h)
            || ! parseUint (s, c1 + 1, c2 - c1 - 1, m)
            || ! parseUint (s, c2 + 1, dot - c2 - 1, sec)
            || ! parseUint (s, dot + 1, sPos - dot - 1, numer))
            return std::nullopt;
        if (numer >= denom)
            return std::nullopt;

        return (double) h * 3600.0 + (double) m * 60.0 + (double) sec + (double) numer / (double) denom;
    }

    // Case 3: Plain decimal seconds (ss.zzzzz) per ADM-005
    if (c1 == std::string::npos)
    {
        double sec = 0.0;
        if (! parseNonNegDecimal (s, 0, s.size(), sec))
            return std::nullopt;
        return sec;
    }

    // Case 4: Standard hh:mm:ss.zzzzz
    const size_t c2 = s.find (':', c1 + 1);
    if (c2 == std::string::npos)
        return std::nullopt;
    if (s.find (':', c2 + 1) != std::string::npos)
        return std::nullopt;

    uint64_t h = 0, m = 0;
    double sec = 0.0;
    if (! parseUint (s, 0, c1, h)
        || ! parseUint (s, c1 + 1, c2 - c1 - 1, m)
        || ! parseNonNegDecimal (s, c2 + 1, s.size() - c2 - 1, sec))
        return std::nullopt;

    return (double) h * 3600.0 + (double) m * 60.0 + sec;
}

//==============================================================================
torq::String buildAxml (const Metadata& meta, std::vector<ChnaEntry>& outChna)
{
    outChna.clear();
    const bool isDolby = (meta.profile == ExportProfile::dolbyAtmosV1_1);
    const int sr = torq::jmax (1, meta.sampleRate);
    const int fracDigits = (! isDolby && sr > 48000) ? 6 : 5;
    const double totalSec = (double) meta.numFrames / (double) sr;
    const auto zeroStr = formatAdmTime (0.0, fracDigits);
    const auto endStr  = formatAdmTime (totalSec, fracDigits);

    uint64_t tickScale = 1;
    for (int i = 0; i < fracDigits; ++i) tickScale *= 10ull;
    const uint64_t totalTicks = (uint64_t) std::llround (totalSec * (double) tickScale);

    std::ostringstream xml;
    xml << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n";
    xml << "<ebuCoreMain xmlns=\"urn:ebu:metadata-schema:ebuCore_2016\" "
           "xmlns:xsi=\"http://www.w3.org/2001/XMLSchema-instance\" "
           "schema=\"EBU_CORE_20160726.xsd\" xml:lang=\"en\">\n";
    xml << "  <coreMetadata>\n";
    xml << "    <format>\n";
    if (isDolby)
        xml << "      <audioFormatExtended>\n"; // DOLBY-001 / DOLBY-002: bare element, BS.2076-0
    else
        xml << "      <audioFormatExtended version=\"ITU-R_BS.2076-3\">\n"; // ADM-001

    std::ostringstream progRefs, contents, objects, packs, channels, streams, tracks, uids;
    uint32_t nextUid       = 1;
    uint32_t nextContentId = 0x1001;
    uint32_t nextBedObjId  = 0x1001;
    uint32_t nextDynObjId  = 0x100b; // DOLBY-015: dynamic Objects ALWAYS start at AO_100b
    uint32_t nextObjPackId = 0x1001; // DOLBY-015: independent contiguous AP_0003xxxx counter
    uint32_t nextObjChanId = 0x1001; // DOLBY-015: independent contiguous AC/AS/AT_0003xxxx counter
    int dynObjDisplayIdx   = 11;     // DOLBY-016 default Atmos_Obj_N numbering

    auto emitObjectChannelBlocks = [&] (uint32_t chNum, const std::vector<BlockKeyframe>& kfs)
    {
        if (kfs.empty())
        {
            const auto abId = hexId ("AB_0003", chNum, 4) + "_00000001";
            channels << "          <audioBlockFormat audioBlockFormatID=\"" << abId.toStdString()
                     << "\" rtime=\"" << zeroStr.toStdString()
                     << "\" duration=\"" << endStr.toStdString() << "\">\n"
                     << "            <cartesian>1</cartesian>\n"
                     << "            <position coordinate=\"X\">0.0000</position>\n"
                     << "            <position coordinate=\"Y\">1.0000</position>\n"
                     << "            <position coordinate=\"Z\">0.0000</position>\n";
            if (isDolby)
                channels << "            <jumpPosition interpolationLength=\"0.000000\">1</jumpPosition>\n";
            channels << "          </audioBlockFormat>\n";
            return;
        }

        // Quantize block boundaries on the exact output tick grid so consecutive blocks have zero overlap/gap (ADM-006)
        uint64_t prevEndTicks = 0;
        for (size_t b = 0; b < kfs.size(); ++b)
        {
            const auto& kf = kfs[b];
            const bool isLast = (b + 1 == kfs.size());
            uint64_t rTicks = (b == 0) ? (uint64_t) std::llround (torq::jmax (0.0, kf.rtimeSec) * (double) tickScale)
                                       : prevEndTicks;
            if (rTicks > totalTicks)
                rTicks = totalTicks;

            uint64_t endTicks = isLast
                ? totalTicks
                : (uint64_t) std::llround (torq::jmax (0.0, kf.rtimeSec + kf.durationSec) * (double) tickScale);
            if (endTicks < rTicks)
                endTicks = rTicks;
            if (endTicks > totalTicks)
                endTicks = totalTicks;
            prevEndTicks = endTicks;

            const double qRtime = (double) rTicks / (double) tickScale;
            const double qDur   = (double) (endTicks - rTicks) / (double) tickScale;

            const auto abId = hexId ("AB_0003", chNum, 4) + "_" + hexId ("", (uint32_t) (b + 1), 8);
            channels << "          <audioBlockFormat audioBlockFormatID=\"" << abId.toStdString()
                     << "\" rtime=\"" << formatAdmTime (qRtime, fracDigits).toStdString()
                     << "\" duration=\"" << formatAdmTime (qDur, fracDigits).toStdString() << "\">\n"
                     << "            <cartesian>1</cartesian>\n"
                     << "            <position coordinate=\"X\">" << formatCoord (kf.x).toStdString() << "</position>\n"
                     << "            <position coordinate=\"Y\">" << formatCoord (kf.y).toStdString() << "</position>\n"
                     << "            <position coordinate=\"Z\">" << formatCoord (kf.z).toStdString() << "</position>\n";

            // Size: isotropic all-or-none in Dolby mode (DOLBY-011)
            const float sz = kf.size > 1.0e-4f ? kf.size
                           : torq::jmax (kf.width, torq::jmax (kf.depth, kf.height));
            if (sz > 1.0e-4f)
            {
                if (isDolby)
                {
                    const auto szStr = formatUnit (sz).toStdString();
                    channels << "            <width>"  << szStr << "</width>\n"
                             << "            <depth>"  << szStr << "</depth>\n"
                             << "            <height>" << szStr << "</height>\n";
                }
                else
                {
                    const float bw = kf.width  > 1.0e-4f ? kf.width  : sz;
                    const float bd = kf.depth  > 1.0e-4f ? kf.depth  : sz;
                    const float bh = kf.height > 1.0e-4f ? kf.height : sz;
                    channels << "            <width>"  << formatUnit (bw).toStdString() << "</width>\n"
                             << "            <depth>"  << formatUnit (bd).toStdString() << "</depth>\n"
                             << "            <height>" << formatUnit (bh).toStdString() << "</height>\n";
                }
            }

            if (kf.hasDiffuse)
            {
                if (isDolby)
                    channels << "            <diffuse>" << (kf.diffuse >= 0.5f ? "1" : "0") << "</diffuse>\n";
                else
                    channels << "            <diffuse>" << formatUnit (kf.diffuse).toStdString() << "</diffuse>\n";
            }

            if (kf.channelLock)
            {
                if (! isDolby && kf.channelLockMaxDistance >= 0.0)
                    channels << "            <channelLock maxDistance=\"" << formatGainLinear ((float) kf.channelLockMaxDistance).toStdString() << "\">1</channelLock>\n";
                else
                    channels << "            <channelLock>1</channelLock>\n";
            }

            // DOLBY-011: importance == 0 forces gain == 0.0
            const bool inactive = kf.hasImportance && kf.importance == 0;
            if (inactive)
            {
                channels << "            <importance>0</importance>\n"
                         << "            <gain>0.000000</gain>\n";
            }
            else
            {
                if (kf.hasImportance && kf.importance >= 0 && kf.importance <= 10)
                    channels << "            <importance>" << kf.importance << "</importance>\n";
                if (std::abs (kf.gain - 1.0f) > 1.0e-4f)
                    channels << "            <gain>" << formatGainLinear (kf.gain).toStdString() << "</gain>\n";
            }

            // DOLBY-013: mandatory jumpPosition on every Objects block
            if (isDolby)
            {
                const char* interpLen = (b == 0) ? "0.000000" : "0.005208";
                channels << "            <jumpPosition interpolationLength=\"" << interpLen << "\">1</jumpPosition>\n";
            }
            else if (kf.hasJumpPosition)
            {
                if (kf.jumpPosition != 0)
                {
                    const double il = torq::jlimit (0.0, qDur, kf.interpolationLengthSec);
                    channels << "            <jumpPosition interpolationLength=\""
                             << formatAdmTime (il, fracDigits).toStdString() << "\">1</jumpPosition>\n";
                }
                else
                {
                    channels << "            <jumpPosition>0</jumpPosition>\n";
                }
            }

            channels << "          </audioBlockFormat>\n";
        }
    };

    // 1. Optional 7.1.2 Bed (channels 1..10)
    if (meta.hasBed712)
    {
        const auto acoId = hexId ("ACO_", nextContentId++, 4);
        const auto aoId  = hexId ("AO_",  nextBedObjId, 4);
        nextBedObjId += (uint32_t) bedChannels; // reserve AO_1002..AO_100a per DOLBY-015
        if (nextDynObjId < nextBedObjId)
            nextDynObjId = nextBedObjId;

        const torq::String bedPackId = isDolby ? "AP_00011001" : "AP_00010816";
        const torq::String bedContentName = "Atmos_Master_Content";
        const torq::String bedObjName = "Atmos_Bed_1";

        progRefs << "          <audioContentIDRef>" << acoId.toStdString() << "</audioContentIDRef>\n";

        contents << "        <audioContent audioContentID=\"" << acoId.toStdString()
                 << "\" audioContentName=\"" << bedContentName.toStdString() << "\">\n"
                 << "          <audioObjectIDRef>" << aoId.toStdString() << "</audioObjectIDRef>\n"
                 << "          <dialogue mixedContentKind=\"0\">2</dialogue>\n"
                 << "        </audioContent>\n";

        objects << "        <audioObject audioObjectID=\"" << aoId.toStdString()
                << "\" audioObjectName=\"" << bedObjName.toStdString()
                << "\" start=\"" << zeroStr.toStdString()
                << "\" duration=\"" << endStr.toStdString() << "\">\n"
                << "          <audioPackFormatIDRef>" << bedPackId.toStdString() << "</audioPackFormatIDRef>\n";

        if (isDolby)
        {
            packs << "        <audioPackFormat audioPackFormatID=\"" << bedPackId.toStdString()
                  << "\" audioPackFormatName=\"" << bedObjName.toStdString()
                  << "\" typeLabel=\"0001\" typeDefinition=\"DirectSpeakers\">\n";

            for (int ch = 0; ch < bedChannels; ++ch)
            {
                const auto& def = kDolbyBed712[ch];
                const auto atuId = hexId ("ATU_", nextUid++, 8);

                objects << "          <audioTrackUIDRef>" << atuId.toStdString() << "</audioTrackUIDRef>\n";
                packs   << "          <audioChannelFormatIDRef>" << def.channelId << "</audioChannelFormatIDRef>\n";

                channels << "        <audioChannelFormat audioChannelFormatID=\"" << def.channelId
                         << "\" audioChannelFormatName=\"" << def.name
                         << "\" typeLabel=\"0001\" typeDefinition=\"DirectSpeakers\">\n"
                         << "          <audioBlockFormat audioBlockFormatID=\"" << def.blockId << "\">\n"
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

            packs << "        </audioPackFormat>\n";
        }
        else
        {
            // ITU-R BS.2076-3 + BS.2094-2 Common Definitions Cartesian 7.1.2 (AP_00010816) + PCM shortcut (ADM-007)
            for (int ch = 0; ch < bedChannels; ++ch)
            {
                const auto acId  = hexId ("AC_0001", kBs2094Bed712Cart[ch], 4);
                const auto trRef = acId + "_00";
                const auto atuId = hexId ("ATU_", nextUid++, 8);

                objects << "          <audioTrackUIDRef>" << atuId.toStdString() << "</audioTrackUIDRef>\n";

                uids << "        <audioTrackUID UID=\"" << atuId.toStdString()
                     << "\" sampleRate=\"" << sr << "\" bitDepth=\"" << meta.bitsPerSample << "\">\n"
                     << "          <audioChannelFormatIDRef>" << acId.toStdString() << "</audioChannelFormatIDRef>\n"
                     << "          <audioPackFormatIDRef>" << bedPackId.toStdString() << "</audioPackFormatIDRef>\n"
                     << "        </audioTrackUID>\n";

                outChna.push_back ({ (uint16_t) (ch + 1), atuId, trRef, bedPackId });
            }
        }

        objects << "        </audioObject>\n";
    }

    // 2. Dynamic 3D Object tracks
    for (const auto& obj : meta.objects)
    {
        const std::string defObjName = "Atmos_Obj_" + std::to_string (dynObjDisplayIdx);
        const auto baseRaw = truncateUtf8 (obj.name, obj.isStereoPair ? 58u : 60u, defObjName.c_str());
        const auto safeBase = escapeXml (baseRaw);
        const auto acoId = hexId ("ACO_", nextContentId++, 4);
        progRefs << "          <audioContentIDRef>" << acoId.toStdString() << "</audioContentIDRef>\n";

        if (isDolby)
        {
            // DOLBY-014 & DOLBY-015: 1 channel / 1 UID per audioObject & audioPackFormat.
            // Stereo object pairs export as 2 separate mono Objects ("<name> L", "<name> R") under 1 audioContent.
            const int sides = obj.isStereoPair ? 2 : 1;
            std::vector<torq::String> sideAoIds;
            sideAoIds.reserve ((size_t) sides);

            for (int s = 0; s < sides; ++s)
            {
                const auto aoId   = hexId ("AO_", nextDynObjId++, 4);
                const auto packId = hexId ("AP_0003", nextObjPackId++, 4);
                const uint32_t chNum = nextObjChanId++;
                const auto acId   = hexId ("AC_0003", chNum, 4);
                const auto asId   = hexId ("AS_0003", chNum, 4);
                const auto atId   = hexId ("AT_0003", chNum, 4) + "_01";
                const auto atuId  = hexId ("ATU_", nextUid++, 8);
                ++dynObjDisplayIdx;

                const torq::String sideNameRaw = obj.isStereoPair
                    ? truncateUtf8 (baseRaw + (s == 0 ? " L" : " R"), 60u, defObjName.c_str())
                    : baseRaw;
                const auto sideSafe = escapeXml (sideNameRaw);
                const auto& kfs = (s == 0) ? obj.keyframesL : obj.keyframesR;

                sideAoIds.push_back (aoId);

                objects << "        <audioObject audioObjectID=\"" << aoId.toStdString()
                        << "\" audioObjectName=\"" << sideSafe.toStdString()
                        << "\" start=\"" << zeroStr.toStdString()
                        << "\" duration=\"" << endStr.toStdString() << "\">\n"
                        << "          <audioPackFormatIDRef>" << packId.toStdString() << "</audioPackFormatIDRef>\n"
                        << "          <audioTrackUIDRef>" << atuId.toStdString() << "</audioTrackUIDRef>\n"
                        << "        </audioObject>\n";

                packs << "        <audioPackFormat audioPackFormatID=\"" << packId.toStdString()
                      << "\" audioPackFormatName=\"" << sideSafe.toStdString()
                      << "\" typeLabel=\"0003\" typeDefinition=\"Objects\">\n"
                      << "          <audioChannelFormatIDRef>" << acId.toStdString() << "</audioChannelFormatIDRef>\n"
                      << "        </audioPackFormat>\n";

                channels << "        <audioChannelFormat audioChannelFormatID=\"" << acId.toStdString()
                         << "\" audioChannelFormatName=\"" << sideSafe.toStdString()
                         << "\" typeLabel=\"0003\" typeDefinition=\"Objects\">\n";
                emitObjectChannelBlocks (chNum, kfs);
                channels << "        </audioChannelFormat>\n";

                streams << "        <audioStreamFormat audioStreamFormatID=\"" << asId.toStdString()
                        << "\" audioStreamFormatName=\"PCM_" << sideSafe.toStdString()
                        << "\" formatLabel=\"0001\" formatDefinition=\"PCM\">\n"
                        << "          <audioChannelFormatIDRef>" << acId.toStdString() << "</audioChannelFormatIDRef>\n"
                        << "          <audioPackFormatIDRef>" << packId.toStdString() << "</audioPackFormatIDRef>\n"
                        << "          <audioTrackFormatIDRef>" << atId.toStdString() << "</audioTrackFormatIDRef>\n"
                        << "        </audioStreamFormat>\n";

                tracks << "        <audioTrackFormat audioTrackFormatID=\"" << atId.toStdString()
                       << "\" audioTrackFormatName=\"PCM_" << sideSafe.toStdString()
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

            contents << "        <audioContent audioContentID=\"" << acoId.toStdString()
                     << "\" audioContentName=\"" << safeBase.toStdString() << "\">\n";
            for (const auto& aoId : sideAoIds)
                contents << "          <audioObjectIDRef>" << aoId.toStdString() << "</audioObjectIDRef>\n";
            contents << "          <dialogue mixedContentKind=\"0\">2</dialogue>\n"
                     << "        </audioContent>\n";
        }
        else
        {
            // ITU-R BS.2076-3 mode: PCM shortcut (omit AT/AS, use AC_yyyyxxxx_00 in chna)
            const auto aoId   = hexId ("AO_", nextDynObjId++, 4);
            const auto packId = hexId ("AP_0003", nextObjPackId++, 4);
            ++dynObjDisplayIdx;

            contents << "        <audioContent audioContentID=\"" << acoId.toStdString()
                     << "\" audioContentName=\"" << safeBase.toStdString() << "\">\n"
                     << "          <audioObjectIDRef>" << aoId.toStdString() << "</audioObjectIDRef>\n"
                     << "          <dialogue mixedContentKind=\"0\">2</dialogue>\n"
                     << "        </audioContent>\n";

            objects << "        <audioObject audioObjectID=\"" << aoId.toStdString()
                    << "\" audioObjectName=\"" << safeBase.toStdString()
                    << "\" start=\"" << zeroStr.toStdString()
                    << "\" duration=\"" << endStr.toStdString() << "\">\n"
                    << "          <audioPackFormatIDRef>" << packId.toStdString() << "</audioPackFormatIDRef>\n";

            packs << "        <audioPackFormat audioPackFormatID=\"" << packId.toStdString()
                  << "\" audioPackFormatName=\"" << safeBase.toStdString()
                  << "\" typeLabel=\"0003\" typeDefinition=\"Objects\">\n";

            const int sides = obj.isStereoPair ? 2 : 1;
            for (int s = 0; s < sides; ++s)
            {
                const uint32_t chNum = nextObjChanId++;
                const auto acId  = hexId ("AC_0003", chNum, 4);
                const auto trRef = acId + "_00";
                const auto atuId = hexId ("ATU_", nextUid++, 8);
                const auto chName = obj.isStereoPair ? (safeBase + (s == 0 ? " L" : " R")) : safeBase;
                const auto& kfs = (s == 0) ? obj.keyframesL : obj.keyframesR;

                objects << "          <audioTrackUIDRef>" << atuId.toStdString() << "</audioTrackUIDRef>\n";
                packs   << "          <audioChannelFormatIDRef>" << acId.toStdString() << "</audioChannelFormatIDRef>\n";

                channels << "        <audioChannelFormat audioChannelFormatID=\"" << acId.toStdString()
                         << "\" audioChannelFormatName=\"" << chName.toStdString()
                         << "\" typeLabel=\"0003\" typeDefinition=\"Objects\">\n";
                emitObjectChannelBlocks (chNum, kfs);
                channels << "        </audioChannelFormat>\n";

                uids << "        <audioTrackUID UID=\"" << atuId.toStdString()
                     << "\" sampleRate=\"" << sr << "\" bitDepth=\"" << meta.bitsPerSample << "\">\n"
                     << "          <audioChannelFormatIDRef>" << acId.toStdString() << "</audioChannelFormatIDRef>\n"
                     << "          <audioPackFormatIDRef>" << packId.toStdString() << "</audioPackFormatIDRef>\n"
                     << "        </audioTrackUID>\n";

                outChna.push_back ({ (uint16_t) (obj.firstChannelIndex + s + 1), atuId, trRef, packId });
            }

            objects << "        </audioObject>\n";
            packs   << "        </audioPackFormat>\n";
        }
    }

    // Write <audioProgramme>
    const auto progName = escapeXml (truncateUtf8 (meta.programmeName, 64u, "Atmos_Master"));
    xml << "        <audioProgramme audioProgrammeID=\"APR_1001\" audioProgrammeName=\""
        << progName.toStdString()
        << "\" start=\"" << zeroStr.toStdString()
        << "\" end=\"" << endStr.toStdString() << "\">\n";
    xml << progRefs.str();

    // ADM-015 / DOLBY-002: emit loudnessMetadata ONLY in ITU-R BS.2076-3 mode (forbidden in Dolby axml)
    if (! isDolby && meta.hasLoudness && std::isfinite (meta.integratedLoudness))
    {
        char lufsBuf[32], tpBuf[32];
        std::snprintf (lufsBuf, sizeof (lufsBuf), "%.2f", meta.integratedLoudness);
        std::snprintf (tpBuf, sizeof (tpBuf), "%.2f", std::isfinite (meta.maxTruePeak) ? meta.maxTruePeak : -100.0);
        xml << "          <loudnessMetadata>\n"
            << "            <integratedLoudness>" << lufsBuf << "</integratedLoudness>\n"
            << "            <maxTruePeak>" << tpBuf << "</maxTruePeak>\n"
            << "            <renderer>\n"
            << "              <name>" << escapeXml (meta.loudnessRendererName.isNotEmpty() ? meta.loudnessRendererName : "Torqwave SpatialRenderer").toStdString() << "</name>\n"
            << "              <audioPackFormatIDRef>AP_00010003</audioPackFormatIDRef>\n"
            << "            </renderer>\n"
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

//==============================================================================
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

    // BW64-008: payload size must be 4 + 40 * N
    if (((size - 4) % 40) != 0)
        return false;

    const uint16_t numTracks = readLE16 (data + 0);
    const uint16_t numUIDs = readLE16 (data + 2);
    const size_t totalSlots = (size - 4) / 40;

    if (numUIDs > totalSlots || numTracks == 0 || numUIDs == 0)
        return false;

    // BW64-008: unused audioID slots [numUIDs..totalSlots-1] SHALL be all zero bytes
    for (size_t s = numUIDs; s < totalSlots; ++s)
    {
        const uint8_t* rec = data + 4 + s * 40;
        for (size_t b = 0; b < 40; ++b)
            if (rec[b] != 0)
                return false;
    }

    outNumTracks = (int) numTracks;
    outEntries.reserve (numUIDs);

    auto readAscii = [] (const uint8_t* src, size_t len) -> torq::String
    {
        size_t n = 0;
        while (n < len && src[n] != 0)
            ++n;
        return torq::String (std::string (reinterpret_cast<const char*> (src), n));
    };

    for (size_t i = 0; i < numUIDs; ++i)
    {
        const uint8_t* rec = data + 4 + i * 40;
        if (rec[39] != 0) // BW64-009: pad byte must be 0x00
            return false;

        ChnaEntry e;
        e.trackIndex     = readLE16 (rec + 0);
        e.trackUid       = readAscii (rec + 2, 12);
        e.trackFormatRef = readAscii (rec + 14, 14);
        e.packFormatRef  = readAscii (rec + 28, 11);

        const std::string uidN = normId (e.trackUid);
        const std::string trN  = normId (e.trackFormatRef);
        const std::string pkN  = normId (e.packFormatRef);

        if (! isValidAtuId (uidN))
            return false;
        if (! isValidAtId (trN) && ! isValidAcPcmTrackRef (trN))
            return false;
        if (! pkN.empty() && ! isValidApId (pkN))
            return false;

        outEntries.push_back (std::move (e));
    }

    return true;
}

//==============================================================================
// EBU Tech 3285 Supplement 6 <dbmd> chunk framing + checksum validator (DOLBY-018)
//==============================================================================
bool validateDbmdChunk (const uint8_t* data, size_t size, torq::StringArray* errorsOut)
{
    if (data == nullptr || size < 5)
    {
        if (errorsOut) errorsOut->add ("dbmd chunk too small (< 5 bytes).");
        return false;
    }

    // Bytes 0..3: version (packed 4-byte uint32)
    size_t pos = 4;
    bool terminated = false;
    while (pos < size)
    {
        const uint8_t segId = data[pos++];
        if (segId == 0)
        {
            terminated = true;
            // Optional 1 trailing padding byte to keep even length
            if (size - pos > 1)
            {
                if (errorsOut) errorsOut->add ("dbmd has unexpected trailing bytes after terminator.");
                return false;
            }
            break;
        }

        if (pos + 2 > size)
        {
            if (errorsOut) errorsOut->add ("dbmd truncated before metadata_segment_size.");
            return false;
        }
        const uint16_t rawSize = readLE16 (data + pos);
        pos += 2;
        const size_t segSize = (rawSize == 0) ? 65535u : (size_t) rawSize;

        if (segSize + 1u > size - pos)
        {
            if (errorsOut) errorsOut->add ("dbmd segment payload exceeds chunk size.");
            return false;
        }

        // EBU Tech 3285 Suppl. 6 §3.3 two's-complement checksum:
        // checksum = metadata_segment_size; for each payload byte: checksum = (checksum + byte) & 0xFF;
        // expected = ((~checksum) + 1) & 0xFF.
        uint32_t sum = rawSize & 0xffu;
        for (size_t j = 0; j < segSize; ++j)
            sum = (sum + data[pos + j]) & 0xffu;
        const uint8_t expected = (uint8_t) (((~sum) + 1u) & 0xffu);
        const uint8_t actual = data[pos + segSize];
        if (actual != expected)
        {
            if (errorsOut) errorsOut->add ("dbmd segment checksum mismatch (segment id=" + torq::String ((int) segId) + ").");
            return false;
        }

        pos += segSize + 1u;
    }

    if (! terminated)
    {
        if (errorsOut) errorsOut->add ("dbmd chunk missing 0x00 segment terminator.");
        return false;
    }
    return true;
}

//==============================================================================
namespace
{
    void finalizeValidation (ValidationReport& r,
                             ValidationProfile profile,
                             bool isRf64, bool isBw64,
                             bool hasDs64, uint64_t ds64ChunkTotalBytes, uint64_t ds64RiffSize,
                             uint64_t junkChunkTotalBytes, bool hasJunk,
                             bool hasFmt, bool hasData, bool fmtBeforeData,
                             uint16_t formatTag, uint16_t blockAlign, uint32_t bytesPerSec, bool validExtGuid,
                             uint64_t dataBytes,
                             int axmlCount, int bxmlCount, int sxmlCount,
                             const torq::String& axmlStr,
                             const std::vector<ChnaEntry>& chnaEntries,
                             size_t chnaTotalSlots, int chnaNumTracks)
    {
        const bool strictDolby = (profile == ValidationProfile::dolbyAtmosV1_1);
        const bool strictItu   = (profile == ValidationProfile::ituBs2076_3);

        if ((isRf64 || isBw64) && ! hasDs64)
            r.errors.add ("RF64/BW64 file missing mandatory ds64 chunk at offset 12.");

        if (! hasFmt) r.errors.add ("Missing fmt chunk.");
        if (! hasData) r.errors.add ("Missing data chunk.");
        if (hasFmt && hasData && ! fmtBeforeData)
            r.errors.add ("fmt chunk must precede data chunk.");
        if (! r.hasBext) r.warnings.add ("Missing bext (Broadcast Wave) chunk.");

        // BW64-010: XML chunk uniqueness and mutual exclusion rules
        if (axmlCount > 1) r.errors.add ("Duplicate axml chunk (at most one allowed).");
        if (bxmlCount > 1) r.errors.add ("Duplicate bxml chunk (at most one allowed).");
        if (sxmlCount > 1) r.errors.add ("Duplicate sxml chunk (at most one allowed).");
        if (axmlCount > 0 && bxmlCount > 0)
            r.errors.add ("File contains both axml and bxml chunks (mutually exclusive per BS.2088).");

        if (axmlCount == 0 && bxmlCount == 0)
            r.errors.add ("Missing axml (ITU-R BS.2076) chunk.");
        else if (axmlCount == 0 && bxmlCount > 0)
            r.errors.add ("bxml ADM payload decoding is not supported.");

        if ((axmlCount > 0 || bxmlCount > 0) && ! r.hasChna)
            r.errors.add ("Missing valid chna chunk.");

        if (strictDolby)
        {
            if (isBw64)
                r.errors.add ("Dolby Profile v1.1 forbids BW64 container (use RIFF < 4 GiB or RF64 >= 4 GiB).");
            if (hasJunk && junkChunkTotalBytes > 64ull)
                r.errors.add ("Dolby Profile v1.1 requires JUNK chunk <= 64 bytes.");
            if (hasDs64 && ds64ChunkTotalBytes > 64ull)
                r.errors.add ("Dolby Profile v1.1 requires ds64 chunk <= 64 bytes.");
            if (bxmlCount > 0 || sxmlCount > 0)
                r.errors.add ("Dolby Profile v1.1 forbids bxml/sxml chunks.");
        }
        else if (strictItu)
        {
            if (isRf64)
                r.warnings.add ("ITU-R BS.2088-2 uses BW64 (not RF64) for >= 4 GiB files.");
        }
        (void) ds64RiffSize;

        if (hasFmt)
        {
            if (formatTag == 0xfffe)
            {
                if (! validExtGuid)
                    r.errors.add ("WAVE_FORMAT_EXTENSIBLE fmt chunk has invalid/non-PCM SubFormat GUID.");
                if (strictDolby)
                    r.errors.add ("Dolby Profile v1.1 requires formatTag=0x0001 (WAVE_FORMAT_PCM), not 0xFFFE.");
            }
            else if (formatTag != 1)
            {
                r.errors.add ("fmt chunk is not PCM (formatTag=" + torq::String (formatTag) + ").");
            }

            if (r.numChannels <= 0 || r.numChannels > maxChannels)
                r.errors.add ("Channel count out of ADM range 1..128 (" + torq::String (r.numChannels) + ").");

            const uint32_t expectedBlockAlign = (uint32_t) torq::jmax (0, r.numChannels) * (uint32_t) ((r.bitsPerSample + 7) / 8);
            if (blockAlign == 0 || (uint32_t) blockAlign != expectedBlockAlign)
                r.errors.add ("fmt blockAlign (" + torq::String (blockAlign) + ") does not match channels * ceil(bitsPerSample/8).");
            if (r.sampleRate <= 0 || (uint64_t) bytesPerSec != (uint64_t) r.sampleRate * (uint64_t) blockAlign)
                r.errors.add ("fmt bytesPerSecond does not match sampleRate * blockAlign.");

            if (r.sampleRate != 48000 && r.sampleRate != 96000)
            {
                if (strictDolby)
                    r.errors.add ("Dolby Profile v1.1 requires 48000 or 96000 Hz sample rate.");
                else
                    r.warnings.add ("Non-standard ADM sample rate (" + torq::String (r.sampleRate) + " Hz; pro Atmos expects 48000 or 96000 Hz).");
            }
            if (r.bitsPerSample != 24)
            {
                if (strictDolby)
                    r.errors.add ("Dolby Profile v1.1 requires 24-bit PCM.");
                else
                    r.warnings.add ("Non-standard ADM bit depth (" + torq::String (r.bitsPerSample) + "-bit; pro Atmos expects 24-bit PCM).");
            }
            if (blockAlign > 0)
                r.numFrames = dataBytes / blockAlign;
        }

        // Cross-check chna bounds even if axml is missing (BW64-008, DOLBY-006)
        if (r.hasChna && hasFmt)
        {
            if (chnaNumTracks > r.numChannels)
                r.errors.add ("chna numTracks exceeds fmt numChannels.");
            std::set<uint16_t> seenTracks;
            for (const auto& ce : chnaEntries)
            {
                if (ce.trackIndex == 0 || ce.trackIndex > r.numChannels)
                    r.errors.add ("chna trackIndex out of range: " + torq::String (ce.trackIndex));
                if (strictDolby && ! seenTracks.insert (ce.trackIndex).second)
                    r.errors.add ("Dolby Profile v1.1 forbids multiple UIDs per trackIndex: " + torq::String (ce.trackIndex));
            }
            if (strictDolby)
            {
                if (chnaNumTracks != r.numChannels || (int) chnaEntries.size() != r.numChannels
                    || chnaTotalSlots != chnaEntries.size())
                    r.errors.add ("Dolby Profile v1.1 requires chna N == numUIDs == numTracks == numChannels with no unused slots.");
            }
        }

        if (r.hasAxml && axmlCount == 1)
        {
            const double essenceDur = (r.sampleRate > 0) ? ((double) r.numFrames / (double) r.sampleRate) : -1.0;
            auto parsed = parseAxmlString (axmlStr, profile, essenceDur, r.sampleRate, r.bitsPerSample);
            r.admVersion        = parsed.admVersion;
            r.bedChannels       = parsed.bedChannels;
            r.numObjectChannels = parsed.objectChannels;
            r.hasLoudness       = parsed.hasLoudness;
            r.integratedLoudness = parsed.integratedLoudness;
            r.maxTruePeak       = parsed.maxTruePeak;
            r.numProgrammes     = parsed.numProgrammes;
            r.numAudioObjects   = parsed.numAudioObjects;
            r.numBedObjects     = parsed.numBedObjects;
            r.numDynamicObjects = parsed.numDynamicObjects;
            for (const auto& e : parsed.errors) r.errors.add (e);
            for (const auto& w : parsed.warnings) r.warnings.add (w);

            if (strictDolby && hasFmt)
            {
                if (parsed.numChannels != r.numChannels || parsed.numStreams != r.numChannels
                    || parsed.numTracks != r.numChannels || (int) parsed.trackUids.size() != r.numChannels)
                    r.errors.add ("Dolby Profile v1.1 requires AT/AS/AC/ATU counts equal to PCM channel count.");
            }

            // Cross-check chna entries against axml audioTrackUIDs case-insensitively (ADM-004)
            for (const auto& ce : chnaEntries)
            {
                const std::string uidN = normId (ce.trackUid);
                if (parsed.trackUids.find (uidN) == parsed.trackUids.end())
                    r.errors.add ("chna UID missing in axml: " + ce.trackUid);
            }
        }

        r.ok = r.errors.isEmpty();
    }
}

ValidationReport validateBytes (const uint8_t* data, size_t size, ValidationProfile profile)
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

    uint64_t ds64RiffSize = 0, ds64DataSize = 0;
    std::map<std::string, uint64_t> ds64Table;
    bool hasDs64 = false, hasJunk = false;
    uint64_t ds64ChunkTotal = 0, junkChunkTotal = 0;
    uint16_t formatTag = 0, blockAlign = 0;
    uint32_t bytesPerSec = 0;
    bool validExtGuid = false;
    uint64_t dataBytes = 0;
    bool hasFmt = false, hasData = false, fmtBeforeData = false;
    std::vector<ChnaEntry> chnaEntries;
    size_t chnaTotalSlots = 0;
    int chnaNumTracks = 0;
    int axmlCount = 0, bxmlCount = 0, sxmlCount = 0;
    torq::String axmlStr;

    size_t pos = 12;
    bool firstChunk = true;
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

        if (firstChunk)
        {
            firstChunk = false;
            if ((isRf64 || isBw64) && std::memcmp (id, "ds64", 4) != 0)
                r.errors.add ("RF64/BW64 requires ds64 as the very first sub-chunk at offset 12.");
        }

        if (std::memcmp (id, "ds64", 4) == 0 && ckLen >= 28)
        {
            hasDs64 = true;
            ds64ChunkTotal = ckLen + 8ull;
            ds64RiffSize = readLE64 (data + pos + 0);
            ds64DataSize = readLE64 (data + pos + 8);
            const uint32_t tableLen = readLE32 (data + pos + 24);
            const size_t maxEntries = std::min<size_t> (tableLen, (size_t) ((ckLen - 28) / 12));
            for (size_t t = 0; t < maxEntries; ++t)
            {
                const uint8_t* te = data + pos + 28 + t * 12;
                ds64Table[std::string (reinterpret_cast<const char*> (te), 4)] = readLE64 (te + 4);
            }
        }
        else if (std::memcmp (id, "JUNK", 4) == 0)
        {
            hasJunk = true;
            junkChunkTotal = ckLen + 8ull;
        }
        else if (std::memcmp (id, "fmt ", 4) == 0 && ckLen >= 16)
        {
            hasFmt = true;
            if (! hasData) fmtBeforeData = true;
            formatTag = readLE16 (data + pos + 0);
            r.numChannels = (int) readLE16 (data + pos + 2);
            r.sampleRate = (int) readLE32 (data + pos + 4);
            bytesPerSec = readLE32 (data + pos + 8);
            blockAlign = readLE16 (data + pos + 12);
            r.bitsPerSample = (int) readLE16 (data + pos + 14);
            if (formatTag == 0xfffe && ckLen >= 40)
                validExtGuid = (std::memcmp (data + pos + 24, kPcmSubFormatGuid, 16) == 0);
        }
        else if (std::memcmp (id, "bext", 4) == 0)
        {
            const auto pb = parseBextPayload (data + pos, (size_t) ckLen, &r.warnings);
            if (pb.valid)
            {
                r.hasBext = true;
                r.timeReference = pb.timeReference;
                r.bextHasLoudness = pb.hasLoudness;
                r.bextIntegratedLoudness = pb.integratedLoudness;
                r.bextMaxTruePeak = pb.maxTruePeak;
            }
            else
            {
                r.errors.add ("Invalid bext chunk (must be >= 602 bytes).");
            }
        }
        else if (std::memcmp (id, "data", 4) == 0)
        {
            hasData = true;
            dataBytes = ckLen;
        }
        else if (std::memcmp (id, "chna", 4) == 0)
        {
            chnaTotalSlots = ckLen >= 4 ? (size_t) ((ckLen - 4) / 40) : 0;
            r.hasChna = parseChna (data + pos, (size_t) ckLen, chnaNumTracks, chnaEntries);
            r.numChnaEntries = (int) chnaEntries.size();
            if (! r.hasChna)
                r.errors.add ("Invalid or truncated chna chunk.");
        }
        else if (std::memcmp (id, "axml", 4) == 0)
        {
            ++axmlCount;
            r.hasAxml = true;
            const size_t clampedLen = std::min<size_t> ((size_t) ckLen, 32u * 1024u * 1024u);
            axmlStr = torq::String (std::string (reinterpret_cast<const char*> (data + pos), clampedLen));
        }
        else if (std::memcmp (id, "bxml", 4) == 0)
        {
            ++bxmlCount;
            r.hasBxml = true;
        }
        else if (std::memcmp (id, "sxml", 4) == 0)
        {
            ++sxmlCount;
            r.hasSxml = true;
        }
        else if (std::memcmp (id, "dbmd", 4) == 0)
        {
            r.hasDbmd = true;
            r.dbmdValid = validateDbmdChunk (data + pos, (size_t) ckLen, &r.errors);
        }

        const uint64_t padded = ckLen + (ckLen & 1ull);
        if (padded > avail)
            break;
        pos += (size_t) padded;
    }

    finalizeValidation (r, profile, isRf64, isBw64, hasDs64, ds64ChunkTotal, ds64RiffSize,
                        junkChunkTotal, hasJunk, hasFmt, hasData, fmtBeforeData,
                        formatTag, blockAlign, bytesPerSec, validExtGuid, dataBytes,
                        axmlCount, bxmlCount, sxmlCount, axmlStr, chnaEntries, chnaTotalSlots, chnaNumTracks);
    return r;
}

ValidationReport validateFile (const torq::File& file, ValidationProfile profile)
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
    uint64_t ds64RiffSize = 0, ds64DataSize = 0;
    std::map<std::string, uint64_t> ds64Table;
    bool hasDs64 = false, hasJunk = false;
    uint64_t ds64ChunkTotal = 0, junkChunkTotal = 0;
    uint16_t formatTag = 0, blockAlign = 0;
    uint32_t bytesPerSec = 0;
    bool validExtGuid = false;
    uint64_t dataBytes = 0;
    bool hasFmt = false, hasData = false, fmtBeforeData = false;
    std::vector<ChnaEntry> chnaEntries;
    size_t chnaTotalSlots = 0;
    int chnaNumTracks = 0;
    int axmlCount = 0, bxmlCount = 0, sxmlCount = 0;
    torq::String axmlStr;

    uint64_t pos = 12;
    bool firstChunk = true;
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

        // BW64-003: overflow-safe bounds check (never compute pos + ckLen!)
        const uint64_t avail = fileSize - pos;
        if (ckLen > avail)
        {
            r.warnings.add ("Truncated chunk: " + torq::String (std::string (id, 4)));
            ckLen = avail;
        }

        if (firstChunk)
        {
            firstChunk = false;
            if ((isRf64 || isBw64) && std::memcmp (id, "ds64", 4) != 0)
                r.errors.add ("RF64/BW64 requires ds64 as the very first sub-chunk at offset 12.");
        }

        if (std::memcmp (id, "ds64", 4) == 0 && ckLen >= 28 && ckLen <= 1024 * 1024)
        {
            std::vector<uint8_t> b ((size_t) ckLen);
            in.read (reinterpret_cast<char*> (b.data()), (std::streamsize) ckLen);
            hasDs64 = true;
            ds64ChunkTotal = ckLen + 8ull;
            ds64RiffSize = readLE64 (b.data() + 0);
            ds64DataSize = readLE64 (b.data() + 8);
            const uint32_t tableLen = readLE32 (b.data() + 24);
            const size_t maxEntries = std::min<size_t> (tableLen, (size_t) ((ckLen - 28) / 12));
            for (size_t t = 0; t < maxEntries; ++t)
            {
                const uint8_t* te = b.data() + 28 + t * 12;
                ds64Table[std::string (reinterpret_cast<const char*> (te), 4)] = readLE64 (te + 4);
            }
        }
        else if (std::memcmp (id, "JUNK", 4) == 0)
        {
            hasJunk = true;
            junkChunkTotal = ckLen + 8ull;
        }
        else if (std::memcmp (id, "fmt ", 4) == 0 && ckLen >= 16 && ckLen <= 4096)
        {
            std::vector<uint8_t> b ((size_t) ckLen);
            in.read (reinterpret_cast<char*> (b.data()), (std::streamsize) ckLen);
            hasFmt = true;
            if (! hasData) fmtBeforeData = true;
            formatTag = readLE16 (b.data() + 0);
            r.numChannels = (int) readLE16 (b.data() + 2);
            r.sampleRate = (int) readLE32 (b.data() + 4);
            bytesPerSec = readLE32 (b.data() + 8);
            blockAlign = readLE16 (b.data() + 12);
            r.bitsPerSample = (int) readLE16 (b.data() + 14);
            if (formatTag == 0xfffe && ckLen >= 40)
                validExtGuid = (std::memcmp (b.data() + 24, kPcmSubFormatGuid, 16) == 0);
        }
        else if (std::memcmp (id, "bext", 4) == 0 && ckLen <= 4u * 1024u * 1024u)
        {
            std::vector<uint8_t> b ((size_t) ckLen);
            in.read (reinterpret_cast<char*> (b.data()), (std::streamsize) ckLen);
            const auto pb = parseBextPayload (b.data(), b.size(), &r.warnings);
            if (pb.valid)
            {
                r.hasBext = true;
                r.timeReference = pb.timeReference;
                r.bextHasLoudness = pb.hasLoudness;
                r.bextIntegratedLoudness = pb.integratedLoudness;
                r.bextMaxTruePeak = pb.maxTruePeak;
            }
            else
            {
                r.errors.add ("Invalid bext chunk (must be >= 602 bytes).");
            }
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
            chnaTotalSlots = ckLen >= 4 ? (size_t) ((ckLen - 4) / 40) : 0;
            r.hasChna = parseChna (b.data(), b.size(), chnaNumTracks, chnaEntries);
            r.numChnaEntries = (int) chnaEntries.size();
            if (! r.hasChna)
                r.errors.add ("Invalid chna chunk.");
        }
        else if (std::memcmp (id, "axml", 4) == 0 && ckLen <= 32u * 1024u * 1024u)
        {
            ++axmlCount;
            std::string s ((size_t) ckLen, '\0');
            in.read (s.data(), (std::streamsize) ckLen);
            r.hasAxml = true;
            axmlStr = torq::String (s);
        }
        else if (std::memcmp (id, "bxml", 4) == 0)
        {
            ++bxmlCount;
            r.hasBxml = true;
        }
        else if (std::memcmp (id, "sxml", 4) == 0)
        {
            ++sxmlCount;
            r.hasSxml = true;
        }
        else if (std::memcmp (id, "dbmd", 4) == 0 && ckLen <= 4u * 1024u * 1024u)
        {
            std::vector<uint8_t> b ((size_t) ckLen);
            in.read (reinterpret_cast<char*> (b.data()), (std::streamsize) ckLen);
            r.hasDbmd = true;
            r.dbmdValid = validateDbmdChunk (b.data(), b.size(), &r.errors);
        }

        const uint64_t padded = ckLen + (ckLen & 1ull);
        if (padded > avail)
            break;
        pos += padded;
    }

    finalizeValidation (r, profile, isRf64, isBw64, hasDs64, ds64ChunkTotal, ds64RiffSize,
                        junkChunkTotal, hasJunk, hasFmt, hasData, fmtBeforeData,
                        formatTag, blockAlign, bytesPerSec, validExtGuid, dataBytes,
                        axmlCount, bxmlCount, sxmlCount, axmlStr, chnaEntries, chnaTotalSlots, chnaNumTracks);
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
    ExportProfile profile = ExportProfile::dolbyAtmosV1_1;
    uint64_t bextPayloadOffset = 0;
    uint64_t dataChunkOffset = 0;
    uint64_t dataBytesWritten = 0;
    std::vector<uint8_t> scratch;
    bool isOpen = false;
};

StreamingWriter::StreamingWriter() : impl (std::make_unique<Impl>()) {}
StreamingWriter::~StreamingWriter() = default;

bool StreamingWriter::open (const torq::File& target, int numChannels, int sampleRate, int bitsPerSample,
                            uint64_t timeReference, const torq::String& description,
                            bool forceRf64, bool useBw64,
                            ExportProfile profile,
                            const torq::String& originationDate,
                            const torq::String& originationTime)
{
    if (numChannels <= 0 || numChannels > maxChannels || sampleRate <= 0 || bitsPerSample != 24)
        return false;
    if (profile == ExportProfile::dolbyAtmosV1_1 && sampleRate != 48000 && sampleRate != 96000)
        return false;

    target.getParentDirectory().createDirectory();
    impl->out.open (target.getFullPathName().toStdString(), std::ios::binary | std::ios::trunc);
    if (! impl->out)
        return false;

    impl->numChannels = numChannels;
    impl->sampleRate = sampleRate;
    impl->bitsPerSample = bitsPerSample;
    impl->forceRf64 = forceRf64;
    impl->profile = profile;
    // DOLBY-005: Dolby mode NEVER uses BW64; ITU mode uses BW64 when promoted to 64-bit
    impl->useBw64 = (profile == ExportProfile::ituBs2076_3) ? true : false;
    (void) useBw64;
    impl->dataBytesWritten = 0;
    framesWritten = 0;
    promoted64 = false;

    // 1. RIFF header (12 bytes)
    uint8_t riff[12];
    std::memcpy (riff, "RIFF", 4);
    writeLE32 (riff + 4, 0);
    std::memcpy (riff + 8, "WAVE", 4);
    impl->out.write (reinterpret_cast<const char*> (riff), 12);

    // 2. 36-byte JUNK placeholder (28-byte payload, <= 64 bytes per DOLBY-005; promotable in-place to 0-entry ds64)
    uint8_t junk[36] {};
    std::memcpy (junk, "JUNK", 4);
    writeLE32 (junk + 4, 28);
    impl->out.write (reinterpret_cast<const char*> (junk), 36);

    // 3. Canonical 16-byte WAVE_FORMAT_PCM fmt chunk (BW64-006, BW64-007, DOLBY-004)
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

    // 4. 602-byte EBU Tech 3285 v2 bext chunk (loudness patched in finalize)
    auto bext = buildBextChunk (description, "Torqwave", timeReference, originationDate, originationTime);
    uint8_t bextHdr[8];
    std::memcpy (bextHdr, "bext", 4);
    writeLE32 (bextHdr + 4, (uint32_t) bext.size());
    impl->out.write (reinterpret_cast<const char*> (bextHdr), 8);
    impl->bextPayloadOffset = (uint64_t) impl->out.tellp();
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
    finalMeta.profile = impl->profile;

    const std::string axmlUtf8 = buildAxml (finalMeta, chnaEntries).toStdString();

    // DOLBY-006: enforce chnaEntries.size() == numChannels with unique 1..numChannels
    if ((int) chnaEntries.size() != impl->numChannels)
    {
        impl->out.close();
        impl->isOpen = false;
        if (errorOut) *errorOut = "ADM BWF chna entry count does not match PCM channel count.";
        return false;
    }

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

    // BW64-012: patch EBU Tech 3285 v2 loudness fields into bext payload [412..421]
    {
        uint8_t loud[10];
        const int16_t lv  = finalMeta.hasLoudness ? encodeBextLoudness (finalMeta.integratedLoudness, -99.99, 99.99) : (int16_t) 0x7fff;
        const int16_t lra = encodeBextLoudness (finalMeta.loudnessRange, 0.0, 99.99);
        const int16_t tp  = encodeBextLoudness (finalMeta.maxTruePeak, -99.99, 99.99);
        const int16_t mm  = encodeBextLoudness (finalMeta.maxMomentaryLoudness, -99.99, 99.99);
        const int16_t ms  = encodeBextLoudness (finalMeta.maxShortTermLoudness, -99.99, 99.99);
        writeLE16 (loud + 0, (uint16_t) lv);
        writeLE16 (loud + 2, (uint16_t) lra);
        writeLE16 (loud + 4, (uint16_t) tp);
        writeLE16 (loud + 6, (uint16_t) mm);
        writeLE16 (loud + 8, (uint16_t) ms);
        impl->out.seekp ((std::streamoff) (impl->bextPayloadOffset + 412ull));
        impl->out.write (reinterpret_cast<const char*> (loud), 10);
    }

    // BW64-001 / DOLBY-005: promote at >= 0xffffffffull (never let useBw64 alone force 64-bit below 4 GiB)
    const bool need64 = impl->forceRf64 || riffSize >= 0xffffffffull || impl->dataBytesWritten >= 0xffffffffull;
    promoted64 = need64;

    if (need64)
    {
        // Promote RIFF -> RF64 (Dolby) or BW64 (ITU) and overwrite 36-byte JUNK placeholder with 36-byte ds64
        uint8_t top[12];
        std::memcpy (top, impl->useBw64 ? "BW64" : "RF64", 4);
        writeLE32 (top + 4, 0xffffffffu);
        std::memcpy (top + 8, "WAVE", 4);
        impl->out.seekp (0);
        impl->out.write (reinterpret_cast<const char*> (top), 12);

        // BW64-015 & DOLBY-005: 28-byte payload (36 bytes total <= 64 B), tableLength=0, dummy/sampleCount=0
        uint8_t ds64[36] {};
        std::memcpy (ds64, "ds64", 4);
        writeLE32 (ds64 + 4, 28);
        writeLE64 (ds64 + 8, riffSize);
        writeLE64 (ds64 + 16, impl->dataBytesWritten);
        writeLE64 (ds64 + 24, 0ull); // dummyLow/High = 0 for BW64 and PCM RF64 without <fact>
        writeLE32 (ds64 + 32, 0u);   // tableLength = 0 (no spurious axml entry)
        impl->out.write (reinterpret_cast<const char*> (ds64), 36);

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
    res.loudnessLayout   = "5.1 (ITU-R BS.2051 System B)";
    res.loudnessRenderer = "Torqwave SpatialRenderer (ITU-R BS.1770-5)";

    if (range.isEmpty())
    {
        res.error = "Nothing to export: session range is empty.";
        return res;
    }

    const bool isDolby = (options.profile == ExportProfile::dolbyAtmosV1_1);
    const double sessionRate = torq::jmax (8000.0, state.sampleRate);
    const int outRate = (options.targetSampleRate == 96000) ? 96000 : 48000;
    const bool needResample = ! torq::exactlyEqual (sessionRate, (double) outRate);

    // Partition active audible tracks into Bed tracks vs Discrete 3D Object tracks
    std::vector<const SessionTrack*> bedTracks;
    std::vector<const SessionTrack*> objTracks;

    for (const auto& t : state.tracks)
    {
        if (t.isMaster || t.isControl() || t.isBus || t.isPattern || t.deviceOutput >= 0)
            continue;
        if (state.isMuted (t))
            continue;
        if (state.anySolo() && ! state.isSoloed (t) && ! state.isSoloSafe (t))
            continue;

        if (t.spatialRole == SpatialRole::object && t.outputBusId == 0)
            objTracks.push_back (&t);
        else
            bedTracks.push_back (&t);
    }

    // Build Metadata object layout and enforce Dolby / ADM count limits (DOLBY-003)
    Metadata meta;
    meta.programmeName = options.programmeName.isNotEmpty() ? options.programmeName : "Torqwave Spatial Mix";
    meta.sampleRate = outRate;
    meta.bitsPerSample = 24;
    meta.timeReference = options.timeReferenceSamples;
    meta.hasBed712 = options.includeBed712;
    meta.profile = options.profile;
    meta.originationDate = options.originationDate;
    meta.originationTime = options.originationTime;
    meta.loudnessLayoutName = res.loudnessLayout;
    meta.loudnessRendererName = res.loudnessRenderer;

    int nextChannel = meta.hasBed712 ? bedChannels : 0;
    int dynamicObjectCount = 0; // counts each mono object (stereo = 2 in Dolby mode)
    for (const auto* t : objTracks)
    {
        const bool stereoObj = t->spatialObjectStereo;
        const int needed = stereoObj ? 2 : 1;
        const int addedObjects = isDolby ? needed : 1;

        if (nextChannel + needed > maxChannels)
        {
            res.error = "Session exceeds 128-channel ADM BWF limit (7.1.2 bed + 118 object channels). Switch excess tracks to Bed mode.";
            return res;
        }
        if (dynamicObjectCount + addedObjects > maxObjectChannels)
        {
            res.error = "Session exceeds 118 dynamic Objects limit (DOLBY-003). Switch excess tracks to Bed mode.";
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
        dynamicObjectCount += addedObjects;
        meta.objects.push_back (std::move (d));
    }

    const int bedElementCount = meta.hasBed712 ? 1 : 0;
    const int totalElements = bedElementCount + dynamicObjectCount;
    if (nextChannel <= 0 || totalElements < 1)
    {
        res.error = "Cannot export ADM BWF with 0 channels / 0 elements (enable 7.1.2 bed or add at least one 3D object).";
        return res;
    }
    if (totalElements > maxElements)
    {
        res.error = "Session exceeds 123 combined elements limit (beds + objects).";
        return res;
    }

    const int totalChannels = nextChannel;
    res.numChannels = totalChannels;
    res.numObjectTracks = (int) meta.objects.size();
    res.sampleRate = outRate;

    // Prepare isolated Bed-only state
    SessionState bedState = state;
    bedState.spatial = true;
    bedState.spatialMonitor = SpatialMonitorMode::spatial712;
    for (auto& t : bedState.tracks)
        if (t.spatialRole == SpatialRole::object && t.outputBusId == 0 && ! t.isBus && ! t.isControl() && ! t.isPattern)
            t.mute = true;

    StreamingWriter writer;
    if (! writer.open (target, totalChannels, outRate, 24, options.timeReferenceSamples,
                       meta.programmeName, options.forceRf64, options.useBw64Header,
                       options.profile, options.originationDate, options.originationTime))
    {
        res.error = "Could not open ADM BWF target for writing: " + target.getFullPathName();
        return res;
    }

    constexpr int blockFrames = 2048;
    const torq::int64 totalSessionFrames = range.getLength();

    // Prepare isolated per-object states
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
            if (tr.isMaster || tr.isControl() || tr.isPattern)
                continue;
            const bool keep = (tr.id == ot->id);
            tr.mute = ! keep;
            tr.solo = false;
            if (keep)
                tr.pan = 0.0f;
        }
        objStates.push_back (std::move (s));
    }

    // LOUD-006 / DOLBY-019: measure Atmos Music QC on a 5.1 (ITU-R BS.2051 System B) re-render
    // using exact BS.1770-5 Table 1/2 K-weighting, strict 400 ms / 75% gating (discard incomplete trailing blocks),
    // and BS.1770-5 Annex 2 4x oversampled true peak (dBTP).
    constexpr int lCh = Surround::fiveOneChannels; // 6 channels: L, R, C, LFE, Ls, Rs
    SpatialRenderer::Engine loudnessRenderer;
    loudnessRenderer.prepare ((double) outRate, blockFrames * 4);

    const int stepLen = (int) std::llround ((double) outRate * 0.1); // 100 ms hop (4 steps = 400 ms block)
    std::vector<double> stepPowers;
    double curStepEnergy = 0.0;
    int curStepCount = 0;
    double maxTruePeakLin = 0.0;

    std::array<std::pair<Bs1770KFilter, Bs1770KFilter>, lCh> kFilters;
    std::array<Bs1770TruePeak4x, lCh> tpDetectors;
    for (int c = 0; c < lCh; ++c)
        kFilters[(size_t) c] = makeBs1770KFilters ((double) outRate);

    // Stateful streaming resampler across all output channels (zero boundary clicks, exact frame count)
    std::unique_ptr<StreamingResampler> resampler;
    if (needResample)
        resampler = std::make_unique<StreamingResampler> (totalChannels, sessionRate, (double) outRate);

    SessionMixer::Buffers bedBuffers;
    bedBuffers.reserve (blockFrames);
    bedBuffers.surroundChannel = 2;
    bedBuffers.interfaceChannel = -1;

    std::vector<SessionMixer::Buffers> objBuffers (objTracks.size());
    for (auto& b : objBuffers)
    {
        b.reserve (blockFrames);
        b.surroundChannel = -1;
        b.interfaceChannel = -1;
    }

    if (inserts != nullptr)
        SessionMixer::prime (bedState, range.getStart(), bedBuffers, *inserts);

    torq::AudioBuffer<float> bedChunk;
    torq::AudioBuffer<float> rawBlock;
    torq::AudioBuffer<float> outBlock;
    torq::AudioBuffer<float> rig51 (lCh, blockFrames * 4);

    uint64_t writtenOutFrames = 0;

    auto processOutBlock = [&] (const torq::AudioBuffer<float>& blk, int writeFrames) -> bool
    {
        if (writeFrames <= 0)
            return true;

        if (! writer.writeBlock (blk.getArrayOfReadPointers(), writeFrames))
            return false;

        // Render composite 5.1 (ITU-R BS.2051 System B) for BS.1770-5 loudness & 4x true-peak check
        if (rig51.getNumSamples() < writeFrames)
        {
            rig51.setSize (lCh, writeFrames, false, true, true);
            loudnessRenderer.prepare ((double) outRate, writeFrames);
        }
        rig51.clear();
        loudnessRenderer.beginBlock (writeFrames);
        if (meta.hasBed712)
            loudnessRenderer.addBed712 (blk.getArrayOfReadPointers(), writeFrames, meta.bedBinauralMode);

        // Map output frame window back to session frame positions for object pan evaluation
        const double scaleToSess = sessionRate / (double) outRate;
        const torq::int64 sStart = range.getStart() + (torq::int64) std::llround ((double) writtenOutFrames * scaleToSess);
        const torq::int64 sEnd   = range.getStart() + (torq::int64) std::llround ((double) (writtenOutFrames + (uint64_t) writeFrames) * scaleToSess);

        for (size_t oi = 0; oi < objTracks.size(); ++oi)
        {
            const auto& d = meta.objects[oi];
            const auto pStart = objTracks[oi]->surroundPanAt (sStart);
            const auto pEnd   = objTracks[oi]->surroundPanAt (sEnd);
            const float* pL = blk.getReadPointer (d.firstChannelIndex);
            const float* pR = d.isStereoPair ? blk.getReadPointer (d.firstChannelIndex + 1) : nullptr;
            loudnessRenderer.addObject (pL, pR, d.isStereoPair, pStart, pEnd,
                                        SpatialMonitorMode::surround51, d.binauralMode, writeFrames, objTracks[oi]->id);
        }
        loudnessRenderer.finishBlock (rig51, SpatialMonitorMode::surround51, writeFrames, nullptr);

        // Stream BS.1770-5 K-weighted 5.1 energy (G_L=G_R=G_C=1.0, G_LFE=0.0, G_Ls=G_Rs=1.41) & 4x true peak
        for (int i = 0; i < writeFrames; ++i)
        {
            double frameEnergy = 0.0;
            for (int c = 0; c < lCh; ++c)
            {
                const double s = (double) rig51.getSample (c, i);
                maxTruePeakLin = torq::jmax (maxTruePeakLin, tpDetectors[(size_t) c].tick (s));
                if (c == 3) continue; // LFE excluded from BS.1770-5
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

        writtenOutFrames += (uint64_t) writeFrames;
        return true;
    };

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

        // Assemble session-rate block across all channels
        rawBlock.setSize (totalChannels, thisSessFrames, false, true, true);
        if (meta.hasBed712)
        {
            for (int ch = 0; ch < bedChannels; ++ch)
                rawBlock.copyFrom (ch, 0, bedChunk, ch, 0, thisSessFrames);
        }

        for (size_t oi = 0; oi < objTracks.size(); ++oi)
        {
            const auto& d = meta.objects[oi];
            if (d.isStereoPair)
            {
                rawBlock.copyFrom (d.firstChannelIndex,     0, objChunks[oi], 0, 0, thisSessFrames);
                rawBlock.copyFrom (d.firstChannelIndex + 1, 0, objChunks[oi], 1, 0, thisSessFrames);
            }
            else
            {
                float* dst = rawBlock.getWritePointer (d.firstChannelIndex);
                const float* l = objChunks[oi].getReadPointer (0);
                const float* r = objChunks[oi].getReadPointer (1);
                for (int i = 0; i < thisSessFrames; ++i)
                    dst[i] = 0.5f * (l[i] + r[i]);
            }
        }

        if (needResample)
        {
            resampler->push (rawBlock, thisSessFrames, outBlock);
            if (! processOutBlock (outBlock, outBlock.getNumSamples()))
            {
                res.error = "Failed writing PCM block to ADM BWF file.";
                return res;
            }
        }
        else
        {
            if (! processOutBlock (rawBlock, thisSessFrames))
            {
                res.error = "Failed writing PCM block to ADM BWF file.";
                return res;
            }
        }

        done += thisSessFrames;
    }

    // Flush stateful resampler tail so total output frames are exact and click-free
    if (needResample)
    {
        resampler->flush (outBlock);
        if (! processOutBlock (outBlock, outBlock.getNumSamples()))
        {
            res.error = "Failed writing final resampled PCM block to ADM BWF file.";
            return res;
        }
    }

    // Flush 12 zero samples through each 4x true-peak detector to capture trailing inter-sample peaks
    for (int c = 0; c < lCh; ++c)
        for (int k = 0; k < 12; ++k)
            maxTruePeakLin = torq::jmax (maxTruePeakLin, tpDetectors[(size_t) c].tick (0.0));

    // LOUD-002: strict ITU-R BS.1770-5 gated integrated loudness
    // (400 ms blocks = 4 x 100 ms complete steps; discard incomplete trailing samples!)
    double integratedLufs = -HUGE_VAL;
    if (stepPowers.size() >= 4)
    {
        std::vector<double> blocks;
        blocks.reserve (stepPowers.size() - 3);
        for (size_t i = 0; i + 4 <= stepPowers.size(); ++i)
            blocks.push_back (0.25 * (stepPowers[i] + stepPowers[i + 1] + stepPowers[i + 2] + stepPowers[i + 3]));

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

    const double maxTpDb = maxTruePeakLin > 1.0e-7 ? 20.0 * std::log10 (maxTruePeakLin) : -140.0;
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
    auto report = validateFile (file, ValidationProfile::permissive);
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
    uint16_t blockAlign = 0;
    uint64_t bextTimeRef = 0;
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
        const uint64_t avail = fileSize - pos;
        if (ckLen > avail) ckLen = avail;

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
            blockAlign = readLE16 (b + 12);
            bitsPerSample = (int) readLE16 (b + 14);
        }
        else if (std::memcmp (id, "bext", 4) == 0 && ckLen >= 602 && ckLen <= 4u * 1024u * 1024u)
        {
            std::vector<uint8_t> b ((size_t) ckLen);
            in.read (reinterpret_cast<char*> (b.data()), (std::streamsize) ckLen);
            bextTimeRef = readLE64 (b.data() + 338);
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
        if (pad > avail) break;
        pos += pad;
    }

    if (numChannels <= 0 || numChannels > maxChannels || bitsPerSample != 24 || blockAlign == 0 || dataBytes == 0)
    {
        res.error = "Unsupported PCM layout in ADM BWF (expected 1..128 channels, 24-bit PCM).";
        return res;
    }

    const uint64_t bytesPerFrame = blockAlign;
    const uint64_t numFrames = dataBytes / bytesPerFrame;
    if (numFrames == 0 || numFrames > 144000000ull)
    {
        res.error = "ADM BWF frame count out of safe import bounds.";
        return res;
    }

    auto parsed = parseAxmlString (axmlStr, ValidationProfile::permissive);
    std::map<std::string, ParsedAxml::ParsedChannel> commonChannelCache;

    res.state = SessionState::newEmpty ((double) sampleRate);
    res.state.spatial = true;
    res.state.spatialMonitor = SpatialMonitorMode::binaural;
    res.metadata.programmeName = parsed.programmeName;
    res.metadata.sampleRate = sampleRate;
    res.metadata.bitsPerSample = bitsPerSample;
    res.metadata.numChannels = numChannels;
    res.metadata.numFrames = numFrames;
    res.metadata.timeReference = bextTimeRef;
    res.metadata.hasLoudness = parsed.hasLoudness || report.bextHasLoudness;
    res.metadata.integratedLoudness = parsed.hasLoudness ? parsed.integratedLoudness : report.bextIntegratedLoudness;
    res.metadata.maxTruePeak = parsed.hasLoudness ? parsed.maxTruePeak : report.bextMaxTruePeak;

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
        for (uint64_t f = 0; f < n; ++f)
        {
            const uint8_t* framePtr = raw.data() + (size_t) (f * bytesPerFrame);
            for (int ch = 0; ch < numChannels; ++ch)
            {
                const uint8_t* src = framePtr + (size_t) (ch * 3);
                int32_t v = (int32_t) src[0] | ((int32_t) src[1] << 8) | ((int32_t) ((int8_t) src[2]) << 16);
                chanBufs[(size_t) ch].setSample (0, (int) (readDone + f), (float) ((double) v / 8388608.0));
            }
        }
        readDone += n;
    }

    // Classify channels via chna -> axml (+ BS.2094-2 common definitions + BS.2076-2/3 PCM shortcut)
    std::vector<int> bedIdx;
    torq::String bedName { "7.1.2 Bed" };
    struct ObjImport
    {
        int chIdx = 0;
        torq::String name;
        std::string packId;
        std::string contentId;
        torq::String contentName;
        std::string objectId;
        BinauralMode bm = BinauralMode::mid;
        float objectGain = 1.0f;
        const ParsedAxml::ParsedChannel* chDef = nullptr;
    };
    std::vector<ObjImport> objImports;

    for (const auto& ce : chnaEntries)
    {
        const int idx = (int) ce.trackIndex - 1;
        if (idx < 0 || idx >= numChannels)
            continue;

        const std::string uidN  = normId (ce.trackUid);
        const std::string packN = normId (ce.packFormatRef);

        // ADM-016: if default programme selected active objects, skip objects from other programmes
        std::string aoId;
        const ParsedAxml::ParsedObject* aoPtr = nullptr;
        if (auto itU = parsed.uidToObjectId.find (uidN); itU != parsed.uidToObjectId.end())
        {
            aoId = itU->second;
            if (! parsed.activeObjectIds.empty() && parsed.activeObjectIds.find (aoId) == parsed.activeObjectIds.end())
                continue;
            if (auto itO = parsed.objects.find (aoId); itO != parsed.objects.end())
                aoPtr = &itO->second;
        }

        const std::string acId = resolveChnaChannelId (ce, parsed);
        const ParsedAxml::ParsedChannel* chDef = ! acId.empty()
            ? parsed.resolveChannel (acId, commonChannelCache)
            : nullptr;

        const bool isBed = (chDef != nullptr && chDef->typeLabel == "0001")
                        || (packN.size() >= 7 && packN.compare (0, 7, "ap_0001") == 0)
                        || (acId.size() >= 7 && acId.compare (0, 7, "ac_0001") == 0);

        if (isBed)
        {
            bedIdx.push_back (idx);
            if (aoPtr != nullptr && aoPtr->name.isNotEmpty())
                bedName = aoPtr->name;
        }
        else
        {
            ObjImport oi;
            oi.chIdx = idx;
            oi.objectId = aoId;
            if (aoPtr != nullptr)
            {
                oi.name = aoPtr->name;
                oi.bm = aoPtr->binaural;
                oi.objectGain = aoPtr->gain;
                if (auto itC = parsed.objectToContentId.find (aoId); itC != parsed.objectToContentId.end())
                {
                    oi.contentId = itC->second;
                    if (auto itContent = parsed.contents.find (oi.contentId); itContent != parsed.contents.end())
                        oi.contentName = itContent->second.name;
                }
            }
            if (oi.name.isEmpty())
                oi.name = (chDef != nullptr && chDef->name.isNotEmpty()) ? chDef->name : ("Object " + torq::String (idx + 1));
            oi.packId = packN;
            oi.chDef = chDef;
            objImports.push_back (std::move (oi));
        }
    }

    // Create bed track(s)
    if (bedIdx.size() >= 2)
    {
        auto& bedTrack = res.state.addTrack();
        bedTrack.name = bedName;
        bedTrack.spatialRole = SpatialRole::bed;
        const int takeCh = (bedIdx.size() >= 8) ? 8 : (bedIdx.size() >= 6) ? 6 : 2;
        bedTrack.sevenOne = (takeCh == 8);
        bedTrack.fiveOne  = (takeCh == 6);

        torq::AudioBuffer<float> bedBuf (takeCh, (int) numFrames);
        for (int c = 0; c < takeCh; ++c)
            bedBuf.copyFrom (c, 0, chanBufs[(size_t) bedIdx[(size_t) c]], 0, 0, (int) numFrames);

        auto snap = AudioEdits::fromBuffer (std::move (bedBuf));
        SessionEdits::addClip (res.state, (int) res.state.tracks.size() - 1, file, snap, 0);

        // If 7.1.2 has height pair (Lts/Rts at bedIdx[8..9]), import as overhead stereo bed track
        if (bedIdx.size() >= 10)
        {
            auto& topTrack = res.state.addTrack();
            topTrack.name = "Bed Heights (Lts/Rts)";
            topTrack.spatialRole = SpatialRole::bed;
            topTrack.surroundPan = { 0.0f, 0.0f, 1.0f, SurroundPan::lfeOff, 1.0f, 0.0f };
            torq::AudioBuffer<float> topBuf (2, (int) numFrames);
            topBuf.copyFrom (0, 0, chanBufs[(size_t) bedIdx[8]], 0, 0, (int) numFrames);
            topBuf.copyFrom (1, 0, chanBufs[(size_t) bedIdx[9]], 0, 0, (int) numFrames);
            auto topSnap = AudioEdits::fromBuffer (std::move (topBuf));
            SessionEdits::addClip (res.state, (int) res.state.tracks.size() - 1, file, topSnap, 0);
        }
    }

    // Helper: detect if two consecutive Dolby single-channel Objects are a stereo pair grouped under 1 audioContent
    auto isDolbyStereoContentPair = [&] (const ObjImport& a, const ObjImport& b) -> bool
    {
        if (a.contentId.empty() || a.contentId != b.contentId)
            return false;
        auto itC = parsed.contents.find (a.contentId);
        if (itC == parsed.contents.end() || itC->second.objectRefs.size() != 2)
            return false;
        const bool lrSpace = a.name.endsWith (" L") && b.name.endsWith (" R")
                          && a.name.dropLastCharacters (2) == b.name.dropLastCharacters (2);
        const bool lrUnder = a.name.endsWith ("_L") && b.name.endsWith ("_R")
                          && a.name.dropLastCharacters (2) == b.name.dropLastCharacters (2);
        return lrSpace || lrUnder;
    };

    // Create discrete 3D Object tracks
    size_t oi = 0;
    while (oi < objImports.size())
    {
        const bool sharedPackPair = (oi + 1 < objImports.size() && ! objImports[oi].packId.empty()
                                     && objImports[oi].packId == objImports[oi + 1].packId);
        const bool dolbyContentPair = (! sharedPackPair && oi + 1 < objImports.size()
                                       && isDolbyStereoContentPair (objImports[oi], objImports[oi + 1]));
        const bool pair = sharedPackPair || dolbyContentPair;
        const auto& a = objImports[oi];

        auto& tr = res.state.addTrack();
        if (dolbyContentPair)
            tr.name = a.contentName.isNotEmpty() ? a.contentName : a.name.dropLastCharacters (2);
        else
            tr.name = a.name;

        tr.spatialRole = SpatialRole::object;
        tr.binauralMode = a.bm;
        tr.spatialObjectStereo = pair;

        // ADM-009: combine audioObject gain * block gain
        float combinedGain = a.objectGain;
        if (a.chDef != nullptr && ! a.chDef->blocks.empty())
            combinedGain *= a.chDef->blocks[0].gain;
        if (std::abs (combinedGain - 1.0f) > 1.0e-4f)
            tr.gainDb = combinedGain > 1.0e-5f ? (float) (20.0 * std::log10 ((double) combinedGain)) : -96.0f;

        torq::AudioBuffer<float> buf (pair ? 2 : 1, (int) numFrames);
        buf.copyFrom (0, 0, chanBufs[(size_t) a.chIdx], 0, 0, (int) numFrames);
        if (pair)
            buf.copyFrom (1, 0, chanBufs[(size_t) objImports[oi + 1].chIdx], 0, 0, (int) numFrames);

        auto snap = AudioEdits::fromBuffer (std::move (buf));
        SessionEdits::addClip (res.state, (int) res.state.tracks.size() - 1, file, snap, 0);

        // Reconstruct static pan and/or time-varying X/Y/Z/size automation envelopes (ADM-011, DOLBY-013)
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
                auto pushPt = [&] (torq::int64 frame, const SurroundPan& p)
                {
                    if (! ex.points.empty() && ex.points.back().frame >= frame)
                        frame = ex.points.back().frame + 1;
                    ex.points.push_back ({ frame, p.x });
                    ey.points.push_back ({ frame, p.y });
                    ez.points.push_back ({ frame, p.z });
                    es.points.push_back ({ frame, p.size });
                };

                SurroundPan prevPan = midpointAt (0);
                pushPt ((torq::int64) std::llround (blocksA[0].rtimeSec * (double) sampleRate), prevPan);

                for (size_t b = 1; b < blocksA.size(); ++b)
                {
                    const auto& kb = blocksA[b];
                    const auto& kp = blocksA[b - 1];
                    const auto pan = midpointAt (b);
                    const double dt = kb.rtimeSec - kp.rtimeSec;
                    const auto startFrame = (torq::int64) std::llround (kb.rtimeSec * (double) sampleRate);

                    if (kb.hasJumpPosition && kb.jumpPosition != 0)
                    {
                        // DOLBY-013: blocks < 30 ms apart connect linearly; >= 30 ms apart hold then short-ramp/step
                        if (dt < 0.030)
                        {
                            pushPt (startFrame, pan);
                        }
                        else
                        {
                            const double interpSec = torq::jlimit (0.0, torq::jmax (0.0, kb.durationSec), kb.interpolationLengthSec);
                            const auto rampFrames = torq::jmax<torq::int64> (1, (torq::int64) std::llround (interpSec * (double) sampleRate));
                            if (startFrame > ex.points.back().frame)
                                pushPt (startFrame, prevPan);
                            pushPt (startFrame + rampFrames, pan);
                        }
                    }
                    else if (kb.hasJumpPosition && kb.jumpPosition == 0 && kb.hasDuration && kb.durationSec > 0.0)
                    {
                        // ADM-011: jumpPosition=0 interpolates linearly across the entire block duration
                        const auto endFrame = (torq::int64) std::llround ((kb.rtimeSec + kb.durationSec) * (double) sampleRate);
                        pushPt (endFrame, pan);
                    }
                    else
                    {
                        pushPt (startFrame, pan);
                    }
                    prevPan = pan;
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
