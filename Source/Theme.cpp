#include "Theme.h"

#include <algorithm>
#include <cmath>
#include <filesystem>

namespace Theme
{
namespace
{
    torq::Colour c (torq::uint32 argb)    { return torq::Colour (argb); }

    double relativeLuminance (torq::Colour col)
    {
        const auto channel = [] (torq::uint8 v)
        {
            const auto s = v / 255.0;
            return s <= 0.04045 ? s / 12.92 : std::pow ((s + 0.055) / 1.055, 2.4);
        };

        return 0.2126 * channel (col.getRed()) + 0.7152 * channel (col.getGreen()) + 0.0722 * channel (col.getBlue());
    }

    struct TokenMeta
    {
        const char* key;
        const char* label;
        const char* group;
    };

    constexpr TokenMeta kTokenMeta[static_cast<size_t> (Token::count)] {
        { "inset",         "Inset Well",      "Surfaces" },
        { "base",          "Window Base",     "Surfaces" },
        { "surface",       "Panel Surface",   "Surfaces" },
        { "raised",        "Raised Control",  "Surfaces" },
        { "hover",         "Hover Surface",   "Surfaces" },
        { "line",          "Border Line",     "Surfaces" },
        { "lineStrong",    "Strong Border",   "Surfaces" },

        { "textStrong",    "Strong Text",     "Text" },
        { "text",          "Body Text",       "Text" },
        { "dimText",       "Secondary Text",  "Text" },
        { "faintText",     "Disabled Text",   "Text" },

        { "accent",        "Primary Accent",  "Accent" },
        { "accentLight",   "Accent Text",     "Accent" },
        { "accentDeep",    "Active Fill",     "Accent" },
        { "selection",     "Selection Tint",  "Accent" },

        { "good",          "Good / Play",     "States" },
        { "warn",          "Warning",         "States" },
        { "danger",        "Danger / Rec",    "States" },
        { "cursor",        "Edit Cursor",     "States" },

        { "meterLow",      "Meter Low",       "Meters" },
        { "meterMid",      "Meter Mid",       "Meters" },
        { "meterHigh",     "Meter High",      "Meters" },
        { "clipOff",       "Clip Well",       "Meters" },

        { "canvas",        "Audio Canvas",    "Audio Canvas" },
        { "lane",          "Track Lane",      "Audio Canvas" },
        { "laneAlternate", "Alt Track Lane",  "Audio Canvas" },
        { "waveform",      "Waveform",        "Audio Canvas" },
        { "overlay",       "Grid Overlay",    "Audio Canvas" }
    };

    torq::String sanitizeSlug (const torq::String& raw)
    {
        torq::String out;
        bool lastDash = false;
        const auto trimmed = raw.trim();
        for (int i = 0; i < trimmed.length() && out.length() < 48; ++i)
        {
            const auto ch = trimmed[i];
            if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9'))
            {
                out << torq::String::charToString (ch).toLowerCase();
                lastDash = false;
            }
            else if ((ch == ' ' || ch == '-' || ch == '_') && out.isNotEmpty() && ! lastDash)
            {
                out << "-";
                lastDash = true;
            }
        }
        while (out.endsWithChar ('-'))
            out = out.dropLastCharacters (1);

        return out;
    }

    bool isSymlinkPath (const torq::File& file)
    {
        std::error_code ec;
        const auto st = std::filesystem::symlink_status (std::filesystem::path (file.getFullPathName().toStdString()), ec);
        return ! ec && std::filesystem::is_symlink (st);
    }

    torq::File resolveSafePaletteFile (const torq::File& folder, const torq::String& slug)
    {
        if (slug.isEmpty() || slug.contains ("..") || slug.containsChar ('/') || slug.containsChar ('\\'))
            return {};

        const auto legal = torq::File::createLegalFileName (slug);
        if (legal.isEmpty() || legal == "." || legal == "..")
            return {};

        const auto file = folder.getChildFile (legal + ".tqtheme");
        if (! file.isAChildOf (folder) || isSymlinkPath (file))
            return {};

        return file;
    }

    Palette dark()
    {
        // Console Precision dark palette: deep machined anodized bays unified with WaveSynth.
        Palette p;
        p.name = "Dark";
        p.inset = c (0xff080a0e); p.base = c (0xff0b0e12); p.surface = c (0xff12161d); p.raised = c (0xff1a2029);
        p.hover = c (0xff242c38); p.line = c (0xff232a35); p.lineStrong = c (0xff424e60);
        p.textStrong = c (0xffffffff); p.text = c (0xffd8dfe8); p.dimText = c (0xff8c97a8); p.faintText = c (0xff6b7585);
        p.good = c (0xff2dd487); p.warn = c (0xfff0c43e); p.danger = c (0xfff43f5e); p.cursor = c (0xffffd34d);
        p.meterLow = c (0xff2dd487); p.meterMid = c (0xfff0c43e); p.meterHigh = c (0xffff7a33); p.clipOff = c (0xff3a2020);
        p.canvas = c (0xff0e1218); p.lane = c (0xff131820); p.laneAlternate = c (0xff171d27);
        p.waveform = c (0xff3ed4b0); p.overlay = c (0xffffffff);
        return p;
    }

    Palette darker()
    {
        auto p = dark();
        p.name = "Darker";
        p.inset = c (0xff000000); p.base = c (0xff08090b); p.surface = c (0xff0d0f11); p.raised = c (0xff15171a);
        p.hover = c (0xff1e2124); p.line = c (0xff23272c); p.lineStrong = c (0xff3b4149);
        p.clipOff = c (0xff2e1818);
        p.canvas = c (0xff0a0b0d); p.lane = c (0xff0e1013); p.laneAlternate = c (0xff121418);
        p.waveform = c (0xff45b896);
        return p;
    }

    Palette light()
    {
        Palette p;
        p.name = "Light";
        p.light = true;
        p.inset = c (0xffffffff); p.base = c (0xffeceef1); p.surface = c (0xfff6f7f9); p.raised = c (0xffe2e5e9);
        p.hover = c (0xffd6dade); p.line = c (0xffc9ced4); p.lineStrong = c (0xff9aa2ab);
        p.textStrong = c (0xff0b0d10); p.text = c (0xff1f2328); p.dimText = c (0xff525b65); p.faintText = c (0xff7d868f);
        p.good = c (0xff1a7f4b); p.warn = c (0xff9a6700); p.danger = c (0xffc9262b); p.cursor = c (0xffb35a00);
        p.meterLow = c (0xff2e9e5b); p.meterMid = c (0xffd4a72c); p.meterHigh = c (0xffe07a40); p.clipOff = c (0xfff2d4d4);
        p.canvas = c (0xfff9fafb); p.lane = c (0xfff3f4f6); p.laneAlternate = c (0xffeceff2);
        p.waveform = c (0xff1b8a6b); p.overlay = c (0xff000000);
        return p;
    }

    /** A cool blue-grey dark theme: the window a slate, the audio on a shade darker. */
    Palette slate()
    {
        auto p = dark();
        p.name = "Slate";
        p.inset = c (0xff1b1f26); p.base = c (0xff262b33); p.surface = c (0xff2c323b); p.raised = c (0xff353c46);
        p.hover = c (0xff414955); p.line = c (0xff48515c); p.lineStrong = c (0xff6a7482);
        p.textStrong = c (0xffffffff); p.text = c (0xffe4e9ef); p.dimText = c (0xffa3adb9); p.faintText = c (0xff7f8a97);
        p.danger = c (0xffef5b5f); p.clipOff = c (0xff4a2a2e);
        p.canvas = c (0xff222730); p.lane = c (0xff262b34); p.laneAlternate = c (0xff2a3039);
        p.waveform = c (0xff7fb9e8);
        return p;
    }

    /** A neutral charcoal dark theme, warm greys with no tint, the waveform a soft green. */
    Palette charcoal()
    {
        auto p = dark();
        p.name = "Charcoal";
        p.inset = c (0xff171717); p.base = c (0xff232323); p.surface = c (0xff2a2a2a); p.raised = c (0xff343434);
        p.hover = c (0xff404040); p.line = c (0xff454545); p.lineStrong = c (0xff666666);
        p.textStrong = c (0xffffffff); p.text = c (0xffe6e4e0); p.dimText = c (0xffa9a59e); p.faintText = c (0xff827e77);
        p.danger = c (0xffef5b5f); p.clipOff = c (0xff472626);
        p.canvas = c (0xff1e1e1e); p.lane = c (0xff222222); p.laneAlternate = c (0xff262626);
        p.waveform = c (0xff8fcf6a);
        return p;
    }

    /** A mid-grey studio theme, lighter than Charcoal: grey panels and buttons over darker lanes,
        the waveform silver, as many recording programs look. Goes well with the Violet accent. */
    Palette studio()
    {
        auto p = dark();
        p.name = "Studio";
        p.inset = c (0xff1c1c1c); p.base = c (0xff2d2d2d); p.surface = c (0xff353535); p.raised = c (0xff424242);
        p.hover = c (0xff4a4a4a); p.line = c (0xff4c4c4c); p.lineStrong = c (0xff757575);
        p.textStrong = c (0xffffffff); p.text = c (0xfff2f2f2); p.dimText = c (0xffb4b4b4); p.faintText = c (0xff8c8c8c);
        p.danger = c (0xffef5b5f); p.clipOff = c (0xff4a2a2a);
        p.canvas = c (0xff262626); p.lane = c (0xff2b2b2b); p.laneAlternate = c (0xff303030);
        p.waveform = c (0xffc9c9c9);
        return p;
    }

    /** A deep navy dark theme, the waveform sky blue. */
    Palette midnight()
    {
        auto p = dark();
        p.name = "Midnight";
        p.inset = c (0xff080c16); p.base = c (0xff0f1626); p.surface = c (0xff141c2e); p.raised = c (0xff1b2538);
        p.hover = c (0xff243049); p.line = c (0xff2a3650); p.lineStrong = c (0xff465677);
        p.textStrong = c (0xffffffff); p.text = c (0xffdbe3f0); p.dimText = c (0xff93a1b8); p.faintText = c (0xff6f7d94);
        p.danger = c (0xffef5b5f); p.clipOff = c (0xff3a2030);
        p.canvas = c (0xff0c1220); p.lane = c (0xff101828); p.laneAlternate = c (0xff141d30);
        p.waveform = c (0xff5fb3ff);
        return p;
    }

    /** A warm off-white light theme, like paper, the waveform a deep green. */
    Palette paper()
    {
        auto p = light();
        p.name = "Paper";
        p.inset = c (0xfffffdf8); p.base = c (0xffefeae0); p.surface = c (0xfff8f5ee); p.raised = c (0xffe5dfd2);
        p.hover = c (0xffd9d2c2); p.line = c (0xffcdc5b4); p.lineStrong = c (0xff9c9381);
        p.textStrong = c (0xff1f1b17); p.text = c (0xff2e2822); p.dimText = c (0xff5c5347); p.faintText = c (0xff7f7668);
        p.clipOff = c (0xffefd3cc);
        p.canvas = c (0xfffbf9f4); p.lane = c (0xfff5f2eb); p.laneAlternate = c (0xffefebe2);
        p.waveform = c (0xff2a7a4f);
        return p;
    }

    /** A cool light grey-blue theme, like fog, the waveform a deep blue. */
    Palette fog()
    {
        auto p = light();
        p.name = "Fog";
        p.inset = c (0xffffffff); p.base = c (0xffe3e7ed); p.surface = c (0xffeff2f6); p.raised = c (0xffd7dde5);
        p.hover = c (0xffc9d1db); p.line = c (0xffb9c2cd); p.lineStrong = c (0xff8792a0);
        p.textStrong = c (0xff121820); p.text = c (0xff1e2630); p.dimText = c (0xff4f5a68); p.faintText = c (0xff75808e);
        p.clipOff = c (0xffefd0d4);
        p.canvas = c (0xfff4f6f9); p.lane = c (0xffeef1f5); p.laneAlternate = c (0xffe7ebf0);
        p.waveform = c (0xff1f66b8);
        return p;
    }

    Palette highContrast()
    {
        Palette p;
        p.name = "High Contrast";
        p.inset = c (0xff000000); p.base = c (0xff000000); p.surface = c (0xff0a0a0a); p.raised = c (0xff1a1a1a);
        p.hover = c (0xff2e2e2e); p.line = c (0xff707070); p.lineStrong = c (0xffc0c0c0);
        p.textStrong = c (0xffffffff); p.text = c (0xffffffff); p.dimText = c (0xffd0d0d0); p.faintText = c (0xff9a9a9a);
        p.good = c (0xff5ee08f); p.warn = c (0xffffd84d); p.danger = c (0xffff5c5c); p.cursor = c (0xffffe14d);
        p.meterLow = c (0xff38c46e); p.meterMid = c (0xffffd84d); p.meterHigh = c (0xffff8f4d); p.clipOff = c (0xff401818);
        p.canvas = c (0xff000000); p.lane = c (0xff0a0a0a); p.laneAlternate = c (0xff141414);
        p.waveform = c (0xff5ef0c4); p.overlay = c (0xffffffff);
        return p;
    }

    // Each accent in three tones: for dark themes, light ones and high contrast (all 90 combos WCAG-verified).
    // "Blue" stays first as the fallback for unknown names.
    struct AccentTones { const char* name; torq::uint32 dark, light, high; };
    constexpr AccentTones accents[] { { "Blue",    0xff4a9fe0, 0xff0969da, 0xff5cb8ff },
                                      { "Teal",    0xff2fb8a6, 0xff0b7a6e, 0xff3fe0c8 },
                                      { "Orange",  0xffff5c1f, 0xffc9420c, 0xffff854d },
                                      { "Violet",  0xffa47ae8, 0xff7a46c9, 0xffc39bff },
                                      { "Emerald", 0xff2ec97f, 0xff147a4b, 0xff4ee89e },
                                      { "Amber",   0xffe8a838, 0xff945d00, 0xffffc44d },
                                      { "Crimson", 0xfff2576e, 0xffc21f3a, 0xffff758a },
                                      { "Rose",    0xffe86fa2, 0xffb32463, 0xffff8fc0 },
                                      { "Silver",  0xff9fb2c8, 0xff46586e, 0xffc8d6e6 } };

    // The waveform colours to choose from, in two tones: for dark themes (High Contrast too) and light ones.
    struct WaveformTones { const char* name; torq::uint32 dark, light; };
    constexpr WaveformTones waveforms[] { { "Green", 0xff6cc04a, 0xff3d7a1f },
                                          { "Blue",  0xff5aa8f0, 0xff1f66b8 },
                                          { "Amber", 0xffe8b33a, 0xff8a5a00 },
                                          { "Rose",  0xffec6f9a, 0xffb0285a },
                                          { "Grey",  0xffb8bec6, 0xff5b636c } };

    Palette inUse;
    CustomSpec specInUse;

    void setColours (const Palette& p)
    {
        inUse = p;
        inset = p.inset; base = p.base; surface = p.surface; raised = p.raised; hover = p.hover; line = p.line; lineStrong = p.lineStrong;
        textStrong = p.textStrong; text = p.text; dimText = p.dimText; faintText = p.faintText;
        accent = p.accent; accentLight = p.accentLight; accentDeep = p.accentDeep; selection = p.selection;
        good = p.good; warn = p.warn; danger = p.danger; cursor = p.cursor;
        meterLow = p.meterLow; meterMid = p.meterMid; meterHigh = p.meterHigh; clipOff = p.clipOff;
        canvas = p.canvas; lane = p.lane; laneAlternate = p.laneAlternate; waveform = p.waveform; overlay = p.overlay;
    }

    // Dark with blue until a theme is applied, so every colour has a value from the start.
    const bool started = [] { setColours (make ("Dark", "Blue")); return true; }();

    struct Follower
    {
        torq::Component::SafePointer<torq::Component> component;
        int colourId;
        const torq::Colour* colour;
    };

    std::vector<Follower>& followers()          { static std::vector<Follower> list; return list; }
    std::vector<LookAndFeel*>& looks()          { static std::vector<LookAndFeel*> list; return list; }
    std::vector<torq::Component::SafePointer<torq::Component>>& primaryButtons()
    {
        static std::vector<torq::Component::SafePointer<torq::Component>> list;
        return list;
    }
    std::vector<torq::Component::SafePointer<torq::Component>>& ghostButtons()
    {
        static std::vector<torq::Component::SafePointer<torq::Component>> list;
        return list;
    }
    std::vector<torq::Component::SafePointer<torq::Component>>& pillToggles()
    {
        static std::vector<torq::Component::SafePointer<torq::Component>> list;
        return list;
    }

    bool hasMarker (std::vector<torq::Component::SafePointer<torq::Component>>& list, const torq::Component& c)
    {
        for (const auto& p : list)
            if (p.getComponent() == &c)
                return true;

        return false;
    }

    void addMarker (std::vector<torq::Component::SafePointer<torq::Component>>& list, torq::Component& c)
    {
        list.erase (std::remove_if (list.begin(), list.end(), [] (const auto& p) { return p == nullptr; }), list.end());

        if (! hasMarker (list, c))
            list.emplace_back (&c);
    }

    torq::Path roundedRectPath (torq::Rectangle<float> r, float rad, bool tl, bool tr, bool bl, bool br)
    {
        const auto cr = torq::jmin (rad, r.getWidth() * 0.5f, r.getHeight() * 0.5f);
        const auto x0 = r.getX(), y0 = r.getY(), x1 = r.getRight(), y1 = r.getBottom();
        torq::Path p;
        p.startNewSubPath (x0 + (tl ? cr : 0.0f), y0);
        p.lineTo (x1 - (tr ? cr : 0.0f), y0);
        if (tr && cr > 0.0f) p.quadraticTo (x1, y0, x1, y0 + cr);
        p.lineTo (x1, y1 - (br ? cr : 0.0f));
        if (br && cr > 0.0f) p.quadraticTo (x1, y1, x1 - cr, y1);
        p.lineTo (x0 + (bl ? cr : 0.0f), y1);
        if (bl && cr > 0.0f) p.quadraticTo (x0, y1, x0, y1 - cr);
        p.lineTo (x0, y0 + (tl ? cr : 0.0f));
        if (tl && cr > 0.0f) p.quadraticTo (x0, y0, x0 + cr, y0);
        p.closeSubPath();
        return p;
    }
}

const char* tokenKey (Token t) noexcept
{
    const auto idx = static_cast<size_t> (t);
    return idx < static_cast<size_t> (Token::count) ? kTokenMeta[idx].key : "";
}

const char* tokenLabel (Token t) noexcept
{
    const auto idx = static_cast<size_t> (t);
    return idx < static_cast<size_t> (Token::count) ? kTokenMeta[idx].label : "";
}

const char* tokenGroup (Token t) noexcept
{
    const auto idx = static_cast<size_t> (t);
    return idx < static_cast<size_t> (Token::count) ? kTokenMeta[idx].group : "";
}

std::optional<Token> tokenFromKey (const torq::String& key) noexcept
{
    for (int i = 0; i < tokenCount; ++i)
        if (key == kTokenMeta[static_cast<size_t> (i)].key)
            return static_cast<Token> (i);

    return std::nullopt;
}

torq::Colour getToken (const Palette& p, Token t) noexcept
{
    switch (t)
    {
        case Token::inset:         return p.inset;
        case Token::base:          return p.base;
        case Token::surface:       return p.surface;
        case Token::raised:        return p.raised;
        case Token::hover:         return p.hover;
        case Token::line:          return p.line;
        case Token::lineStrong:    return p.lineStrong;
        case Token::textStrong:    return p.textStrong;
        case Token::text:          return p.text;
        case Token::dimText:       return p.dimText;
        case Token::faintText:     return p.faintText;
        case Token::accent:        return p.accent;
        case Token::accentLight:   return p.accentLight;
        case Token::accentDeep:    return p.accentDeep;
        case Token::selection:     return p.selection;
        case Token::good:          return p.good;
        case Token::warn:          return p.warn;
        case Token::danger:        return p.danger;
        case Token::cursor:        return p.cursor;
        case Token::meterLow:      return p.meterLow;
        case Token::meterMid:      return p.meterMid;
        case Token::meterHigh:     return p.meterHigh;
        case Token::clipOff:       return p.clipOff;
        case Token::canvas:        return p.canvas;
        case Token::lane:          return p.lane;
        case Token::laneAlternate: return p.laneAlternate;
        case Token::waveform:      return p.waveform;
        case Token::overlay:       return p.overlay;
        case Token::count:         break;
    }
    return p.base;
}

void setToken (Palette& p, Token t, torq::Colour col) noexcept
{
    switch (t)
    {
        case Token::inset:         p.inset = col; break;
        case Token::base:          p.base = col; break;
        case Token::surface:       p.surface = col; break;
        case Token::raised:        p.raised = col; break;
        case Token::hover:         p.hover = col; break;
        case Token::line:          p.line = col; break;
        case Token::lineStrong:    p.lineStrong = col; break;
        case Token::textStrong:    p.textStrong = col; break;
        case Token::text:          p.text = col; break;
        case Token::dimText:       p.dimText = col; break;
        case Token::faintText:     p.faintText = col; break;
        case Token::accent:        p.accent = col; break;
        case Token::accentLight:   p.accentLight = col; break;
        case Token::accentDeep:    p.accentDeep = col; break;
        case Token::selection:     p.selection = col; break;
        case Token::good:          p.good = col; break;
        case Token::warn:          p.warn = col; break;
        case Token::danger:        p.danger = col; break;
        case Token::cursor:        p.cursor = col; break;
        case Token::meterLow:      p.meterLow = col; break;
        case Token::meterMid:      p.meterMid = col; break;
        case Token::meterHigh:     p.meterHigh = col; break;
        case Token::clipOff:       p.clipOff = col; break;
        case Token::canvas:        p.canvas = col; break;
        case Token::lane:          p.lane = col; break;
        case Token::laneAlternate: p.laneAlternate = col; break;
        case Token::waveform:      p.waveform = col; break;
        case Token::overlay:       p.overlay = col; break;
        case Token::count:         break;
    }
}

CustomSpec CustomSpec::fromPreset (const Preset& pr)
{
    CustomSpec s;
    s.name = pr.name;
    s.presetId = pr.id;
    s.baseTheme = pr.baseTheme;
    s.accentName = pr.accent;
    s.waveformName = pr.waveform;
    s.wordmarkFollowsAccent = true;
    return s;
}

bool CustomSpec::hasOverrides() const noexcept
{
    for (const auto& o : overrides)
        if (o.has_value())
            return true;
    return false;
}

int CustomSpec::overrideCount() const noexcept
{
    int n = 0;
    for (const auto& o : overrides)
        if (o.has_value())
            ++n;
    return n;
}

void CustomSpec::clearOverrides() noexcept
{
    for (auto& o : overrides)
        o.reset();
}

torq::StringArray themeNames()
{
    return { "Dark", "Darker", "Slate", "Charcoal", "Studio", "Midnight", "Light", "Paper", "Fog", "High Contrast" };
}

torq::StringArray waveformNames()
{
    torq::StringArray names { "Theme", "Match Accent" };

    for (auto& w : waveforms)
        names.add (w.name);

    return names;
}

torq::StringArray accentNames()
{
    torq::StringArray names;

    for (auto& a : accents)
        names.add (a.name);

    return names;
}

const std::vector<Preset>& presets()
{
    static const std::vector<Preset> list {
        { "torqwave-orange", "Torqwave Orange", "Default",  "Anodized console & hot orange", "Dark",          "Orange",  "Theme" },
        { "studio-blue",     "Studio Blue",     "Classic",  "Cool slate mixing desk",        "Slate",         "Blue",    "Blue" },
        { "emerald-console", "Emerald Console", "Analog",   "Neutral charcoal & green",      "Charcoal",      "Emerald", "Green" },
        { "cyan-lab",        "Cyan Lab",        "Spectral", "Deep navy mastering bay",       "Midnight",      "Teal",    "Blue" },
        { "amber-tape",      "Amber Tape",      "Warm",     "Low-fatigue warm analog",       "Charcoal",      "Amber",   "Amber" },
        { "ultraviolet",     "Ultraviolet",     "Synth",    "Deep dark & violet glow",       "Dark",          "Violet",  "Rose" },
        { "crimson-live",    "Crimson Live",    "Stage",    "Pitch dark & crimson",          "Darker",        "Crimson", "Grey" },
        { "rose-synth",      "Rose Synth",      "Modern",   "Dark console & rose wave",      "Dark",          "Rose",    "Match Accent" },
        { "monochrome-pro",  "Monochrome Pro",  "Neutral",  "Zero-distraction silver",       "Studio",        "Silver",  "Grey" },
        { "daylight",        "Daylight",        "Light",    "Crisp bright studio room",      "Light",         "Blue",    "Theme" },
        { "warm-paper",      "Warm Paper",      "Light",    "Soft low-glare paper tone",     "Paper",         "Teal",    "Theme" },
        { "high-contrast",   "High Contrast",   "AAA",      "Maximum legibility black",      "High Contrast", "Orange",  "Theme" }
    };
    return list;
}

std::optional<Preset> findPreset (const torq::String& idOrName)
{
    if (idOrName.isEmpty())
        return std::nullopt;

    for (const auto& pr : presets())
        if (pr.id.equalsIgnoreCase (idOrName) || pr.name.equalsIgnoreCase (idOrName))
            return pr;

    return std::nullopt;
}

torq::String formatHex (torq::Colour col, bool includeAlpha)
{
    return "#" + torq::String (col.toDisplayString (includeAlpha)).toUpperCase();
}

std::optional<torq::Colour> parseHex (const torq::String& raw)
{
    auto s = raw.trim();
    if (s.startsWithChar ('#'))
        s = s.substring (1);

    const int len = s.length();
    if (len != 6 && len != 8)
        return std::nullopt;

    torq::uint32 val = 0;
    for (int i = 0; i < len; ++i)
    {
        const auto ch = s[i];
        torq::uint32 d = 0;
        if (ch >= '0' && ch <= '9')      d = static_cast<torq::uint32> (ch - '0');
        else if (ch >= 'a' && ch <= 'f') d = static_cast<torq::uint32> (ch - 'a' + 10);
        else if (ch >= 'A' && ch <= 'F') d = static_cast<torq::uint32> (ch - 'A' + 10);
        else return std::nullopt;
        val = (val << 4) | d;
    }

    if (len == 6)
        val |= 0xff000000u;

    return torq::Colour (val);
}

Palette make (const torq::String& theme, const torq::String& accentName, const torq::String& waveformName)
{
    auto p = theme == "Darker" ? darker() : theme == "Slate" ? slate() : theme == "Charcoal" ? charcoal() : theme == "Midnight" ? midnight()
           : theme == "Studio" ? studio() : theme == "Light" ? light() : theme == "Paper" ? paper() : theme == "Fog" ? fog() : theme == "High Contrast" ? highContrast() : dark();

    if (const auto hexAccent = parseHex (accentName); hexAccent.has_value())
    {
        p.accent = hexAccent->withAlpha (1.0f);
    }
    else
    {
        const auto* tones = &accents[0];
        for (auto& a : accents)
            if (accentName == a.name)
                tones = &a;

        const auto high = p.name == "High Contrast";
        p.accent = torq::Colour (p.light ? tones->light : high ? tones->high : tones->dark);
    }

    p.accentLight = p.light ? p.accent.interpolatedWith (torq::Colours::black, 0.15f) : p.accent.interpolatedWith (torq::Colours::white, 0.4f);
    p.accentDeep = p.surface.interpolatedWith (p.accent, p.light ? 0.22f : 0.3f);
    p.selection = p.accent.withAlpha (p.light ? 0.22f : 0.35f);

    if (waveformName == "Match Accent")
    {
        p.waveform = p.accent;
    }
    else if (const auto hexWave = parseHex (waveformName); hexWave.has_value())
    {
        p.waveform = hexWave->withAlpha (1.0f);
    }
    else
    {
        for (auto& w : waveforms)
            if (waveformName == w.name)
                p.waveform = torq::Colour (p.light ? w.light : w.dark);
    }

    return p;
}

Palette make (const CustomSpec& spec)
{
    auto p = make (spec.baseTheme, spec.accentName, spec.waveformName);

    // 1. If a custom base colour is set, auto-derive the full 7-step surface ramp + text + canvas so
    //    changing Window Base alone keeps panel hierarchy and readability coherent.
    if (const auto& baseOv = spec.overrides[static_cast<size_t> (Token::base)]; baseOv.has_value())
    {
        const auto b = baseOv->withAlpha (1.0f);
        const bool isLight = relativeLuminance (b) > 0.38;
        p.light = isLight;
        p.base = b;
        if (isLight)
        {
            p.inset = b.interpolatedWith (torq::Colours::white, 0.75f);
            p.surface = b.interpolatedWith (torq::Colours::white, 0.42f);
            p.raised = b.interpolatedWith (torq::Colours::black, 0.055f);
            p.hover = b.interpolatedWith (torq::Colours::black, 0.11f);
            p.line = b.interpolatedWith (torq::Colours::black, 0.16f);
            p.lineStrong = b.interpolatedWith (torq::Colours::black, 0.36f);
            p.textStrong = c (0xff0b0d10);
            p.text = c (0xff1f2328);
            p.dimText = c (0xff4d5660);
            p.faintText = c (0xff737d87);
            p.overlay = torq::Colours::black;
            p.canvas = b.interpolatedWith (torq::Colours::white, 0.55f);
            p.lane = b.interpolatedWith (torq::Colours::white, 0.32f);
            p.laneAlternate = b.interpolatedWith (torq::Colours::white, 0.12f);
            p.good = c (0xff1a7f4b); p.warn = c (0xff9a6700); p.danger = c (0xffc9262b); p.cursor = c (0xffb35a00);
            p.clipOff = c (0xfff2d4d4);
        }
        else
        {
            p.inset = b.interpolatedWith (torq::Colours::black, 0.34f);
            p.surface = b.interpolatedWith (torq::Colours::white, 0.045f);
            p.raised = b.interpolatedWith (torq::Colours::white, 0.095f);
            p.hover = b.interpolatedWith (torq::Colours::white, 0.155f);
            p.line = b.interpolatedWith (torq::Colours::white, 0.13f);
            p.lineStrong = b.interpolatedWith (torq::Colours::white, 0.29f);
            p.textStrong = c (0xffffffff);
            p.text = c (0xffdce3ec);
            p.dimText = c (0xff96a2b4);
            p.faintText = c (0xff707a8a);
            p.overlay = torq::Colours::white;
            p.canvas = b.interpolatedWith (torq::Colours::black, 0.14f);
            p.lane = b.interpolatedWith (torq::Colours::white, 0.03f);
            p.laneAlternate = b.interpolatedWith (torq::Colours::white, 0.06f);
            p.good = c (0xff2dd487); p.warn = c (0xfff0c43e); p.danger = c (0xfff43f5e); p.cursor = c (0xffffd34d);
            p.clipOff = c (0xff3a2020);
        }

        // Re-resolve named accent & waveform for the derived light/dark polarity.
        if (const auto hexAccent = parseHex (spec.accentName); hexAccent.has_value())
        {
            p.accent = hexAccent->withAlpha (1.0f);
        }
        else
        {
            const auto* tones = &accents[0];
            for (auto& a : accents)
                if (spec.accentName == a.name)
                    tones = &a;
            p.accent = torq::Colour (p.light ? tones->light : tones->dark);
        }

        if (spec.waveformName == "Match Accent")
            p.waveform = p.accent;
        else if (const auto hexWave = parseHex (spec.waveformName); hexWave.has_value())
            p.waveform = hexWave->withAlpha (1.0f);
        else
        {
            bool matched = false;
            for (auto& w : waveforms)
                if (spec.waveformName == w.name) { p.waveform = torq::Colour (p.light ? w.light : w.dark); matched = true; }
            if (! matched)
                p.waveform = p.light ? c (0xff1b8a6b) : c (0xff3ed4b0);
        }
    }

    // 2. If custom surface override is set, keep it before computing accentDeep.
    if (const auto& surfOv = spec.overrides[static_cast<size_t> (Token::surface)]; surfOv.has_value())
        p.surface = surfOv->withAlpha (1.0f);

    // 3. Custom accent override re-derives accentLight, accentDeep, selection (and Match Accent waveform).
    if (const auto& accOv = spec.overrides[static_cast<size_t> (Token::accent)]; accOv.has_value())
        p.accent = accOv->withAlpha (1.0f);

    p.accentLight = p.light ? p.accent.interpolatedWith (torq::Colours::black, 0.15f)
                            : p.accent.interpolatedWith (torq::Colours::white, 0.40f);
    p.accentDeep = p.surface.interpolatedWith (p.accent, p.light ? 0.22f : 0.30f);
    p.selection = p.accent.withAlpha (p.light ? 0.22f : 0.35f);

    if (spec.waveformName == "Match Accent")
        p.waveform = p.accent;

    // 4. Custom canvas override auto-derives alternating track lanes unless individually overridden.
    if (const auto& canvasOv = spec.overrides[static_cast<size_t> (Token::canvas)]; canvasOv.has_value())
    {
        p.canvas = canvasOv->withAlpha (1.0f);
        p.lane = p.light ? p.canvas.interpolatedWith (torq::Colours::black, 0.025f)
                         : p.canvas.interpolatedWith (torq::Colours::white, 0.035f);
        p.laneAlternate = p.light ? p.canvas.interpolatedWith (torq::Colours::black, 0.055f)
                                  : p.canvas.interpolatedWith (torq::Colours::white, 0.070f);
    }

    // 5. Apply all explicit per-token overrides (Option C full 28-token control).
    for (int i = 0; i < tokenCount; ++i)
    {
        const auto tok = static_cast<Token> (i);
        if (const auto& ov = spec.overrides[static_cast<size_t> (i)]; ov.has_value())
        {
            if (tok == Token::selection)
                p.selection = ov->getAlpha() < 255 ? *ov : ov->withAlpha (p.light ? 0.22f : 0.35f);
            else
                setToken (p, tok, ov->withAlpha (1.0f));
        }
    }

    return p;
}

const Palette& current()
{
    return inUse;
}

const CustomSpec& currentSpec()
{
    return specInUse;
}

void apply (const Palette& p)
{
    setColours (p);

    for (auto* look : looks())
        look->refresh();

    auto& list = followers();
    list.erase (std::remove_if (list.begin(), list.end(), [] (const Follower& f) { return f.component == nullptr; }), list.end());

    for (auto& f : list)
        f.component->setColour (f.colourId, *f.colour);

    auto& desktop = torq::Desktop::getInstance();

    for (int i = 0; i < desktop.getNumComponents(); ++i)
    {
        auto* window = desktop.getComponent (i);

        if (auto* resizable = dynamic_cast<torq::ResizableWindow*> (window))
            resizable->setBackgroundColour (base);

        window->sendLookAndFeelChange();   // views drop images drawn in the old colours
        window->repaint();
    }
}

void apply (const CustomSpec& spec)
{
    specInUse = spec;
    wordmarkFollowsAccent = spec.wordmarkFollowsAccent;
    apply (make (spec));
}

void follow (torq::Component& component, int colourId, const torq::Colour& themeColour)
{
    component.setColour (colourId, themeColour);
    followers().push_back ({ &component, colourId, &themeColour });
}

void markPrimary (torq::Button& button)
{
    addMarker (primaryButtons(), button);
    button.setColour (torq::TextButton::textColourOffId, torq::Colours::white);
    button.setColour (torq::TextButton::textColourOnId, torq::Colours::white);
    button.repaint();
}

void markGhost (torq::Button& button)
{
    addMarker (ghostButtons(), button);
    button.repaint();
}

void markPill (torq::ToggleButton& button)
{
    addMarker (pillToggles(), button);
    button.repaint();
}

double contrast (torq::Colour a, torq::Colour b)
{
    const auto la = relativeLuminance (a), lb = relativeLuminance (b);
    return (torq::jmax (la, lb) + 0.05) / (torq::jmin (la, lb) + 0.05);
}

std::vector<ContrastCheck> audit (const Palette& p)
{
    double bodyMin = 21.0, dimMin = 21.0, waveMin = 21.0;
    for (auto bg : { p.inset, p.base, p.surface, p.raised, p.hover })
        bodyMin = torq::jmin (bodyMin, contrast (p.text, bg));
    for (auto bg : { p.inset, p.base, p.surface, p.raised })
        dimMin = torq::jmin (dimMin, contrast (p.dimText, bg));
    for (auto bg : { p.canvas, p.lane, p.laneAlternate })
        waveMin = torq::jmin (waveMin, contrast (p.waveform, bg));

    return {
        { "Body text on surfaces",    bodyMin,                                                  7.0 },
        { "Secondary text",           dimMin,                                                   4.5 },
        { "Active button text",       contrast (p.textStrong, p.accentDeep),                    4.5 },
        { "Selected row text",        contrast (p.textStrong, p.surface.overlaidWith (p.selection)), 4.5 },
        { "Transport clock (inset)",  contrast (p.accentLight, p.inset),                        4.5 },
        { "Accent on base",           contrast (p.accent, p.base),                              3.0 },
        { "Waveform on canvas/lanes", waveMin,                                                  3.0 },
        { "Edit cursor on canvas",    contrast (p.cursor, p.canvas),                            3.0 },
        { "Button edges on raised",   contrast (p.lineStrong, p.raised),                        1.5 }
    };
}

CustomSpec autoFixContrast (const CustomSpec& input)
{
    auto spec = input;
    auto p = make (spec);
    const auto targetFg = p.light ? torq::Colours::black : torq::Colours::white;
    const auto targetBg = p.light ? torq::Colours::white : torq::Colours::black;

    auto nudgeTowards = [] (torq::Colour col, torq::Colour target, auto predicate)
    {
        auto cur = col;
        for (int step = 0; step < 28 && ! predicate (cur); ++step)
            cur = cur.interpolatedWith (target, 0.12f);
        return cur;
    };

    // 1. Body / secondary / strong text
    {
        auto fixedText = nudgeTowards (p.text, targetFg, [&] (torq::Colour c0)
        {
            for (auto bg : { p.inset, p.base, p.surface, p.raised, p.hover })
                if (contrast (c0, bg) < 7.1)
                    return false;
            return true;
        });
        if (fixedText != p.text)
            spec.setOverride (Token::text, fixedText);

        auto fixedDim = nudgeTowards (p.dimText, targetFg, [&] (torq::Colour c0)
        {
            for (auto bg : { p.inset, p.base, p.surface, p.raised })
                if (contrast (c0, bg) < 4.6)
                    return false;
            return true;
        });
        if (fixedDim != p.dimText)
            spec.setOverride (Token::dimText, fixedDim);
    }

    // 2. Accent & derived accentLight / accentDeep / selection
    p = make (spec);
    {
        auto fixedAccent = nudgeTowards (p.accent, targetFg, [&] (torq::Colour c0)
        {
            const auto al = p.light ? c0.interpolatedWith (torq::Colours::black, 0.15f)
                                    : c0.interpolatedWith (torq::Colours::white, 0.40f);
            return contrast (c0, p.base) >= 3.1 && contrast (al, p.inset) >= 4.6;
        });
        if (fixedAccent != p.accent)
            spec.setOverride (Token::accent, fixedAccent);
    }

    p = make (spec);
    if (contrast (p.accentLight, p.inset) < 4.5)
        spec.setOverride (Token::accentLight, nudgeTowards (p.accentLight, targetFg, [&] (torq::Colour c0) { return contrast (c0, p.inset) >= 4.6; }));

    if (contrast (p.textStrong, p.accentDeep) < 4.5)
        spec.setOverride (Token::accentDeep, nudgeTowards (p.accentDeep, targetBg, [&] (torq::Colour c0) { return contrast (p.textStrong, c0) >= 4.6; }));

    if (contrast (p.textStrong, p.surface.overlaidWith (p.selection)) < 4.5)
    {
        auto sel = p.selection;
        for (int step = 0; step < 20 && contrast (p.textStrong, p.surface.overlaidWith (sel)) < 4.6; ++step)
            sel = sel.withAlpha (torq::jmax (0.08f, sel.getFloatAlpha() * 0.85f));
        spec.setOverride (Token::selection, sel);
    }

    // 3. Waveform, cursor, and button edge borders
    p = make (spec);
    {
        auto fixedWave = nudgeTowards (p.waveform, targetFg, [&] (torq::Colour c0)
        {
            return contrast (c0, p.canvas) >= 3.1 && contrast (c0, p.lane) >= 3.1 && contrast (c0, p.laneAlternate) >= 3.1;
        });
        if (fixedWave != p.waveform)
            spec.setOverride (Token::waveform, fixedWave);

        auto fixedCursor = nudgeTowards (p.cursor, targetFg, [&] (torq::Colour c0) { return contrast (c0, p.canvas) >= 3.1; });
        if (fixedCursor != p.cursor)
            spec.setOverride (Token::cursor, fixedCursor);

        auto fixedEdge = nudgeTowards (p.lineStrong, targetFg, [&] (torq::Colour c0) { return contrast (c0, p.raised) >= 1.6; });
        if (fixedEdge != p.lineStrong)
            spec.setOverride (Token::lineStrong, fixedEdge);
    }

    return spec;
}

torq::String toJson (const CustomSpec& spec, bool compact)
{
    auto* root = new torq::DynamicObject();
    root->setProperty ("schema", "torqwave.theme.v1");
    root->setProperty ("name", spec.name.isNotEmpty() ? spec.name : torq::String ("Custom Palette"));
    if (spec.presetId.isNotEmpty())
        root->setProperty ("presetId", spec.presetId);
    root->setProperty ("base", spec.baseTheme.isNotEmpty() ? spec.baseTheme : torq::String ("Dark"));
    root->setProperty ("accent", spec.accentName.isNotEmpty() ? spec.accentName : torq::String ("Orange"));
    root->setProperty ("waveform", spec.waveformName.isNotEmpty() ? spec.waveformName : torq::String ("Theme"));
    root->setProperty ("wordmarkFollowsAccent", spec.wordmarkFollowsAccent);

    if (spec.hasOverrides())
    {
        auto* ov = new torq::DynamicObject();
        for (int i = 0; i < tokenCount; ++i)
        {
            const auto tok = static_cast<Token> (i);
            if (const auto& val = spec.overrides[static_cast<size_t> (i)]; val.has_value())
                ov->setProperty (tokenKey (tok), formatHex (*val, tok == Token::selection && val->getAlpha() < 255));
        }
        root->setProperty ("tokens", torq::var (ov));
    }

    return torq::JSON::toString (torq::var (root), compact);
}

std::optional<CustomSpec> fromJson (const torq::String& jsonText, torq::String* errorOut)
{
    constexpr size_t maxThemeJsonBytes = 256u * 1024u;
    if (jsonText.isEmpty() || jsonText.getNumBytesAsUTF8() > maxThemeJsonBytes)
    {
        if (errorOut != nullptr)
            *errorOut = "Theme file is empty or exceeds the 256 KB size limit.";
        return std::nullopt;
    }

    const auto parsed = torq::JSON::parse (jsonText);
    auto* obj = parsed.getDynamicObject();
    if (obj == nullptr)
    {
        if (errorOut != nullptr)
            *errorOut = "Theme file is not a valid JSON object.";
        return std::nullopt;
    }

    const auto schema = obj->getProperty ("schema").toString();
    if (schema.isNotEmpty() && schema != "torqwave.theme.v1")
    {
        if (errorOut != nullptr)
            *errorOut = "Unsupported theme schema: " + schema;
        return std::nullopt;
    }

    CustomSpec spec;
    const auto rawName = obj->getProperty ("name").toString().trim().substring (0, 64);
    spec.name = rawName.isNotEmpty() ? rawName : torq::String ("Imported Palette");
    spec.presetId = obj->getProperty ("presetId").toString().trim().substring (0, 64);

    const auto base = obj->getProperty ("base").toString().trim();
    spec.baseTheme = themeNames().contains (base) ? base : torq::String ("Dark");

    const auto acc = obj->getProperty ("accent").toString().trim();
    if (accentNames().contains (acc))
        spec.accentName = acc;
    else if (const auto hex = parseHex (acc); hex.has_value())
    {
        spec.accentName = "Orange";
        spec.setOverride (Token::accent, hex->withAlpha (1.0f));
    }
    else
        spec.accentName = "Orange";

    const auto wf = obj->getProperty ("waveform").toString().trim();
    if (waveformNames().contains (wf))
        spec.waveformName = wf;
    else if (const auto hex = parseHex (wf); hex.has_value())
    {
        spec.waveformName = "Theme";
        spec.setOverride (Token::waveform, hex->withAlpha (1.0f));
    }
    else
        spec.waveformName = "Theme";

    if (obj->hasProperty ("wordmarkFollowsAccent"))
        spec.wordmarkFollowsAccent = static_cast<bool> (obj->getProperty ("wordmarkFollowsAccent"));

    // Accept simplified top-level keys (customBase, customCanvas, customCursor) as well as full tokens object.
    auto applyHexProp = [&] (const char* prop, Token tok) -> bool
    {
        if (! obj->hasProperty (prop))
            return true;
        const auto s = obj->getProperty (prop).toString().trim();
        if (s.isEmpty())
            return true;
        const auto parsedHex = parseHex (s);
        if (! parsedHex.has_value())
        {
            if (errorOut != nullptr)
                *errorOut = "Invalid hex colour for '" + torq::String (prop) + "': " + s;
            return false;
        }
        spec.setOverride (tok, tok == Token::selection ? *parsedHex : parsedHex->withAlpha (1.0f));
        return true;
    };

    if (! applyHexProp ("customBase", Token::base)
        || ! applyHexProp ("customCanvas", Token::canvas)
        || ! applyHexProp ("customCursor", Token::cursor))
        return std::nullopt;

    if (const auto tokensVar = obj->getProperty ("tokens"); auto* tokObj = tokensVar.getDynamicObject())
    {
        const auto& props = tokObj->getProperties();
        for (int i = 0; i < props.size(); ++i)
        {
            const auto key = props.getName (i).toString();
            const auto tok = tokenFromKey (key);
            if (! tok.has_value())
                continue;

            const auto valStr = props.getValueAt (i).toString().trim();
            if (valStr.isEmpty())
                continue;

            const auto parsedHex = parseHex (valStr);
            if (! parsedHex.has_value())
            {
                if (errorOut != nullptr)
                    *errorOut = "Invalid hex colour for token '" + key + "': " + valStr;
                return std::nullopt;
            }
            spec.setOverride (*tok, *tok == Token::selection ? *parsedHex : parsedHex->withAlpha (1.0f));
        }
    }

    return spec;
}

std::vector<CustomSpec> loadUserPalettes (const torq::File& folder)
{
    std::vector<CustomSpec> out;
    if (! folder.isDirectory() || isSymlinkPath (folder))
        return out;

    const auto files = folder.findChildFiles (torq::File::findFiles, false, "*.tqtheme");
    for (const auto& f : files)
    {
        if (! f.isAChildOf (folder) || isSymlinkPath (f))
            continue;
        if (f.getSize() <= 0 || f.getSize() > 256 * 1024)
            continue;

        if (auto spec = fromJson (f.loadFileAsString()); spec.has_value())
        {
            spec->presetId = {};   // user palettes always remain editable user presets
            out.push_back (std::move (*spec));
        }
    }

    std::sort (out.begin(), out.end(), [] (const CustomSpec& a, const CustomSpec& b)
    {
        return a.name.compareIgnoreCase (b.name) < 0;
    });
    return out;
}

bool saveUserPalette (const torq::File& folder, const CustomSpec& spec, torq::String* errorOut)
{
    const auto cleanName = spec.name.trim().substring (0, 64);
    if (cleanName.isEmpty())
    {
        if (errorOut != nullptr)
            *errorOut = "Please give the palette a name.";
        return false;
    }
    if (findPreset (cleanName).has_value())
    {
        if (errorOut != nullptr)
            *errorOut = "Built-in palette names cannot be overwritten. Choose another name.";
        return false;
    }

    const auto slug = sanitizeSlug (cleanName);
    if (slug.isEmpty())
    {
        if (errorOut != nullptr)
            *errorOut = "Palette name must include letters or digits.";
        return false;
    }

    if (! folder.exists() && ! folder.createDirectory())
    {
        if (errorOut != nullptr)
            *errorOut = "Could not create the Palettes folder.";
        return false;
    }
    if (isSymlinkPath (folder))
    {
        if (errorOut != nullptr)
            *errorOut = "Refusing to write into a symbolic-link Palettes folder.";
        return false;
    }

    const auto target = resolveSafePaletteFile (folder, slug);
    if (target == torq::File())
    {
        if (errorOut != nullptr)
            *errorOut = "Unsafe palette file path refused.";
        return false;
    }

    auto toWrite = spec;
    toWrite.name = cleanName;
    toWrite.presetId = {};
    if (! target.replaceWithText (toJson (toWrite, false)))
    {
        if (errorOut != nullptr)
            *errorOut = "Could not write palette file: " + target.getFileName();
        return false;
    }

    return true;
}

bool deleteUserPalette (const torq::File& folder, const torq::String& name)
{
    if (! folder.isDirectory() || isSymlinkPath (folder) || findPreset (name).has_value())
        return false;

    const auto slug = sanitizeSlug (name);
    const auto target = resolveSafePaletteFile (folder, slug);
    if (target != torq::File() && target.existsAsFile())
        return target.deleteFile();

    // Fallback: match by JSON name field for imported files whose filename differs from slug.
    for (const auto& f : folder.findChildFiles (torq::File::findFiles, false, "*.tqtheme"))
    {
        if (! f.isAChildOf (folder) || isSymlinkPath (f))
            continue;
        if (const auto spec = fromJson (f.loadFileAsString()); spec.has_value() && spec->name.equalsIgnoreCase (name))
            return f.deleteFile();
    }

    return false;
}

std::optional<CustomSpec> findSavedPalette (const torq::File& folder, const torq::String& idOrName)
{
    if (idOrName.isEmpty())
        return std::nullopt;

    if (const auto pr = findPreset (idOrName); pr.has_value())
        return CustomSpec::fromPreset (*pr);

    for (const auto& u : loadUserPalettes (folder))
        if (u.name.equalsIgnoreCase (idOrName))
            return u;

    return std::nullopt;
}

LookAndFeel::LookAndFeel()
{
    looks().push_back (this);
    refresh();
}

LookAndFeel::~LookAndFeel()
{
    auto& list = looks();
    list.erase (std::remove (list.begin(), list.end(), this), list.end());
}

void LookAndFeel::refresh()
{
    setColourScheme ({ base,            // window background
                       raised,          // widget background
                       surface,         // menu background
                       line,            // outline
                       text,            // default text
                       accent,          // default fill
                       textStrong,      // highlighted text
                       selection,       // highlighted fill
                       text });         // menu text

    setColour (torq::ResizableWindow::backgroundColourId, base);
    setColour (torq::DocumentWindow::backgroundColourId, base);
    setColour (torq::TextButton::buttonColourId, raised);
    setColour (torq::TextButton::buttonOnColourId, accentDeep);
    setColour (torq::TextButton::textColourOffId, text);
    setColour (torq::TextButton::textColourOnId, textStrong);
    setColour (torq::ComboBox::backgroundColourId, raised);
    setColour (torq::ComboBox::outlineColourId, lineStrong);
    setColour (torq::ComboBox::arrowColourId, dimText);
    setColour (torq::ComboBox::textColourId, text);
    setColour (torq::TextEditor::backgroundColourId, inset);
    setColour (torq::TextEditor::outlineColourId, line);
    setColour (torq::TextEditor::focusedOutlineColourId, accent);
    setColour (torq::TextEditor::textColourId, text);
    setColour (torq::TextEditor::highlightColourId, selection);
    setColour (torq::CaretComponent::caretColourId, accent);
    setColour (torq::Label::textColourId, text);
    setColour (torq::ListBox::backgroundColourId, surface);
    setColour (torq::ListBox::textColourId, text);
    setColour (torq::ListBox::outlineColourId, line);
    setColour (torq::ScrollBar::thumbColourId, lineStrong);
    setColour (torq::ScrollBar::trackColourId, torq::Colours::transparentBlack);
    setColour (torq::Slider::thumbColourId, text);
    setColour (torq::Slider::trackColourId, accent);
    setColour (torq::Slider::backgroundColourId, inset);
    setColour (torq::Slider::rotarySliderFillColourId, accent);
    setColour (torq::Slider::rotarySliderOutlineColourId, line);
    setColour (torq::Slider::textBoxBackgroundColourId, inset);
    setColour (torq::Slider::textBoxOutlineColourId, line);
    setColour (torq::Slider::textBoxTextColourId, text);
    setColour (torq::ToggleButton::textColourId, text);
    setColour (torq::ToggleButton::tickColourId, accent);
    setColour (torq::ToggleButton::tickDisabledColourId, faintText);
    setColour (torq::PopupMenu::backgroundColourId, surface);
    setColour (torq::PopupMenu::textColourId, text);
    setColour (torq::PopupMenu::headerTextColourId, dimText);
    setColour (torq::PopupMenu::highlightedBackgroundColourId, accentDeep);
    setColour (torq::PopupMenu::highlightedTextColourId, textStrong);
    setColour (torq::TooltipWindow::backgroundColourId, raised);
    setColour (torq::TooltipWindow::textColourId, text);
    setColour (torq::TooltipWindow::outlineColourId, lineStrong);
    setColour (torq::AlertWindow::backgroundColourId, surface);
    setColour (torq::AlertWindow::textColourId, text);
    setColour (torq::AlertWindow::outlineColourId, line);
    setColour (torq::TableHeaderComponent::backgroundColourId, raised);
    setColour (torq::TableHeaderComponent::textColourId, dimText);
    setColour (torq::TableHeaderComponent::outlineColourId, line);
    setColour (torq::TableHeaderComponent::highlightColourId, hover);
    setColour (torq::GroupComponent::outlineColourId, line);
    setColour (torq::GroupComponent::textColourId, dimText);
    setColour (torq::TabbedButtonBar::tabOutlineColourId, line);
    setColour (torq::TabbedComponent::backgroundColourId, base);
    setColour (torq::TabbedComponent::outlineColourId, line);
    setColour (torq::HyperlinkButton::textColourId, accent);
    setColour (torq::ProgressBar::backgroundColourId, inset);
    setColour (torq::ProgressBar::foregroundColourId, accent);
}

void LookAndFeel::drawButtonBackground (torq::Graphics& g, torq::Button& button, const torq::Colour& backgroundColour,
                                        bool highlighted, bool down)
{
    const auto r = button.getLocalBounds().toFloat().reduced (0.5f);
    const auto alpha = button.isEnabled() ? 1.0f : 0.45f;

    if (hasMarker (primaryButtons(), button))
    {
        // Primary dialog CTA: contrast-safe illuminated accent gradient with crisp rim highlight.
        const auto light = inUse.light;
        auto baseCol = light ? accent : accent.darker (0.32f);

        if (down)
            baseCol = baseCol.brighter (0.14f);
        else if (highlighted)
            baseCol = baseCol.brighter (0.08f);

        const auto top = baseCol.brighter (light ? 0.10f : 0.14f).withMultipliedAlpha (alpha);
        const auto bot = baseCol.darker (light ? 0.14f : 0.22f).withMultipliedAlpha (alpha);

        if (! light && button.isEnabled())
        {
            g.setColour (accent.withAlpha (highlighted ? 0.24f : 0.15f));
            g.fillRoundedRectangle (r.expanded (0.5f), radius + 0.5f);
        }

        g.setGradientFill (torq::ColourGradient (top, 0.0f, r.getY(), bot, 0.0f, r.getBottom(), false));
        g.fillRoundedRectangle (r, radius);

        g.setColour (torq::Colours::white.withAlpha ((light ? 0.24f : 0.18f) * alpha));
        g.drawHorizontalLine ((int) std::round (r.getY() + 1.0f), r.getX() + radius, r.getRight() - radius);

        g.setColour ((light ? accent.darker (0.12f) : accentLight.withAlpha (0.85f)).withMultipliedAlpha (alpha));
        g.drawRoundedRectangle (r, radius, 1.0f);
        return;
    }

    const auto isGhost = hasMarker (ghostButtons(), button);
    const auto hasCustomOffFill = backgroundColour != findColour (torq::TextButton::buttonColourId);
    if (isGhost && ! button.getToggleState() && ! hasCustomOffFill)
    {
        // Quiet console utility: transparent/recessed until hovered or pressed, keeping dense headers calm.
        const auto light = inUse.light;
        const auto high = inUse.name == "High Contrast";
        if (down || highlighted)
        {
            g.setColour ((down ? (light ? hover.darker (0.06f) : inset) : hover).withMultipliedAlpha (alpha));
            g.fillRoundedRectangle (r, radius);
            g.setColour ((high ? lineStrong : line.interpolatedWith (lineStrong, 0.5f)).withMultipliedAlpha (alpha));
            g.drawRoundedRectangle (r, radius, 1.0f);
        }
        else if (high)
        {
            g.setColour (line.withMultipliedAlpha (alpha));
            g.drawRoundedRectangle (r, radius, 1.0f);
        }
        return;
    }

    const auto on = button.getToggleState();
    const auto light = inUse.light;
    const auto high = inUse.name == "High Contrast";
    const auto enabled = button.isEnabled();
    const auto conn = button.getConnectedEdgeFlags();
    const auto roundTL = (conn & (torq::Button::ConnectedOnLeft | torq::Button::ConnectedOnTop)) == 0;
    const auto roundTR = (conn & (torq::Button::ConnectedOnRight | torq::Button::ConnectedOnTop)) == 0;
    const auto roundBL = (conn & (torq::Button::ConnectedOnLeft | torq::Button::ConnectedOnBottom)) == 0;
    const auto roundBR = (conn & (torq::Button::ConnectedOnRight | torq::Button::ConnectedOnBottom)) == 0;
    const auto allRounded = roundTL && roundTR && roundBL && roundBR;
    auto btnRect = r;
    if ((conn & torq::Button::ConnectedOnLeft) != 0)
        btnRect = btnRect.withLeft (btnRect.getX() - 0.5f);
    if ((conn & torq::Button::ConnectedOnRight) != 0)
        btnRect = btnRect.withRight (btnRect.getRight() + 0.5f);

    auto fill = backgroundColour;

    if (down)
        fill = on ? fill.brighter (0.10f) : fill.darker (light ? 0.06f : 0.12f);
    else if (highlighted)
        fill = on ? fill.brighter (0.12f) : hover;

    if (! enabled)
        fill = fill.withMultipliedAlpha (0.5f);

    const auto usesThemeOn = backgroundColour == findColour (torq::TextButton::buttonOnColourId);
    const auto borderCol = (on ? (usesThemeOn ? accent : backgroundColour.brighter (0.34f))
                               : highlighted ? lineStrong.brighter (0.16f)
                               : (high || light ? lineStrong : line.interpolatedWith (lineStrong, 0.58f)))
                               .withMultipliedAlpha (enabled ? 1.0f : 0.55f);

    if (on && enabled && ! light)
    {
        g.setColour (borderCol.withAlpha (highlighted ? 0.22f : 0.14f));
        if (allRounded)
            g.fillRoundedRectangle (btnRect.expanded (0.5f), radius + 0.5f);
        else
            g.fillPath (roundedRectPath (btnRect.expanded (0.5f), radius + 0.5f, roundTL, roundTR, roundBL, roundBR));
    }

    const auto topCol = down ? fill.darker (light ? 0.04f : 0.08f)
                             : fill.brighter (on ? (light ? 0.06f : 0.11f) : (light ? 0.08f : 0.06f));
    const auto botCol = down ? fill.brighter (0.04f)
                             : fill.darker (on ? (light ? 0.07f : 0.14f) : (light ? 0.05f : 0.11f));

    g.setGradientFill (torq::ColourGradient (topCol, 0.0f, btnRect.getY(), botCol, 0.0f, btnRect.getBottom(), false));

    if (allRounded)
    {
        g.fillRoundedRectangle (btnRect, radius);
    }
    else
    {
        const auto shape = roundedRectPath (btnRect, radius, roundTL, roundTR, roundBL, roundBR);
        g.fillPath (shape);
    }

    if (btnRect.getHeight() >= 14.0f)
    {
        const auto leftInset = roundTL ? radius : 1.0f;
        const auto rightInset = roundTR ? radius : 1.0f;

        if (down)
        {
            g.setColour (torq::Colours::black.withAlpha ((light ? 0.10f : 0.34f) * alpha));
            g.drawHorizontalLine ((int) std::round (btnRect.getY() + 1.0f), btnRect.getX() + leftInset, btnRect.getRight() - rightInset);
        }
        else
        {
            const auto specAlpha = (on ? (light ? 0.45f : 0.16f) : (light ? 0.62f : 0.08f)) * alpha;
            g.setColour (torq::Colours::white.withAlpha (specAlpha));
            g.drawHorizontalLine ((int) std::round (btnRect.getY() + 1.0f), btnRect.getX() + leftInset, btnRect.getRight() - rightInset);
        }
    }

    g.setColour (borderCol);

    if (allRounded)
        g.drawRoundedRectangle (btnRect, radius, 1.0f);
    else
        g.strokePath (roundedRectPath (btnRect, radius, roundTL, roundTR, roundBL, roundBR), torq::PathStrokeType (1.0f));
}

torq::Font LookAndFeel::getTextButtonFont (torq::TextButton& button, int buttonHeight)
{
    const auto size = torq::jmin (labelText, (float) buttonHeight * 0.55f);
    return hasMarker (primaryButtons(), button)
               ? torq::Font (torq::FontOptions (size, torq::Font::bold))
               : torq::Font (torq::FontOptions (size));
}

void LookAndFeel::drawToggleButton (torq::Graphics& g, torq::ToggleButton& button, bool highlighted, bool down)
{
    const auto enabled = button.isEnabled();
    const auto on = button.getToggleState();
    const auto light = inUse.light;
    const auto alpha = enabled ? 1.0f : 0.45f;
    const auto tickCol = enabled
                             ? (button.isColourSpecified (torq::ToggleButton::tickColourId)
                                    ? button.findColour (torq::ToggleButton::tickColourId)
                                    : findColour (torq::ToggleButton::tickColourId))
                             : findColour (torq::ToggleButton::tickDisabledColourId);

    if (hasMarker (pillToggles(), button))
    {
        // Hardware Console LED pill toggle (matching SoundControls::LedToggle).
        const auto r = button.getLocalBounds().toFloat().reduced (0.5f);
        const auto pillRadius = torq::jmin (r.getHeight() * 0.5f, 13.0f);
        auto fill = on ? tickCol.withAlpha (light ? 0.14f : 0.18f) : (down ? hover.brighter (0.08f) : highlighted ? hover : raised);
        g.setColour (fill.withMultipliedAlpha (alpha));
        g.fillRoundedRectangle (r, pillRadius);
        g.setColour ((on ? tickCol.withAlpha (0.68f) : highlighted ? lineStrong.brighter (0.15f) : lineStrong).withMultipliedAlpha (alpha));
        g.drawRoundedRectangle (r, pillRadius, 1.0f);

        const auto d = torq::jlimit (6.0f, 8.0f, r.getHeight() - 10.0f);
        const auto led = torq::Rectangle<float> (d, d).withCentre ({ r.getX() + torq::jmin (pillRadius, 12.0f) + 1.0f, r.getCentreY() });

        if (on)
        {
            g.setColour (tickCol.withAlpha (0.34f * alpha));
            g.fillEllipse (led.expanded (2.5f));
            g.setColour (tickCol.withMultipliedAlpha (alpha));
            g.fillEllipse (led);
            g.setColour (torq::Colours::white.withAlpha (0.65f * alpha));
            g.fillEllipse (led.reduced (d * 0.30f).translated (-d * 0.12f, -d * 0.12f));
        }
        else
        {
            g.setColour (inset.withMultipliedAlpha (alpha));
            g.fillEllipse (led);
            g.setColour (lineStrong.withAlpha (0.75f * alpha));
            g.drawEllipse (led, 0.85f);
        }

        if (button.getButtonText().isNotEmpty())
        {
            g.setColour ((on ? textStrong : dimText).withMultipliedAlpha (alpha));
            g.setFont (torq::Font (torq::FontOptions (torq::jmin (12.0f, r.getHeight() * 0.52f), torq::Font::bold)));
            g.drawText (button.getButtonText(),
                        r.withTrimmedLeft (led.getRight() - r.getX() + 5.0f).withTrimmedRight (7.0f).toNearestInt(),
                        torq::Justification::centredLeft, true);
        }

        return;
    }

    // Standard checkbox: recessed hardware LED square with subtle inner shadow and glowing active state.
    const auto b = button.getLocalBounds().toFloat();
    const auto hasText = button.getButtonText().isNotEmpty();
    const auto box = torq::jlimit (11.0f, 16.0f, b.getHeight() - 6.0f);
    const auto bx = hasText
                        ? torq::Rectangle<float> (b.getX() + 2.0f, b.getCentreY() - box * 0.5f, box, box)
                        : torq::Rectangle<float> (b.getCentreX() - box * 0.5f, b.getCentreY() - box * 0.5f, box, box);

    if (on)
    {
        if (enabled && ! light)
        {
            g.setColour (tickCol.withAlpha (0.24f));
            g.fillRoundedRectangle (bx.expanded (1.5f), 4.5f);
        }

        const auto top = tickCol.brighter (0.10f).withMultipliedAlpha (alpha);
        const auto bot = tickCol.darker (0.16f).withMultipliedAlpha (alpha);
        g.setGradientFill (torq::ColourGradient (top, 0.0f, bx.getY(), bot, 0.0f, bx.getBottom(), false));
        g.fillRoundedRectangle (bx, 3.5f);
        g.setColour (tickCol.brighter (0.22f).withMultipliedAlpha (alpha));
        g.drawRoundedRectangle (bx.reduced (0.5f), 3.5f, 1.0f);

        torq::Path tick;
        tick.startNewSubPath (bx.getX() + box * 0.22f, bx.getCentreY() + box * 0.03f);
        tick.lineTo (bx.getX() + box * 0.43f, bx.getY() + box * 0.72f);
        tick.lineTo (bx.getRight() - box * 0.20f, bx.getY() + box * 0.27f);
        g.setColour (torq::Colours::white.withMultipliedAlpha (alpha));
        g.strokePath (tick, torq::PathStrokeType (1.85f, torq::PathStrokeType::curved, torq::PathStrokeType::rounded));
    }
    else
    {
        g.setColour ((down ? hover : highlighted ? surface : inset).withMultipliedAlpha (alpha));
        g.fillRoundedRectangle (bx, 3.5f);
        g.setColour (torq::Colours::black.withAlpha ((light ? 0.08f : 0.42f) * alpha));
        g.fillRoundedRectangle (bx.withHeight (torq::jmin (3.0f, box * 0.25f)), 3.0f);
        g.setColour ((highlighted ? accent.withAlpha (0.75f) : lineStrong).withMultipliedAlpha (alpha));
        g.drawRoundedRectangle (bx.reduced (0.5f), 3.5f, 1.0f);
    }

    if (hasText)
    {
        const auto tc = button.isColourSpecified (torq::ToggleButton::textColourId)
                            ? button.findColour (torq::ToggleButton::textColourId)
                            : findColour (torq::ToggleButton::textColourId);
        g.setColour (tc.withMultipliedAlpha (alpha));
        g.setFont (torq::Font (torq::FontOptions (bodyText)));
        g.drawText (button.getButtonText(), button.getLocalBounds().withTrimmedLeft (torq::roundToInt (box) + 8),
                    torq::Justification::centredLeft, true);
    }
}

void LookAndFeel::drawLinearSlider (torq::Graphics& g, int x, int y, int width, int height,
                                    float sliderPos, float, float, int style, torq::Slider& slider)
{
    const auto area = torq::Rectangle<int> (x, y, width, height).toFloat();

    if (area.isEmpty())
        return;

    const auto enabled = slider.isEnabled();
    const auto alpha = enabled ? 1.0f : 0.45f;
    const auto light = inUse.light;
    const auto dragging = slider.isBeingDragged();
    const auto hovered = slider.isMouseOver (true);
    const auto focused = slider.hasKeyboardFocus (false);
    const auto active = enabled && (dragging || hovered);
    const auto prop = torq::jlimit (0.0f, 1.0f, (float) slider.valueToProportionOfLength (slider.getValue()));
    const auto sMin = slider.getMinimum(), sMax = slider.getMaximum();
    // Only treat symmetric ranges around zero (pan, balance, +/- gain, pitch) as bipolar;
    // asymmetric ranges like -60..+12 dB volume or -10..+20 dB threshold fill from the minimum.
    const auto bipolar = sMin < 0.0 && sMax > 0.0 && std::abs (sMin + sMax) <= 0.01 * (sMax - sMin);
    const auto zeroProp = bipolar ? torq::jlimit (0.0f, 1.0f, (float) slider.valueToProportionOfLength (0.0)) : 0.0f;

    const auto trackCol = slider.isColourSpecified (torq::Slider::trackColourId)
                              ? slider.findColour (torq::Slider::trackColourId)
                              : findColour (torq::Slider::trackColourId);

    // Inline bar sliders (Track Inspector, Multitrack headers, Mixer pan/width/LFE).
    if (style == torq::Slider::LinearBar || style == torq::Slider::LinearBarVertical)
    {
        const auto r = area.reduced (0.5f);
        const auto barRadius = torq::jmin (radius, r.getHeight() * 0.35f);

        g.setColour (inset.withMultipliedAlpha (alpha));
        g.fillRoundedRectangle (r, barRadius);

        // Subtle recessed inner top shadow.
        g.setGradientFill (torq::ColourGradient (torq::Colours::black.withAlpha ((light ? 0.08f : 0.40f) * alpha), 0.0f, r.getY(),
                                                 torq::Colours::transparentBlack, 0.0f, r.getY() + 4.0f, false));
        g.fillRoundedRectangle (r.withHeight (torq::jmin (4.0f, r.getHeight())), barRadius);

        const auto inner = r.reduced (1.0f);
        const auto usesQuietTrack = trackCol == lineStrong;
        const auto indicatorCol = usesQuietTrack ? accent : trackCol;
        const auto fillAlpha = (usesQuietTrack ? (light ? 0.20f : 0.26f) : (light ? 0.28f : 0.36f)) * alpha;

        if (style == torq::Slider::LinearBarVertical)
        {
            const auto posY = inner.getBottom() - prop * inner.getHeight();
            const auto originY = bipolar ? (inner.getBottom() - zeroProp * inner.getHeight()) : inner.getBottom();

            if (bipolar)
            {
                g.setColour (lineStrong.withAlpha (0.55f * alpha));
                g.fillRect (inner.getX() + 2.0f, originY - 0.5f, inner.getWidth() - 4.0f, 1.0f);
            }

            const auto y0 = torq::jmin (originY, posY), y1 = torq::jmax (originY, posY);

            if (y1 - y0 > 0.5f)
            {
                g.setColour (indicatorCol.withAlpha (fillAlpha));
                g.fillRoundedRectangle ({ inner.getX(), y0, inner.getWidth(), y1 - y0 }, torq::jmax (1.5f, barRadius - 1.0f));
                g.setColour (indicatorCol.withMultipliedAlpha (alpha));
                g.fillRect (inner.getX(), posY - 1.0f, inner.getWidth(), 2.0f);
            }
        }
        else
        {
            const auto posX = inner.getX() + prop * inner.getWidth();
            const auto originX = bipolar ? (inner.getX() + zeroProp * inner.getWidth()) : inner.getX();

            if (bipolar)
            {
                g.setColour (lineStrong.withAlpha (0.55f * alpha));
                g.fillRect (originX - 0.5f, inner.getY() + 2.0f, 1.0f, inner.getHeight() - 4.0f);
            }

            const auto x0 = torq::jmin (originX, posX), x1 = torq::jmax (originX, posX);

            if (x1 - x0 > 0.5f)
            {
                // Draw a clean tonal fill plus a crisp bottom accent bar so center text (e.g. "0.0 dB") stays
                // legible without a bright vertical stripe slicing across the digits on narrow track headers.
                g.setColour (indicatorCol.withAlpha (fillAlpha * (dragging ? 1.15f : 0.85f)));
                g.fillRoundedRectangle ({ x0, inner.getY(), x1 - x0, inner.getHeight() }, torq::jmax (1.5f, barRadius - 1.0f));
                const auto barH = torq::jmin (2.5f, inner.getHeight() * 0.22f);
                g.setColour (indicatorCol.withMultipliedAlpha (alpha));
                g.fillRoundedRectangle ({ x0, inner.getBottom() - barH, x1 - x0, barH }, 1.0f);
                if (dragging || hovered)
                {
                    g.setColour (indicatorCol.withAlpha (0.75f * alpha));
                    g.fillRect (posX - 0.75f, inner.getY(), 1.5f, inner.getHeight());
                }
            }
        }

        g.setColour ((dragging ? accent : hovered ? lineStrong.brighter (0.20f) : line).withMultipliedAlpha (alpha));
        g.drawRoundedRectangle (r, barRadius, 1.0f);

        if (slider.getTextBoxPosition() == torq::Slider::NoTextBox && r.getWidth() >= 20.0f && r.getHeight() >= 12.0f)
        {
            const auto tc = dragging ? accentLight : textStrong;
            g.setColour (tc.withMultipliedAlpha (alpha));
            g.setFont (torq::Font (torq::FontOptions (torq::Font::getDefaultMonospacedFontName(),
                                                      torq::jlimit (9.5f, 11.5f, r.getHeight() * 0.56f), torq::Font::bold)));
            g.drawText (slider.getTextFromValue (slider.getValue()), r.reduced (4.0f, 0.0f), torq::Justification::centred, true);
        }

        return;
    }

    // Vertical console fader (MixerView channels).
    if (style == torq::Slider::LinearVertical)
    {
        const auto cx = area.getCentreX();
        const auto capW = torq::jlimit (14.0f, 24.0f, area.getWidth() - 4.0f);
        const auto capH = torq::jlimit (10.0f, 13.0f, area.getHeight() * 0.14f);
        const auto padY = capH * 0.5f + 2.0f;
        const auto topY = area.getY() + padY;
        const auto botY = torq::jmax (topY + 1.0f, area.getBottom() - padY);
        const auto py = botY - prop * (botY - topY);
        const auto trackW = 6.0f;
        const auto groove = torq::Rectangle<float> (cx - trackW * 0.5f, topY, trackW, botY - topY);

        // Console scale ticks flanking the fader slot.
        if (area.getWidth() >= 20.0f && (botY - topY) >= 40.0f)
        {
            for (int i = 0; i <= 8; ++i)
            {
                const auto ty = topY + (botY - topY) * ((float) i / 8.0f);
                const auto major = (i % 4 == 0);
                const auto tickLen = major ? 4.5f : 2.5f;
                g.setColour (overlay.withAlpha ((major ? 0.22f : 0.11f) * alpha));
                g.fillRect (groove.getX() - 2.0f - tickLen, ty - 0.5f, tickLen, 1.0f);
                g.fillRect (groove.getRight() + 2.0f, ty - 0.5f, tickLen, 1.0f);
            }

            // Emphasized unity (0 dB) or default detent tick on both sides of the slot.
            if (slider.isDoubleClickReturnEnabled() || bipolar)
            {
                const auto detentVal = slider.isDoubleClickReturnEnabled() ? slider.getDoubleClickReturnValue() : 0.0;
                const auto dp = torq::jlimit (0.0f, 1.0f, (float) slider.valueToProportionOfLength (detentVal));
                const auto dy = botY - dp * (botY - topY);
                g.setColour (accentLight.withAlpha (0.65f * alpha));
                g.fillRect (groove.getX() - 7.5f, dy - 0.75f, 5.5f, 1.5f);
                g.fillRect (groove.getRight() + 2.0f, dy - 0.75f, 5.5f, 1.5f);
            }
        }

        // Recessed vertical slot.
        g.setColour (inset.withMultipliedAlpha (alpha));
        g.fillRoundedRectangle (groove, 3.0f);
        g.setColour (torq::Colours::black.withAlpha ((light ? 0.12f : 0.55f) * alpha));
        g.fillRoundedRectangle (groove.withWidth (2.0f), 2.0f);
        g.setColour (line.withMultipliedAlpha (alpha));
        g.drawRoundedRectangle (groove, 3.0f, 1.0f);

        // Two-pass glowing fill from bottom to fader cap.
        if (botY - py > 0.5f)
        {
            const auto fillRect = torq::Rectangle<float> (groove.getX() + 0.5f, py, groove.getWidth() - 1.0f, botY - py);
            g.setColour (trackCol.withAlpha ((active ? 0.30f : 0.18f) * alpha));
            g.fillRoundedRectangle (fillRect.expanded (1.5f, 0.0f), 3.5f);
            g.setGradientFill (torq::ColourGradient (trackCol.interpolatedWith (accentLight, 0.40f).withMultipliedAlpha (alpha),
                                                     cx, py, trackCol.withMultipliedAlpha (alpha), cx, botY, false));
            g.fillRoundedRectangle (fillRect, 2.5f);
        }

        // Machined horizontal console fader cap.
        const auto cap = torq::Rectangle<float> (capW, capH).withCentre ({ cx, py });
        g.setColour (torq::Colours::black.withAlpha ((light ? 0.22f : 0.60f) * alpha));
        g.fillRoundedRectangle (cap.translated (0.0f, 1.5f), 3.0f);

        if (dragging || focused)
        {
            g.setColour (trackCol.withAlpha (0.28f * alpha));
            g.fillRoundedRectangle (cap.expanded (2.0f), 4.5f);
        }

        const auto capTop = light ? torq::Colours::white : (active ? hover.brighter (0.30f) : hover.brighter (0.14f));
        const auto capBot = light ? raised.darker (0.14f) : raised.darker (0.28f);
        g.setGradientFill (torq::ColourGradient (capTop.withMultipliedAlpha (alpha), cx, cap.getY(),
                                                 capBot.withMultipliedAlpha (alpha), cx, cap.getBottom(), false));
        g.fillRoundedRectangle (cap, 3.0f);
        g.setColour (torq::Colours::white.withAlpha ((light ? 0.85f : 0.16f) * alpha));
        g.drawHorizontalLine ((int) std::round (cap.getY() + 1.0f), cap.getX() + 2.5f, cap.getRight() - 2.5f);
        g.setColour ((dragging ? trackCol : hovered ? lineStrong.brighter (0.20f) : lineStrong).withMultipliedAlpha (alpha));
        g.drawRoundedRectangle (cap, 3.0f, 1.0f);

        // Center hairline groove (follows the active palette accent on Console Precision hardware faders).
        const auto grooveLine = active ? accent.brighter (light ? 0.0f : 0.18f) : accent.withAlpha (0.90f);
        g.setColour (grooveLine.withMultipliedAlpha (alpha));
        g.fillRoundedRectangle (cap.getX() + 3.0f, cap.getCentreY() - 0.9f, cap.getWidth() - 6.0f, 1.8f, 0.9f);
        return;
    }

    // Horizontal hardware console slider (EffectDialog, EQ, Multiband, Settings, etc.).
    const auto cy = area.getCentreY();
    const auto capW = torq::jlimit (9.0f, 12.0f, area.getWidth() * 0.08f);
    const auto capH = torq::jlimit (13.0f, 19.0f, area.getHeight() - 4.0f);
    const auto padX = capW * 0.5f + 2.0f;
    const auto leftX = area.getX() + padX;
    const auto rightX = torq::jmax (leftX + 1.0f, area.getRight() - padX);
    const auto trackW = rightX - leftX;
    const auto px = leftX + prop * trackW;
    const auto trackH = torq::jlimit (4.5f, 6.0f, area.getHeight() * 0.24f);
    const auto groove = torq::Rectangle<float> (leftX, cy - trackH * 0.5f, trackW, trackH);

    // Subtle rail ticks along the bottom edge.
    if (area.getHeight() >= 20.0f && trackW >= 48.0f)
    {
        for (int i = 0; i <= 4; ++i)
        {
            const auto tx = leftX + trackW * ((float) i / 4.0f);
            const auto isZeroCenter = bipolar && i == 2 && std::abs (zeroProp - 0.5f) < 0.02f;
            const auto tickH = isZeroCenter ? 4.5f : 3.0f;
            g.setColour (overlay.withAlpha ((isZeroCenter ? 0.30f : 0.14f) * alpha));
            g.fillRect (tx - 0.5f, area.getBottom() - tickH - 0.5f, 1.0f, tickH);
        }
    }

    // Recessed grooved channel.
    g.setColour (inset.withMultipliedAlpha (alpha));
    g.fillRoundedRectangle (groove, trackH * 0.5f);
    g.setColour (torq::Colours::black.withAlpha ((light ? 0.14f : 0.58f) * alpha));
    g.fillRoundedRectangle (groove.withHeight (2.0f), trackH * 0.4f);
    g.setColour (line.withMultipliedAlpha (alpha));
    g.drawRoundedRectangle (groove, trackH * 0.5f, 1.0f);

    // Default-value detent notch (double-click return target) and zero tick for bipolar sliders.
    if (slider.isDoubleClickReturnEnabled())
    {
        const auto dp = torq::jlimit (0.0f, 1.0f, (float) slider.valueToProportionOfLength (slider.getDoubleClickReturnValue()));
        const auto dx = leftX + dp * trackW;
        g.setColour (lineStrong.withAlpha (0.78f * alpha));
        g.fillRoundedRectangle (dx - 1.0f, cy - trackH * 0.5f - 2.5f, 2.0f, trackH + 5.0f, 1.0f);
    }
    else if (bipolar)
    {
        const auto zx = leftX + zeroProp * trackW;
        g.setColour (lineStrong.withAlpha (0.72f * alpha));
        g.fillRoundedRectangle (zx - 0.75f, cy - trackH * 0.5f - 2.0f, 1.5f, trackH + 4.0f, 0.75f);
    }

    // Two-pass glowing accent fill (from zero for bipolar sliders, from left otherwise).
    const auto originX = bipolar ? (leftX + zeroProp * trackW) : leftX;
    const auto fx0 = torq::jmin (originX, px), fx1 = torq::jmax (originX, px);

    if (fx1 - fx0 > 0.5f)
    {
        const auto fillRect = torq::Rectangle<float> (fx0, groove.getY() + 0.5f, fx1 - fx0, groove.getHeight() - 1.0f);
        g.setColour (trackCol.withAlpha ((active ? 0.34f : 0.20f) * alpha));
        g.fillRoundedRectangle (fillRect.expanded (0.0f, 1.5f), trackH * 0.65f);
        const auto leadCol = trackCol.interpolatedWith (accentLight, 0.42f).withMultipliedAlpha (alpha);
        const auto baseCol = trackCol.withMultipliedAlpha (alpha);
        g.setGradientFill (torq::ColourGradient (px >= originX ? baseCol : leadCol, fx0, cy,
                                                 px >= originX ? leadCol : baseCol, fx1, cy, false));
        g.fillRoundedRectangle (fillRect, (groove.getHeight() - 1.0f) * 0.5f);
    }

    // Machined vertical fader cap thumb.
    const auto cap = torq::Rectangle<float> (capW, capH).withCentre ({ px, cy });
    g.setColour (torq::Colours::black.withAlpha ((light ? 0.22f : 0.60f) * alpha));
    g.fillRoundedRectangle (cap.translated (0.0f, 1.5f), 3.0f);

    if (dragging || focused)
    {
        g.setColour (trackCol.withAlpha (0.28f * alpha));
        g.fillRoundedRectangle (cap.expanded (2.0f), 4.5f);
    }

    const auto capTop = light ? torq::Colours::white : (active ? hover.brighter (0.30f) : hover.brighter (0.14f));
    const auto capBot = light ? raised.darker (0.14f) : raised.darker (0.28f);
    g.setGradientFill (torq::ColourGradient (capTop.withMultipliedAlpha (alpha), px, cap.getY(),
                                             capBot.withMultipliedAlpha (alpha), px, cap.getBottom(), false));
    g.fillRoundedRectangle (cap, 3.0f);
    g.setColour (torq::Colours::white.withAlpha ((light ? 0.85f : 0.16f) * alpha));
    g.drawHorizontalLine ((int) std::round (cap.getY() + 1.0f), cap.getX() + 2.0f, cap.getRight() - 2.0f);
    g.setColour ((dragging ? trackCol : hovered ? lineStrong.brighter (0.20f) : lineStrong).withMultipliedAlpha (alpha));
    g.drawRoundedRectangle (cap, 3.0f, 1.0f);

    // Center illuminated hairline.
    const auto lineH = torq::jmax (5.0f, capH * 0.48f);

    if (active)
    {
        g.setColour (trackCol.withAlpha (0.45f * alpha));
        g.fillRoundedRectangle (px - 1.5f, cy - lineH * 0.5f, 3.0f, lineH, 1.0f);
    }

    g.setColour ((active ? accentLight : (light ? text : textStrong)).withMultipliedAlpha (alpha));
    g.fillRoundedRectangle (px - 0.75f, cy - lineH * 0.5f, 1.5f, lineH, 0.75f);

    (void) sliderPos;
}

void LookAndFeel::drawRotarySlider (torq::Graphics& g, int x, int y, int width, int height,
                                    float sliderPosProportional, float rotaryStartAngle,
                                    float rotaryEndAngle, torq::Slider& slider)
{
    const auto bounds = torq::Rectangle<int> (x, y, width, height).toFloat().reduced (2.0f);
    const auto diam = torq::jmin (bounds.getWidth(), bounds.getHeight());

    if (diam < 8.0f)
        return;

    const auto c = bounds.getCentre();
    const auto outer = diam * 0.5f;
    const auto trackW = torq::jlimit (2.2f, 3.6f, outer * 0.16f);
    const auto trackR = outer - trackW * 0.5f;
    const auto bodyR = torq::jmax (3.0f, trackR - trackW - 2.0f);
    const auto light = inUse.light;
    const auto enabled = slider.isEnabled();
    const auto alpha = enabled ? 1.0f : 0.45f;
    const auto active = enabled && (slider.isBeingDragged() || slider.isMouseOver (true));
    const auto fillCol = slider.isColourSpecified (torq::Slider::rotarySliderFillColourId)
                             ? slider.findColour (torq::Slider::rotarySliderFillColourId)
                             : findColour (torq::Slider::rotarySliderFillColourId);

    const auto prop = torq::jlimit (0.0f, 1.0f, sliderPosProportional);
    const auto sweep = rotaryEndAngle - rotaryStartAngle;
    const auto angle = rotaryStartAngle + prop * sweep;
    const auto sMin = slider.getMinimum(), sMax = slider.getMaximum();
    const auto bipolar = sMin < 0.0 && sMax > 0.0 && std::abs (sMin + sMax) <= 0.01 * (sMax - sMin);
    const auto fromAngle = bipolar ? (rotaryStartAngle + (float) slider.valueToProportionOfLength (0.0) * sweep) : rotaryStartAngle;

    torq::Path groove;
    groove.addCentredArc (c.x, c.y, trackR, trackR, 0.0f, rotaryStartAngle, rotaryEndAngle, true);
    const auto miniKnob = diam <= 28.0f;
    g.setColour ((light ? line.withAlpha (0.9f) : (miniKnob ? lineStrong.withAlpha (0.65f) : line.withAlpha (0.85f))).withMultipliedAlpha (alpha));
    g.strokePath (groove, torq::PathStrokeType (trackW, torq::PathStrokeType::curved, torq::PathStrokeType::rounded));

    if (bipolar)
    {
        const auto zeroPt = c.getPointOnCircumference (trackR, fromAngle);
        g.setColour ((std::abs (angle - fromAngle) <= 0.02f ? textStrong : lineStrong).withAlpha (0.85f * alpha));
        g.fillEllipse (torq::Rectangle<float> (2.2f, 2.2f).withCentre (zeroPt));
    }

    if (std::abs (angle - fromAngle) > 0.002f)
    {
        torq::Path valArc;
        valArc.addCentredArc (c.x, c.y, trackR, trackR, 0.0f, torq::jmin (fromAngle, angle), torq::jmax (fromAngle, angle), true);
        g.setColour (fillCol.withAlpha ((active ? 0.34f : 0.22f) * alpha));
        g.strokePath (valArc, torq::PathStrokeType (trackW + 2.8f, torq::PathStrokeType::curved, torq::PathStrokeType::rounded));
        g.setColour (fillCol.withMultipliedAlpha (alpha));
        g.strokePath (valArc, torq::PathStrokeType (trackW, torq::PathStrokeType::curved, torq::PathStrokeType::rounded));
    }

    const auto body = torq::Rectangle<float> (bodyR * 2.0f, bodyR * 2.0f).withCentre (c);
    g.setColour (torq::Colours::black.withAlpha ((light ? 0.14f : 0.45f) * alpha));
    g.fillEllipse (body.translated (0.0f, 1.5f).expanded (0.4f));

    const auto top = light ? torq::Colours::white : (active ? hover.brighter (0.18f) : hover.brighter (0.08f));
    const auto bot = light ? raised.darker (0.12f) : raised.darker (0.34f);
    g.setGradientFill (torq::ColourGradient (top.withMultipliedAlpha (alpha), c.x, body.getY(),
                                             bot.withMultipliedAlpha (alpha), c.x, body.getBottom(), false));
    g.fillEllipse (body);
    g.setColour (torq::Colours::white.withAlpha ((light ? 0.7f : 0.09f) * alpha));
    g.drawEllipse (body.reduced (0.75f), 1.0f);
    g.setColour ((slider.isBeingDragged() ? fillCol : lineStrong.withAlpha (miniKnob ? 0.95f : 0.7f)).withMultipliedAlpha (alpha));
    g.drawEllipse (body, miniKnob ? 1.0f : 0.85f);

    const auto inner = c.getPointOnCircumference (bodyR * 0.32f, angle);
    const auto tip = c.getPointOnCircumference (bodyR - 1.8f, angle);
    g.setColour ((active ? accentLight : textStrong).withMultipliedAlpha (alpha));
    g.drawLine ({ inner, tip }, 1.8f);
}

void LookAndFeel::drawSliderTextBox (torq::Graphics& g, torq::Rectangle<int> bounds, torq::Slider& slider)
{
    const auto r = bounds.toFloat().reduced (0.5f);

    if (r.isEmpty())
        return;

    const auto light = inUse.light;
    const auto alpha = slider.isEnabled() ? 1.0f : 0.45f;
    const auto active = slider.isEnabled() && (slider.isBeingDragged() || slider.isMouseOver (true));

    g.setColour (inset.withMultipliedAlpha (alpha));
    g.fillRoundedRectangle (r, radius);

    g.setGradientFill (torq::ColourGradient (torq::Colours::black.withAlpha ((light ? 0.07f : 0.36f) * alpha), 0.0f, r.getY(),
                                             torq::Colours::transparentBlack, 0.0f, r.getY() + 4.0f, false));
    g.fillRoundedRectangle (r.withHeight (torq::jmin (4.0f, r.getHeight())), radius);

    g.setColour ((active ? accent : line).withMultipliedAlpha (alpha));
    g.drawRoundedRectangle (r, radius, 1.0f);
}

void LookAndFeel::drawComboBox (torq::Graphics& g, int width, int height, bool down, int, int, int, int, torq::ComboBox& box)
{
    const auto r = torq::Rectangle<int> (width, height).toFloat().reduced (0.5f);
    const auto light = inUse.light;
    const auto high = inUse.name == "High Contrast";
    const auto enabled = box.isEnabled();
    const auto alpha = enabled ? 1.0f : 0.45f;
    const auto hovered = box.isMouseOver (true);
    const auto focused = box.hasKeyboardFocus (true);

    const auto baseFill = (hovered ? hover : box.findColour (torq::ComboBox::backgroundColourId)).withMultipliedAlpha (alpha);
    const auto topCol = down ? baseFill.darker (0.06f) : baseFill.brighter (light ? 0.08f : 0.06f);
    const auto botCol = down ? baseFill.brighter (0.03f) : baseFill.darker (light ? 0.04f : 0.10f);

    g.setGradientFill (torq::ColourGradient (topCol, 0.0f, r.getY(), botCol, 0.0f, r.getBottom(), false));
    g.fillRoundedRectangle (r, radius);

    if (r.getHeight() >= 14.0f)
    {
        g.setColour (torq::Colours::white.withAlpha ((light ? 0.60f : 0.08f) * alpha));
        g.drawHorizontalLine ((int) std::round (r.getY() + 1.0f), r.getX() + radius, r.getRight() - radius);
    }

    if (width >= 48)
    {
        g.setColour (line.withAlpha ((light ? 0.55f : 0.70f) * alpha));
        g.drawVerticalLine (width - 24, r.getY() + 4.0f, r.getBottom() - 4.0f);
    }

    const auto border = focused ? accent
                                : hovered ? lineStrong.brighter (0.15f)
                                : (high || light ? box.findColour (torq::ComboBox::outlineColourId)
                                                 : line.interpolatedWith (box.findColour (torq::ComboBox::outlineColourId), 0.65f));
    g.setColour (border.withMultipliedAlpha (alpha));
    g.drawRoundedRectangle (r, radius, focused ? 1.25f : 1.0f);

    // Crisp chevron in the right pocket.
    const auto arrow = torq::Rectangle<float> ((float) width - 22.0f, 0.0f, 18.0f, (float) height).withSizeKeepingCentre (8.5f, 4.5f);
    torq::Path chevron;
    chevron.startNewSubPath (arrow.getX(), arrow.getY());
    chevron.lineTo (arrow.getCentreX(), arrow.getBottom());
    chevron.lineTo (arrow.getRight(), arrow.getY());
    g.setColour ((hovered ? text : box.findColour (torq::ComboBox::arrowColourId)).withAlpha (enabled ? 1.0f : 0.4f));
    g.strokePath (chevron, torq::PathStrokeType (1.6f, torq::PathStrokeType::curved, torq::PathStrokeType::rounded));
}

torq::Font LookAndFeel::getComboBoxFont (torq::ComboBox& box)
{
    return torq::FontOptions (torq::jmin (labelText, (float) box.getHeight() * 0.55f));
}

void LookAndFeel::drawScrollbar (torq::Graphics& g, torq::ScrollBar& bar, int x, int y, int width, int height, bool vertical,
                                 int thumbStart, int thumbSize, bool mouseOver, bool down)
{
    const auto track = bar.findColour (torq::ScrollBar::trackColourId);
    g.setColour (track.isTransparent() ? overlay.withAlpha (0.04f) : track);
    g.fillRect (x, y, width, height);

    if (thumbSize <= 0)
        return;

    auto thumb = vertical ? torq::Rectangle<int> (x, thumbStart, width, thumbSize) : torq::Rectangle<int> (thumbStart, y, thumbSize, height);
    const auto across = (float) (vertical ? width : height);
    const auto thick = mouseOver || down ? across * 0.78f : across * 0.62f;
    const auto shaped = vertical ? thumb.toFloat().withSizeKeepingCentre (thick, torq::jmax (12.0f, (float) thumb.getHeight() - 2.0f))
                                 : thumb.toFloat().withSizeKeepingCentre (torq::jmax (12.0f, (float) thumb.getWidth() - 2.0f), thick);
    const auto colour = bar.findColour (torq::ScrollBar::thumbColourId);
    g.setColour (down ? colour.brighter (0.55f) : mouseOver ? colour.brighter (0.38f) : colour.brighter (0.22f));
    g.fillRoundedRectangle (shaped, thick * 0.5f);
}

void LookAndFeel::drawPopupMenuBackground (torq::Graphics& g, int width, int height)
{
    const auto r = torq::Rectangle<int> (width, height).toFloat();
    const auto bg = findColour (torq::PopupMenu::backgroundColourId);
    const auto light = inUse.light;
    const auto menuRadius = 6.0f;

    g.setGradientFill (torq::ColourGradient (bg.brighter (light ? 0.02f : 0.04f), 0.0f, 0.0f,
                                             bg.darker (light ? 0.02f : 0.04f), 0.0f, r.getBottom(), false));
    g.fillRoundedRectangle (r, menuRadius);

    g.setColour (torq::Colours::white.withAlpha (light ? 0.55f : 0.07f));
    g.drawHorizontalLine (1, menuRadius, r.getRight() - menuRadius);

    g.setColour (lineStrong.withAlpha (light ? 0.90f : 0.78f));
    g.drawRoundedRectangle (r.reduced (0.5f), menuRadius, 1.0f);
}

void LookAndFeel::drawTooltip (torq::Graphics& g, const torq::String& tip, int width, int height)
{
    const auto r = torq::Rectangle<int> (width, height).toFloat();
    const auto bg = findColour (torq::TooltipWindow::backgroundColourId);
    const auto light = inUse.light;
    g.setGradientFill (torq::ColourGradient (bg.brighter (light ? 0.04f : 0.05f), 0.0f, 0.0f,
                                             bg.darker (light ? 0.03f : 0.06f), 0.0f, r.getBottom(), false));
    g.fillRoundedRectangle (r, 5.0f);
    g.setColour (torq::Colours::white.withAlpha (light ? 0.60f : 0.08f));
    g.drawHorizontalLine (1, 5.0f, r.getRight() - 5.0f);
    g.setColour (findColour (torq::TooltipWindow::outlineColourId));
    g.drawRoundedRectangle (r.reduced (0.5f), 5.0f, 1.0f);
    g.setColour (findColour (torq::TooltipWindow::textColourId));
    g.setFont (torq::FontOptions (bodyText));
    g.drawFittedText (tip, torq::Rectangle<int> (width, height).reduced (gap, 4), torq::Justification::centredLeft, 6);
}

torq::Rectangle<int> LookAndFeel::getTooltipBounds (const torq::String& tip, torq::Point<int> screenPos, torq::Rectangle<int> parentArea)
{
    torq::AttributedString s;
    s.append (tip, torq::FontOptions (bodyText), text);
    torq::TextLayout layout;
    layout.createLayoutWithBalancedLineLengths (s, 360.0f);
    const auto w = (int) std::ceil (layout.getWidth()) + gap * 2 + 2;
    const auto h = (int) std::ceil (layout.getHeight()) + 10;

    return torq::Rectangle<int> (screenPos.x > parentArea.getCentreX() ? screenPos.x - (w + 12) : screenPos.x + 24,
                                 screenPos.y > parentArea.getCentreY() ? screenPos.y - (h + 6) : screenPos.y + 6, w, h)
        .constrainedWithin (parentArea);
}

void LookAndFeel::fillTextEditorBackground (torq::Graphics& g, int width, int height, torq::TextEditor& editor)
{
    const auto r = torq::Rectangle<int> (width, height).toFloat();
    g.setColour (editor.findColour (torq::TextEditor::backgroundColourId));
    g.fillRoundedRectangle (r, radius);

    if (r.getHeight() >= 14.0f)
    {
        g.setGradientFill (torq::ColourGradient (torq::Colours::black.withAlpha (inUse.light ? 0.07f : 0.34f), 0.0f, r.getY(),
                                                 torq::Colours::transparentBlack, 0.0f, r.getY() + 3.5f, false));
        g.fillRoundedRectangle (r.withHeight (torq::jmin (3.5f, r.getHeight())), radius);
    }
}

void LookAndFeel::drawTextEditorOutline (torq::Graphics& g, int width, int height, torq::TextEditor& editor)
{
    if (! editor.isEnabled())
        return;

    const auto focused = editor.hasKeyboardFocus (true) && ! editor.isReadOnly();
    const auto r = torq::Rectangle<int> (width, height).toFloat().reduced (0.5f);

    if (focused && ! inUse.light)
    {
        g.setColour (accent.withAlpha (0.20f));
        g.drawRoundedRectangle (r, radius, 2.5f);
    }

    g.setColour (editor.findColour (focused ? torq::TextEditor::focusedOutlineColourId : torq::TextEditor::outlineColourId));
    g.drawRoundedRectangle (r, radius, focused ? 1.5f : 1.0f);
}
}
