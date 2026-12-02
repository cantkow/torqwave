#include "AiDirectPlanner.h"

#include <cmath>
#include <optional>
#include <utility>
#include <vector>

namespace Ai::DirectPlanner
{
namespace
{
    torq::var makeObject (std::initializer_list<std::pair<const char*, torq::var>> fields = {})
    {
        auto* o = new torq::DynamicObject();
        for (const auto& [k, v] : fields)
            o->setProperty (k, v);
        return torq::var (o);
    }

    void setProp (torq::var& obj, const torq::String& key, const torq::var& val)
    {
        if (auto* o = obj.getDynamicObject())
            o->setProperty (torq::Identifier (key), val);
    }

    torq::String unquote (const torq::String& raw)
    {
        auto s = raw.trim();
        if (s.length() >= 2 && ((s.startsWithChar ('"') && s.endsWithChar ('"'))
                             || (s.startsWithChar ('\'') && s.endsWithChar ('\''))))
            s = s.substring (1, s.length() - 1).trim();
        return s;
    }

    bool isWordChar (torq::torq_wchar c) noexcept
    {
        return torq::CharacterFunctions::isLetterOrDigit (c) || c == '_';
    }

    bool isBoundary (const torq::String& s, int index) noexcept
    {
        return index < 0 || index >= s.length() || ! isWordChar (s[index]);
    }

    int findWordIgnoreCase (const torq::String& text, const torq::String& word, int startPos = 0)
    {
        const auto lower = text.toLowerCase();
        const auto target = word.toLowerCase();
        int pos = startPos;

        while (pos >= 0 && pos < lower.length())
        {
            const int found = lower.indexOf (pos, target);
            if (found < 0)
                return -1;

            if (isBoundary (lower, found - 1) && isBoundary (lower, found + target.length()))
                return found;

            pos = found + 1;
        }

        return -1;
    }

    bool startsWithWordIgnoreCase (const torq::String& text, const torq::String& prefix, torq::String& remainder)
    {
        const auto t = text.trim();
        if (! t.startsWithIgnoreCase (prefix))
            return false;

        if (t.length() > prefix.length() && isWordChar (t[prefix.length()]))
            return false;

        remainder = t.substring (prefix.length()).trim();
        return true;
    }

    bool endsWithWordIgnoreCase (const torq::String& text, const torq::String& suffix, torq::String& prefixOut)
    {
        const auto t = text.trim();
        if (! t.endsWithIgnoreCase (suffix))
            return false;

        const int cut = t.length() - suffix.length();
        if (cut > 0 && isWordChar (t[cut - 1]))
            return false;

        prefixOut = t.substring (0, cut).trim();
        return true;
    }

    torq::String stripLeadingArticle (const torq::String& s)
    {
        torq::String rem;
        for (auto* art : { "the", "a", "an" })
            if (startsWithWordIgnoreCase (s, art, rem) && rem.isNotEmpty())
                return rem;
        return s.trim();
    }

    //==============================================================================
    // Tool schema introspection (keeps emitted arguments aligned with live tool schemas).
    torq::var findToolParamsSchema (const torq::var& toolDefs, const torq::String& toolName)
    {
        if (auto* defs = toolDefs.getArray())
        {
            for (const auto& entry : *defs)
            {
                const auto& fn = entry.hasProperty ("function") ? entry["function"] : entry;
                if (fn["name"].toString() == toolName)
                    return fn["parameters"];
            }
        }
        return {};
    }

    bool hasTool (const torq::var& toolDefs, const torq::String& toolName)
    {
        return findToolParamsSchema (toolDefs, toolName).isObject();
    }

    torq::String pickProperty (const torq::var& paramsSchema, std::initializer_list<const char*> candidates)
    {
        if (paramsSchema.isObject())
        {
            const auto& props = paramsSchema["properties"];
            if (props.isObject())
            {
                for (auto* name : candidates)
                    if (props.hasProperty (name))
                        return name;
            }
        }
        return candidates.size() > 0 ? torq::String (*candidates.begin()) : torq::String();
    }

    torq::String propertyType (const torq::var& paramsSchema, const torq::String& propName)
    {
        if (paramsSchema.isObject())
        {
            const auto& props = paramsSchema["properties"];
            if (props.isObject() && props.hasProperty (propName))
                return props[propName]["type"].toString().toLowerCase();
        }
        return {};
    }

    torq::String matchEnumValue (const torq::var& paramsSchema, const torq::String& propName, const torq::String& wanted)
    {
        if (paramsSchema.isObject())
        {
            const auto& props = paramsSchema["properties"];
            if (props.isObject() && props.hasProperty (propName))
            {
                if (auto* enums = props[propName]["enum"].getArray())
                {
                    for (const auto& item : *enums)
                        if (item.toString().equalsIgnoreCase (wanted))
                            return item.toString();
                    return {};
                }
            }
        }
        return wanted;
    }

    bool enumAllows (const torq::var& paramsSchema, const torq::String& propName, const torq::String& wanted)
    {
        if (! paramsSchema.isObject())
            return false;

        const auto& props = paramsSchema["properties"];
        if (! props.isObject() || ! props.hasProperty (propName))
            return false;

        if (auto* enums = props[propName]["enum"].getArray())
        {
            for (const auto& item : *enums)
                if (item.toString().equalsIgnoreCase (wanted))
                    return true;
            return false;
        }
        return true;
    }

    //==============================================================================
    // Numeric and time extraction helpers.
    std::optional<double> parseNumberAt (const torq::String& text, int pos, int& endPos)
    {
        if (pos < 0 || pos >= text.length())
            return std::nullopt;

        int i = pos;
        if (text[i] == '+' || text[i] == '-')
            ++i;

        bool hasDigit = false;
        while (i < text.length() && torq::CharacterFunctions::isDigit (text[i]))
        {
            hasDigit = true;
            ++i;
        }

        if (i < text.length() && text[i] == '.')
        {
            ++i;
            while (i < text.length() && torq::CharacterFunctions::isDigit (text[i]))
            {
                hasDigit = true;
                ++i;
            }
        }

        if (! hasDigit)
            return std::nullopt;

        const double v = text.substring (pos, i).getDoubleValue();
        if (! std::isfinite (v))
            return std::nullopt;

        endPos = i;
        return v;
    }

    struct NumberMatch
    {
        double value = 0.0;
        torq::String unit;
        int start = 0;
        int end = 0;
    };

    std::optional<NumberMatch> findNumberWithUnit (const torq::String& text, std::initializer_list<const char*> units)
    {
        const auto lower = text.toLowerCase();

        for (int i = 0; i < lower.length(); ++i)
        {
            const auto c = lower[i];
            if (! (torq::CharacterFunctions::isDigit (c) || c == '+' || c == '-' || c == '.'))
                continue;

            if (i > 0 && isWordChar (lower[i - 1]))
                continue;

            int numEnd = i;
            const auto num = parseNumberAt (lower, i, numEnd);
            if (! num)
                continue;

            int unitStart = numEnd;
            while (unitStart < lower.length() && torq::CharacterFunctions::isWhitespace (lower[unitStart]))
                ++unitStart;

            for (auto* u : units)
            {
                const torq::String unitStr (u);
                if (lower.substring (unitStart).startsWith (unitStr))
                {
                    const int unitEnd = unitStart + unitStr.length();
                    const bool unitIsSymbol = unitStr == "%";
                    if (unitIsSymbol || isBoundary (lower, unitEnd))
                        return NumberMatch { *num, unitStr, i, unitEnd };
                }
            }
        }

        return std::nullopt;
    }

    std::optional<NumberMatch> findFirstNumber (const torq::String& text)
    {
        for (int i = 0; i < text.length(); ++i)
        {
            const auto c = text[i];
            if (! (torq::CharacterFunctions::isDigit (c) || c == '+' || c == '-' || c == '.'))
                continue;
            if (i > 0 && isWordChar (text[i - 1]))
                continue;

            int endPos = i;
            if (const auto v = parseNumberAt (text, i, endPos))
            {
                if (endPos < text.length() && torq::CharacterFunctions::isLetter (text[endPos]))
                {
                    // Check if immediately followed by a recognized unit, otherwise keep scanning.
                    const auto tail = text.substring (endPos).toLowerCase();
                    if (! (tail.startsWith ("db") || tail.startsWith ("lufs") || tail.startsWith ("hz")
                        || tail.startsWith ("khz") || tail.startsWith ("ms") || tail.startsWith ("s")
                        || tail.startsWith ("bpm")))
                        continue;
                }
                return NumberMatch { *v, {}, i, endPos };
            }
        }
        return std::nullopt;
    }

    std::optional<double> parseDurationSeconds (const torq::String& text)
    {
        if (const auto m = findNumberWithUnit (text, { "milliseconds", "millisecond", "msecs", "msec", "ms" }))
            return m->value * 0.001;
        if (const auto m = findNumberWithUnit (text, { "seconds", "second", "secs", "sec", "s" }))
            return m->value;
        return std::nullopt;
    }

    std::optional<double> parseTimeSeconds (const torq::String& raw)
    {
        auto s = raw.trim();
        if (s.isEmpty())
            return std::nullopt;

        // mm:ss or mm:ss.sss
        const int colon = s.indexOfChar (':');
        if (colon > 0)
        {
            int minsEnd = 0, secsEnd = 0;
            const auto mins = parseNumberAt (s, 0, minsEnd);
            const auto secs = parseNumberAt (s, colon + 1, secsEnd);
            if (mins && secs && minsEnd == colon && *mins >= 0.0 && *secs >= 0.0)
                return (*mins) * 60.0 + *secs;
        }

        if (const auto dur = parseDurationSeconds (s))
            return dur;

        int endPos = 0;
        if (const auto bare = parseNumberAt (s, 0, endPos))
            if (s.substring (endPos).trim().isEmpty())
                return bare;

        return std::nullopt;
    }

    //==============================================================================
    // Compound sentence splitter preserving phrases like "fade in and out", "50 and 60 Hz",
    // "open Score / Notation", and quoted strings.
    bool isProtectedAnd (const torq::String& text, int andStart, int andLen)
    {
        const auto left = text.substring (0, andStart).trimEnd().toLowerCase();
        const auto right = text.substring (andStart + andLen).trimStart().toLowerCase();

        // Preserve "fade in and out ..."
        if (left.endsWith ("fade in") && (right == "out" || right.startsWith ("out ")))
            return true;

        // Preserve "leading and trailing" (e.g. "trim leading and trailing silence")
        if (left.endsWith ("leading") && (right == "trailing" || right.startsWith ("trailing ")))
            return true;

        // Preserve "50 and 60 Hz"
        if (! left.isEmpty() && torq::CharacterFunctions::isDigit (left.getLastCharacter()))
        {
            int numEnd = 0;
            if (parseNumberAt (right, 0, numEnd))
            {
                const auto afterNum = right.substring (numEnd).trimStart();
                if (afterNum.startsWith ("hz") || afterNum.startsWith ("khz"))
                    return true;
            }
        }

        return false;
    }

    torq::StringArray splitClauses (const torq::String& raw)
    {
        torq::StringArray clauses;
        auto pushClause = [&clauses] (torq::String piece)
        {
            piece = piece.trim();
            while (piece.endsWithChar ('.') || piece.endsWithChar ('!'))
                piece = piece.dropLastCharacters (1).trim();

            torq::String rem;
            if (startsWithWordIgnoreCase (piece, "please", rem) && rem.isNotEmpty())
                piece = rem;

            if (piece.isNotEmpty())
                clauses.add (piece);
        };

        const auto s = raw.trim();
        const int n = s.length();
        int segStart = 0;
        torq::torq_wchar quote = 0;

        for (int i = 0; i < n; ++i)
        {
            const auto ch = s[i];
            if (quote != 0)
            {
                if (ch == quote)
                    quote = 0;
                continue;
            }

            if (ch == '"' || ch == '\'')
            {
                quote = ch;
                continue;
            }

            if (ch == ';' || ch == '\n' || ch == '\r')
            {
                pushClause (s.substring (segStart, i));
                segStart = i + 1;
                continue;
            }

            const auto rest = s.substring (i);

            // Multi-word separators first.
            if (rest.startsWithIgnoreCase (", and then ") && isBoundary (s, i + 11))
            {
                pushClause (s.substring (segStart, i));
                i += 10;
                segStart = i + 1;
                continue;
            }

            if (rest.startsWithIgnoreCase (", then "))
            {
                pushClause (s.substring (segStart, i));
                i += 6;
                segStart = i + 1;
                continue;
            }

            if (rest.startsWithIgnoreCase (", and "))
            {
                if (! isProtectedAnd (s, i, 6))
                {
                    pushClause (s.substring (segStart, i));
                    i += 5;
                    segStart = i + 1;
                    continue;
                }
            }

            if (ch == ',' && i + 1 < n && torq::CharacterFunctions::isWhitespace (s[i + 1]))
            {
                pushClause (s.substring (segStart, i));
                segStart = i + 1;
                continue;
            }

            if (i > 0 && torq::CharacterFunctions::isWhitespace (s[i - 1]))
            {
                if (rest.startsWithIgnoreCase ("and then ") && ! isProtectedAnd (s, i - 1, 10))
                {
                    pushClause (s.substring (segStart, i));
                    i += 8;
                    segStart = i + 1;
                    continue;
                }

                if (rest.startsWithIgnoreCase ("then "))
                {
                    pushClause (s.substring (segStart, i));
                    i += 4;
                    segStart = i + 1;
                    continue;
                }

                if (rest.startsWithIgnoreCase ("and ") && ! isProtectedAnd (s, i - 1, 5))
                {
                    pushClause (s.substring (segStart, i));
                    i += 3;
                    segStart = i + 1;
                    continue;
                }
            }
        }

        pushClause (s.substring (segStart));
        return clauses;
    }

    bool looksLikeQuestionOrCreativePrompt (const torq::String& clause)
    {
        const auto t = clause.trim();
        if (t.endsWithChar ('?'))
            return true;

        torq::String rem;
        for (auto* q : { "how", "why", "where", "when", "what", "who", "explain", "describe", "suggest", "recommend" })
            if (startsWithWordIgnoreCase (t, q, rem))
                return true;

        return false;
    }

    //==============================================================================
    // Tool invocation + session state lookup via workspace.run().
    enum class ClauseOutcome
    {
        unmatched,
        succeeded,
        failed
    };

    struct ExecContext
    {
        Workspace& ws;
        torq::var toolDefs;
        torq::StringArray summaries;
        torq::StringArray errors;

        bool call (const torq::String& tool, const torq::var& argsObj, torq::var& resultOut)
        {
            const auto json = torq::JSON::toString (argsObj, true);
            const auto raw = ws.run (tool, json);
            resultOut = {};
            torq::JSON::parse (raw, resultOut);

            const bool ok = resultOut.isObject()
                            && ((resultOut.hasProperty ("ok") && (bool) resultOut["ok"])
                                || (! resultOut.hasProperty ("ok") && ! resultOut.hasProperty ("error")));

            if (! ok)
            {
                const auto err = resultOut.isObject() ? resultOut["error"].toString() : torq::String ("Command failed.");
                if (err.isNotEmpty())
                    errors.add (err);
            }
            return ok;
        }

        torq::var fetchSession()
        {
            torq::var res;
            call ("get_session", makeObject(), res);
            return res;
        }

        torq::var resolveTrackRef (const torq::String& raw)
        {
            const auto cleaned = unquote (raw);
            if (cleaned.isEmpty())
                return {};

            const auto session = fetchSession();
            auto* tracks = session["tracks"].getArray();

            auto matchInTracks = [tracks] (const torq::String& candidate) -> std::optional<torq::String>
            {
                if (tracks == nullptr || candidate.isEmpty())
                    return std::nullopt;
                for (const auto& t : *tracks)
                    if (t["name"].toString().equalsIgnoreCase (candidate))
                        return t["name"].toString();
                return std::nullopt;
            };

            if (const auto exact = matchInTracks (cleaned))
                return *exact;

            const auto noArticle = stripLeadingArticle (cleaned);
            if (const auto exact = matchInTracks (noArticle))
                return *exact;

            torq::String afterTrack;
            if (startsWithWordIgnoreCase (noArticle, "track", afterTrack) && afterTrack.isNotEmpty())
            {
                if (const auto exact = matchInTracks (afterTrack))
                    return *exact;
                if (afterTrack.containsOnly ("0123456789"))
                    return afterTrack.getIntValue();
                return afterTrack;
            }

            torq::String beforeSuffix;
            if (endsWithWordIgnoreCase (noArticle, "track", beforeSuffix) && beforeSuffix.isNotEmpty())
                if (const auto exact = matchInTracks (beforeSuffix))
                    return *exact;

            if (endsWithWordIgnoreCase (noArticle, "bus", beforeSuffix) && beforeSuffix.isNotEmpty())
                if (const auto exact = matchInTracks (beforeSuffix))
                    return *exact;

            if (noArticle.containsOnly ("0123456789"))
                return noArticle.getIntValue();

            return noArticle;
        }

        std::optional<double> trackVolumeDb (const torq::var& trackRef)
        {
            const auto session = fetchSession();
            auto* tracks = session["tracks"].getArray();
            if (tracks == nullptr)
                return std::nullopt;

            for (const auto& t : *tracks)
            {
                if (trackRef.isInt() || trackRef.isInt64())
                {
                    if ((int) t["number"] == (int) trackRef)
                        return (double) t["volume"];
                }
                else if (t["name"].toString().equalsIgnoreCase (trackRef.toString()))
                {
                    return (double) t["volume"];
                }
            }
            return std::nullopt;
        }

        torq::var firstDrumOrInstrumentTrack()
        {
            const auto session = fetchSession();
            auto* tracks = session["tracks"].getArray();
            if (tracks == nullptr)
                return {};

            torq::var firstInstrument;
            for (const auto& t : *tracks)
            {
                if (t["kind"].toString().equalsIgnoreCase ("instrument"))
                {
                    const auto name = t["name"].toString();
                    if (name.containsIgnoreCase ("drum") || name.containsIgnoreCase ("kick") || name.containsIgnoreCase ("perc"))
                        return name;
                    if (firstInstrument.isVoid())
                        firstInstrument = name;
                }
            }
            return firstInstrument;
        }
    };

    torq::String resolveBuiltInEffectName (const torq::String& raw)
    {
        auto key = stripLeadingArticle (unquote (raw)).toLowerCase().trim();
        if (key.endsWith (" effect") || key.endsWith (" plugin") || key.endsWith (" plug-in"))
            key = key.upToLastOccurrenceOf (" ", false, false).trim();

        if (key == "parametric eq" || key == "eq" || key == "equalizer" || key == "equaliser")
            return "Parametric EQ";
        if (key == "dynamic eq")
            return "Dynamic EQ";
        if (key == "graphic eq 31" || key == "31-band graphic eq" || key == "31 band graphic eq" || key == "graphic eq (31 bands)")
            return "Graphic EQ (31 Bands)";
        if (key == "graphic eq" || key == "graphic eq 10" || key == "10-band graphic eq" || key == "10 band graphic eq" || key == "graphic eq (10 bands)")
            return "Graphic EQ (10 Bands)";
        if (key == "multiband compressor" || key == "multiband comp" || key == "multiband")
            return "Multiband Compressor";
        if (key == "compressor" || key == "comp")
            return "Compressor";
        if (key == "limiter")
            return "Limiter";
        if (key == "maximizer" || key == "maximiser")
            return "Maximizer";
        if (key == "de-esser" || key == "deesser" || key == "de esser")
            return "De-esser";
        if (key == "transient shaper")
            return "Transient Shaper";
        if (key == "convolution reverb" || key == "convolver")
            return "Convolution Reverb";
        if (key == "reverb" || key == "verb")
            return "Reverb";
        if (key == "shimmer delay")
            return "Shimmer Delay";
        if (key == "delay" || key == "echo")
            return "Delay";
        if (key == "chorus")
            return "Chorus";
        if (key == "flanger")
            return "Flanger";
        if (key == "phaser")
            return "Phaser";
        if (key == "distortion" || key == "overdrive" || key == "saturation")
            return "Distortion";
        if (key == "exciter")
            return "Exciter";
        if (key == "noise gate" || key == "gate")
            return "Noise Gate";
        if (key == "auto-filter" || key == "auto filter" || key == "autofilter" || key == "filter")
            return "Auto-Filter";
        if (key == "tremolo" || key == "auto-pan" || key == "tremolo & auto-pan")
            return "Tremolo & Auto-Pan";
        if (key == "volume shaper")
            return "Volume Shaper";
        if (key == "frequency shifter")
            return "Frequency Shifter";
        if (key == "vocoder")
            return "Vocoder";
        if (key == "spectral freeze")
            return "Spectral Freeze";
        if (key == "multiband stereo width" || key == "stereo width")
            return "Multiband Stereo Width";

        return {};
    }

    //==============================================================================
    // Panel commands (File & Session).
    ClauseOutcome tryPanelCommand (ExecContext& ctx, const torq::String& clause)
    {
        bool show = true;
        torq::String target;

        if (startsWithWordIgnoreCase (clause, "open", target)
            || startsWithWordIgnoreCase (clause, "show", target)
            || startsWithWordIgnoreCase (clause, "display", target))
        {
            show = true;
        }
        else if (startsWithWordIgnoreCase (clause, "hide", target)
                 || startsWithWordIgnoreCase (clause, "close", target))
        {
            show = false;
        }
        else
        {
            return ClauseOutcome::unmatched;
        }

        if (target.isEmpty())
            return ClauseOutcome::unmatched;

        auto tryResolve = [] (const torq::String& rawName)
        {
            auto cand = unquote (rawName);
            auto res = Workspace::resolvePanelName (cand);
            if (res.first.isNotEmpty())
                return res;

            cand = stripLeadingArticle (cand);
            res = Workspace::resolvePanelName (cand);
            if (res.first.isNotEmpty())
                return res;

            torq::String stripped;
            for (auto* suffix : { "panel", "window", "view", "dialog", "tab" })
            {
                if (endsWithWordIgnoreCase (cand, suffix, stripped) && stripped.isNotEmpty())
                {
                    res = Workspace::resolvePanelName (stripped);
                    if (res.first.isNotEmpty())
                        return res;
                }
            }
            return std::pair<torq::String, torq::String> {};
        };

        const auto [panelId, title] = tryResolve (target);
        if (panelId.isEmpty())
            return ClauseOutcome::unmatched;

        torq::var result;
        if (! ctx.call ("open_panel", makeObject ({ { "panel", panelId }, { "show", show } }), result))
            return ClauseOutcome::failed;

        ctx.summaries.add ((show ? "Show " : "Hide ") + title);
        return ClauseOutcome::succeeded;
    }

    //==============================================================================
    // File mode commands.
    ClauseOutcome tryFileCommand (ExecContext& ctx, const torq::String& clause)
    {
        const auto lower = clause.toLowerCase();
        torq::String rem;

        // 1. Loudness normalization: "normalize to -14 LUFS", "loudness -16 LUFS", "match loudness -14 lufs"
        if (findWordIgnoreCase (lower, "lufs") >= 0
            && (lower.contains ("normali") || lower.contains ("loudness")))
        {
            const auto target = findNumberWithUnit (clause, { "lufs" });
            if (! target)
                return ClauseOutcome::unmatched;

            auto settings = makeObject ({ { "target", target->value } });
            if (const auto ceil = findNumberWithUnit (clause, { "dbtp" }))
                setProp (settings, "ceiling", ceil->value);

            torq::var res;
            if (! ctx.call ("edit", makeObject ({ { "kind", "matchLoudness" }, { "settings", settings } }), res))
                return ClauseOutcome::failed;

            ctx.summaries.add (res["step"].toString().isNotEmpty() ? res["step"].toString()
                                                                    : "Match loudness to " + torq::String (target->value, 1) + " LUFS");
            return ClauseOutcome::succeeded;
        }

        // 2. Peak normalization: "normalize to -1 dB", "normalize"
        if (startsWithWordIgnoreCase (clause, "normalize", rem) || startsWithWordIgnoreCase (clause, "normalise", rem))
        {
            double db = -1.0;
            if (const auto m = findNumberWithUnit (clause, { "dbfs", "dbtp", "db" }))
                db = m->value;
            else if (rem.isNotEmpty())
            {
                if (const auto bare = findFirstNumber (rem))
                    db = bare->value;
            }

            torq::var res;
            if (! ctx.call ("edit", makeObject ({ { "kind", "normalize" }, { "settings", makeObject ({ { "db", db } }) } }), res))
                return ClauseOutcome::failed;

            ctx.summaries.add (res["step"].toString().isNotEmpty() ? res["step"].toString()
                                                                    : "Normalize to " + torq::String (db, 1) + " dB");
            return ClauseOutcome::succeeded;
        }

        // 3. Gain adjustment: "gain +3 dB", "louder by 3 dB", "quieter by 2 dB", "reduce volume by 4 dB"
        {
            std::optional<double> gainDb;
            const auto dbMatch = findNumberWithUnit (clause, { "db", "dbfs" });

            if (startsWithWordIgnoreCase (clause, "gain", rem) || startsWithWordIgnoreCase (clause, "set gain", rem))
            {
                if (dbMatch)
                    gainDb = dbMatch->value;
                else if (const auto bare = findFirstNumber (rem))
                    gainDb = bare->value;
            }
            else if (dbMatch && (lower.contains ("louder") || lower.contains ("boost")
                              || lower.contains ("raise volume") || lower.contains ("increase volume")
                              || lower.contains ("increase gain") || lower.contains ("turn up")))
            {
                gainDb = std::abs (dbMatch->value);
            }
            else if (dbMatch && (lower.contains ("quieter") || lower.contains ("reduce volume")
                              || lower.contains ("reduce gain") || lower.contains ("lower volume")
                              || lower.contains ("decrease volume") || lower.contains ("attenuate")
                              || lower.contains ("turn down") || startsWithWordIgnoreCase (clause, "cut", rem)))
            {
                gainDb = -std::abs (dbMatch->value);
            }

            if (gainDb)
            {
                torq::var res;
                if (! ctx.call ("edit", makeObject ({ { "kind", "gain" }, { "settings", makeObject ({ { "db", *gainDb } }) } }), res))
                    return ClauseOutcome::failed;

                ctx.summaries.add (res["step"].toString().isNotEmpty() ? res["step"].toString()
                                                                        : "Gain " + torq::String (*gainDb, 1) + " dB");
                return ClauseOutcome::succeeded;
            }
        }

        // 4. Fade in / Fade out / Fade in and out
        if (startsWithWordIgnoreCase (clause, "fade", rem))
        {
            const bool hasIn = findWordIgnoreCase (rem, "in") >= 0;
            const bool hasOut = findWordIgnoreCase (rem, "out") >= 0;
            if (! hasIn && ! hasOut)
                return ClauseOutcome::unmatched;

            const auto duration = parseDurationSeconds (rem);
            torq::String shape;
            if (lower.contains ("linear"))              shape = "linear";
            else if (lower.contains ("equal-power") || lower.contains ("equal power")) shape = "equal-power";
            else if (lower.contains ("s-curve") || lower.contains ("scurve"))          shape = "s-curve";
            else if (findWordIgnoreCase (lower, "slow") >= 0)                          shape = "slow";
            else if (findWordIgnoreCase (lower, "fast") >= 0)                          shape = "fast";

            auto runFade = [&] (const char* dir)
            {
                auto args = makeObject ({ { "direction", dir } });
                if (duration)
                    setProp (args, "seconds", *duration);
                if (shape.isNotEmpty())
                    setProp (args, "shape", shape);

                torq::var res;
                if (! ctx.call ("fade", args, res))
                    return false;
                if (const auto s = res["step"].toString(); s.isNotEmpty())
                    ctx.summaries.add (s);
                return true;
            };

            if (hasIn && ! runFade ("in"))
                return ClauseOutcome::failed;
            if (hasOut && ! runFade ("out"))
                return ClauseOutcome::failed;

            return ClauseOutcome::succeeded;
        }

        // 5. Trim silence
        if (lower.contains ("trim silence") || lower.contains ("trim leading and trailing silence")
            || lower.contains ("remove silence from ends"))
        {
            auto args = makeObject();
            if (const auto db = findNumberWithUnit (clause, { "dbfs", "db" }))
                setProp (args, "threshold_db", db->value);

            torq::var res;
            if (! ctx.call ("trim_silence", args, res))
                return ClauseOutcome::failed;

            const auto step = res["step"].toString();
            const auto notes = res["notes"].toString();
            ctx.summaries.add (step.isNotEmpty() ? step : (notes.isNotEmpty() ? "Trim silence: " + notes : torq::String ("Trim silence")));
            return ClauseOutcome::succeeded;
        }

        // 6. Remove hum ("remove 60 Hz hum", "remove 50 Hz hum", "remove 50 and 60 Hz hum", "remove hum", "dehum")
        if ((lower.contains ("hum") && (lower.contains ("remove") || lower.contains ("notch") || lower.contains ("fix") || lower.contains ("clean")))
            || lower == "dehum" || lower == "de-hum")
        {
            std::vector<double> freqs;
            if (findWordIgnoreCase (lower, "50") >= 0 && lower.contains ("50 and 60"))
            {
                freqs.push_back (50.0);
                freqs.push_back (60.0);
            }
            else if (const auto hz = findNumberWithUnit (clause, { "hz" }))
            {
                freqs.push_back (hz->value);
            }
            else
            {
                freqs.push_back (50.0);
            }

            for (double f : freqs)
            {
                torq::var res;
                if (! ctx.call ("edit", makeObject ({ { "kind", "removeHum" }, { "settings", makeObject ({ { "frequency", f } }) } }), res))
                    return ClauseOutcome::failed;
                if (const auto s = res["step"].toString(); s.isNotEmpty())
                    ctx.summaries.add (s);
            }
            return ClauseOutcome::succeeded;
        }

        // 7. Denoise / adaptive noise reduction
        if (lower == "denoise" || lower == "de-noise" || lower == "adaptive denoise"
            || lower.contains ("reduce noise") || lower.contains ("adaptive noise reduction")
            || lower == "noise reduction" || lower.contains ("denoise "))
        {
            auto args = makeObject ({ { "kind", "adaptiveDenoise" } });
            if (const auto db = findNumberWithUnit (clause, { "db" }))
                setProp (args, "settings", makeObject ({ { "reduction", std::abs (db->value) } }));

            torq::var res;
            if (! ctx.call ("edit", args, res))
                return ClauseOutcome::failed;

            ctx.summaries.add (res["step"].toString().isNotEmpty() ? res["step"].toString() : torq::String ("Adaptive noise reduction"));
            return ClauseOutcome::succeeded;
        }

        // 8. Repair clipping / declip
        if (lower == "declip" || lower == "de-clip" || lower.contains ("repair clipping") || lower.contains ("fix clipping"))
        {
            torq::var res;
            if (! ctx.call ("edit", makeObject ({ { "kind", "declip" } }), res))
                return ClauseOutcome::failed;

            const auto step = res["step"].toString();
            const auto notes = res["notes"].toString();
            ctx.summaries.add (step.isNotEmpty() ? step : (notes.isNotEmpty() ? "Repair clipping: " + notes : torq::String ("Repair clipping")));
            return ClauseOutcome::succeeded;
        }

        // 9. Declick / remove clicks / mouth declick
        if (lower == "declick" || lower == "de-click" || lower.contains ("mouth declick") || lower.contains ("mouth de-click")
            || lower.contains ("remove clicks") || lower.contains ("remove mouth clicks") || lower.contains ("click repair"))
        {
            auto args = makeObject ({ { "kind", "clickRepair" } });
            if (lower.contains ("mouth") || lower.contains ("voice") || lower.contains ("speech"))
                setProp (args, "settings", makeObject ({ { "voice", 1 } }));

            torq::var res;
            if (! ctx.call ("edit", args, res))
                return ClauseOutcome::failed;

            const auto step = res["step"].toString();
            const auto notes = res["notes"].toString();
            ctx.summaries.add (step.isNotEmpty() ? step : (notes.isNotEmpty() ? "Click repair: " + notes : torq::String ("Click repair")));
            return ClauseOutcome::succeeded;
        }

        // 10. Reverse
        if (lower == "reverse" || lower == "reverse audio" || lower == "reverse selection" || lower == "play backwards")
        {
            torq::var res;
            if (! ctx.call ("edit", makeObject ({ { "kind", "reverse" } }), res))
                return ClauseOutcome::failed;

            ctx.summaries.add (res["step"].toString().isNotEmpty() ? res["step"].toString() : torq::String ("Reverse"));
            return ClauseOutcome::succeeded;
        }

        // 11. Silence / mute selection
        if (lower == "silence" || lower == "silence selection" || lower == "mute selection"
            || startsWithWordIgnoreCase (clause, "silence from", rem))
        {
            auto args = makeObject();
            if (startsWithWordIgnoreCase (clause, "silence from", rem))
            {
                const int toIdx = findWordIgnoreCase (rem, "to");
                if (toIdx < 0)
                    return ClauseOutcome::unmatched;
                const auto a = parseTimeSeconds (rem.substring (0, toIdx));
                const auto b = parseTimeSeconds (rem.substring (toIdx + 2));
                if (! a || ! b)
                    return ClauseOutcome::unmatched;
                setProp (args, "start", *a);
                setProp (args, "end", *b);
            }

            torq::var res;
            if (! ctx.call ("silence", args, res))
                return ClauseOutcome::failed;

            ctx.summaries.add (res["step"].toString().isNotEmpty() ? res["step"].toString() : torq::String ("Silence"));
            return ClauseOutcome::succeeded;
        }

        // 12. Crop
        if (lower == "crop" || lower == "crop selection" || lower == "crop to selection"
            || startsWithWordIgnoreCase (clause, "crop from", rem))
        {
            auto args = makeObject();
            if (startsWithWordIgnoreCase (clause, "crop from", rem))
            {
                const int toIdx = findWordIgnoreCase (rem, "to");
                if (toIdx < 0)
                    return ClauseOutcome::unmatched;
                const auto a = parseTimeSeconds (rem.substring (0, toIdx));
                const auto b = parseTimeSeconds (rem.substring (toIdx + 2));
                if (! a || ! b)
                    return ClauseOutcome::unmatched;
                setProp (args, "start", *a);
                setProp (args, "end", *b);
            }

            torq::var res;
            if (! ctx.call ("crop", args, res))
                return ClauseOutcome::failed;

            ctx.summaries.add (res["step"].toString().isNotEmpty() ? res["step"].toString() : torq::String ("Crop"));
            return ClauseOutcome::succeeded;
        }

        // 13. Add marker / Add region
        if (startsWithWordIgnoreCase (clause, "add marker", rem) || startsWithWordIgnoreCase (clause, "marker", rem))
        {
            torq::String name;
            std::optional<double> startSec;

            if (const int atIdx = findWordIgnoreCase (rem, "at"); atIdx >= 0)
            {
                const auto beforeAt = unquote (rem.substring (0, atIdx));
                const auto afterAt = rem.substring (atIdx + 2).trim();

                if (beforeAt.isNotEmpty())
                {
                    name = beforeAt;
                    startSec = parseTimeSeconds (afterAt);
                }
                else
                {
                    int nameIdx = findWordIgnoreCase (afterAt, "named");
                    int kwLen = 5;
                    if (nameIdx < 0)
                    {
                        nameIdx = findWordIgnoreCase (afterAt, "called");
                        kwLen = 6;
                    }
                    if (nameIdx >= 0)
                    {
                        startSec = parseTimeSeconds (afterAt.substring (0, nameIdx));
                        name = unquote (afterAt.substring (nameIdx + kwLen));
                    }
                    else
                    {
                        startSec = parseTimeSeconds (afterAt);
                    }
                }
            }

            if (! startSec)
                return ClauseOutcome::unmatched;

            auto args = makeObject ({ { "start", *startSec } });
            if (name.isNotEmpty())
                setProp (args, "name", name);

            torq::var res;
            if (! ctx.call ("add_marker", args, res))
                return ClauseOutcome::failed;

            ctx.summaries.add (res["step"].toString().isNotEmpty() ? res["step"].toString() : torq::String ("Add marker"));
            return ClauseOutcome::succeeded;
        }

        if (startsWithWordIgnoreCase (clause, "add region", rem) || startsWithWordIgnoreCase (clause, "region", rem))
        {
            const int fromIdx = findWordIgnoreCase (rem, "from");
            if (fromIdx < 0)
                return ClauseOutcome::unmatched;

            torq::String name = unquote (rem.substring (0, fromIdx));
            auto afterFrom = rem.substring (fromIdx + 4).trim();

            if (name.isEmpty())
            {
                int nameIdx = findWordIgnoreCase (afterFrom, "named");
                int kwLen = 5;
                if (nameIdx < 0)
                {
                    nameIdx = findWordIgnoreCase (afterFrom, "called");
                    kwLen = 6;
                }
                if (nameIdx >= 0)
                {
                    name = unquote (afterFrom.substring (nameIdx + kwLen));
                    afterFrom = afterFrom.substring (0, nameIdx).trim();
                }
            }

            const int toIdx = findWordIgnoreCase (afterFrom, "to");
            if (toIdx < 0)
                return ClauseOutcome::unmatched;

            const auto startSec = parseTimeSeconds (afterFrom.substring (0, toIdx));
            const auto endSec = parseTimeSeconds (afterFrom.substring (toIdx + 2));
            if (! startSec || ! endSec)
                return ClauseOutcome::unmatched;

            auto args = makeObject ({ { "start", *startSec }, { "end", *endSec } });
            if (name.isNotEmpty())
                setProp (args, "name", name);

            torq::var res;
            if (! ctx.call ("add_marker", args, res))
                return ClauseOutcome::failed;

            ctx.summaries.add (res["step"].toString().isNotEmpty() ? res["step"].toString() : torq::String ("Add region"));
            return ClauseOutcome::succeeded;
        }

        // 14. Additional direct file utilities (invert, remove DC, mono, stereo, de-ess, dereverb, measure)
        if (lower == "invert" || lower == "invert polarity")
        {
            torq::var res;
            if (! ctx.call ("edit", makeObject ({ { "kind", "invert" } }), res))
                return ClauseOutcome::failed;
            ctx.summaries.add (res["step"].toString().isNotEmpty() ? res["step"].toString() : torq::String ("Invert polarity"));
            return ClauseOutcome::succeeded;
        }

        if (lower == "remove dc" || lower == "remove dc offset")
        {
            torq::var res;
            if (! ctx.call ("edit", makeObject ({ { "kind", "removeDc" } }), res))
                return ClauseOutcome::failed;
            ctx.summaries.add (res["step"].toString().isNotEmpty() ? res["step"].toString() : torq::String ("Remove DC offset"));
            return ClauseOutcome::succeeded;
        }

        if (lower == "mono" || lower == "convert to mono" || lower == "mix to mono" || lower == "make mono")
        {
            torq::var res;
            if (! ctx.call ("edit", makeObject ({ { "kind", "mono" } }), res))
                return ClauseOutcome::failed;
            ctx.summaries.add (res["step"].toString().isNotEmpty() ? res["step"].toString() : torq::String ("Convert to mono"));
            return ClauseOutcome::succeeded;
        }

        if (lower == "stereo" || lower == "convert to stereo" || lower == "make stereo")
        {
            torq::var res;
            if (! ctx.call ("edit", makeObject ({ { "kind", "stereo" } }), res))
                return ClauseOutcome::failed;
            ctx.summaries.add (res["step"].toString().isNotEmpty() ? res["step"].toString() : torq::String ("Convert to stereo"));
            return ClauseOutcome::succeeded;
        }

        if (lower == "measure" || lower == "measure loudness" || lower == "check loudness" || lower == "measure audio")
        {
            torq::var res;
            if (! ctx.call ("measure", makeObject(), res))
                return ClauseOutcome::failed;
            ctx.summaries.add ("Measured: " + res["integrated_lufs"].toString() + " LUFS, true peak "
                               + res["true_peak_dbtp"].toString() + " dBTP");
            return ClauseOutcome::succeeded;
        }

        return ClauseOutcome::unmatched;
    }

    //==============================================================================
    // Session mode commands.
    ClauseOutcome trySessionCommand (ExecContext& ctx, const torq::String& clause)
    {
        const auto lower = clause.toLowerCase();
        torq::String rem;

        // 1. Tempo and time signature: "set tempo to 128 BPM", "128 bpm", "time signature 3/4"
        {
            std::optional<double> bpm;
            std::optional<int> beatsPerBar;

            if (const auto m = findNumberWithUnit (clause, { "bpm" }))
                bpm = m->value;
            else if (startsWithWordIgnoreCase (clause, "set tempo to", rem)
                     || startsWithWordIgnoreCase (clause, "set tempo", rem)
                     || startsWithWordIgnoreCase (clause, "tempo", rem)
                     || startsWithWordIgnoreCase (clause, "set bpm to", rem)
                     || startsWithWordIgnoreCase (clause, "set bpm", rem))
            {
                if (const auto n = findFirstNumber (rem))
                    bpm = n->value;
            }

            // Look for time signature N/D (e.g. "3/4", "6/8") when "time signature" or "meter" or "in 3/4" or standalone "3/4 time"
            const bool mentionsMeter = lower.contains ("time signature") || lower.contains ("meter")
                                       || lower.contains ("time") || bpm.has_value();
            if (mentionsMeter)
            {
                const int slash = clause.indexOfChar ('/');
                if (slash > 0 && slash + 1 < clause.length())
                {
                    int startNum = slash;
                    while (startNum > 0 && torq::CharacterFunctions::isDigit (clause[startNum - 1]))
                        --startNum;

                    int endDen = slash + 1;
                    while (endDen < clause.length() && torq::CharacterFunctions::isDigit (clause[endDen]))
                        ++endDen;

                    if (startNum < slash && endDen > slash + 1)
                    {
                        const int num = clause.substring (startNum, slash).getIntValue();
                        const int den = clause.substring (slash + 1, endDen).getIntValue();
                        if (num >= 1 && num <= 16 && (den == 2 || den == 4 || den == 8 || den == 16))
                            beatsPerBar = num;
                    }
                }
            }

            if (bpm || beatsPerBar)
            {
                double useBpm = bpm.value_or (0.0);
                if (! bpm)
                {
                    const auto session = ctx.fetchSession();
                    useBpm = (double) session["tempo"];
                    if (useBpm <= 0.0)
                        useBpm = 120.0;
                }

                auto args = makeObject ({ { "bpm", useBpm } });
                if (beatsPerBar)
                    setProp (args, "beats_per_bar", *beatsPerBar);

                torq::var res;
                if (! ctx.call ("set_tempo", args, res))
                    return ClauseOutcome::failed;

                ctx.summaries.add (res["step"].toString().isNotEmpty()
                                       ? res["step"].toString()
                                       : "Set tempo to " + torq::String (useBpm, 1) + " BPM");
                return ClauseOutcome::succeeded;
            }
        }

        // 2. Store / Recall mixer scenes
        if (startsWithWordIgnoreCase (clause, "store scene", rem)
            || startsWithWordIgnoreCase (clause, "save scene", rem)
            || startsWithWordIgnoreCase (clause, "store mixer scene", rem)
            || startsWithWordIgnoreCase (clause, "save mixer scene", rem))
        {
            const auto name = unquote (rem);
            if (name.isEmpty())
                return ClauseOutcome::unmatched;

            torq::var res;
            if (! ctx.call ("store_scene", makeObject ({ { "name", name } }), res))
                return ClauseOutcome::failed;

            ctx.summaries.add (res["step"].toString().isNotEmpty() ? res["step"].toString() : "Store scene " + name.quoted());
            return ClauseOutcome::succeeded;
        }

        if (startsWithWordIgnoreCase (clause, "recall scene", rem)
            || startsWithWordIgnoreCase (clause, "load scene", rem)
            || startsWithWordIgnoreCase (clause, "switch to scene", rem)
            || startsWithWordIgnoreCase (clause, "recall mixer scene", rem))
        {
            const auto name = unquote (rem);
            if (name.isEmpty())
                return ClauseOutcome::unmatched;

            torq::var res;
            if (! ctx.call ("recall_scene", makeObject ({ { "name", name } }), res))
                return ClauseOutcome::failed;

            ctx.summaries.add (res["step"].toString().isNotEmpty() ? res["step"].toString() : "Recall scene " + name.quoted());
            return ClauseOutcome::succeeded;
        }

        // 3. Measure mix / check loudness
        if (lower == "measure mix" || lower == "check loudness" || lower == "measure loudness"
            || lower == "measure session" || lower == "check mix loudness" || lower == "check mix")
        {
            if (! hasTool (ctx.toolDefs, "measure_session_range"))
                return ClauseOutcome::unmatched;

            torq::var res;
            if (! ctx.call ("measure_session_range", makeObject(), res))
                return ClauseOutcome::failed;

            torq::StringArray bits;
            if (res.hasProperty ("integrated_lufs"))
                bits.add (res["integrated_lufs"].toString() + " LUFS");
            if (res.hasProperty ("true_peak_dbtp"))
                bits.add ("true peak " + res["true_peak_dbtp"].toString() + " dBTP");
            else if (res.hasProperty ("peak_dbfs"))
                bits.add ("peak " + res["peak_dbfs"].toString() + " dBFS");

            ctx.summaries.add (bits.isEmpty() ? torq::String ("Measured session mix")
                                              : "Mix measurement: " + bits.joinIntoString (", "));
            return ClauseOutcome::succeeded;
        }

        // 4. 3D Spatial mode: "enable 3d spatial", "disable spatial", "binaural mode", "7.1.2", "7.1.4", etc.
        {
            std::optional<bool> enableSpatial;
            torq::String monitorMode;

            if (lower.contains ("disable spatial") || lower.contains ("disable 3d spatial")
                || lower.contains ("turn off spatial") || lower.contains ("turn off 3d spatial")
                || lower == "spatial off" || lower == "spatial mode off" || lower == "3d spatial off")
            {
                enableSpatial = false;
            }
            else if (lower.contains ("enable 3d spatial") || lower.contains ("enable spatial")
                     || lower.contains ("turn on 3d spatial") || lower.contains ("turn on spatial")
                     || lower == "spatial on" || lower == "spatial mode on" || lower == "3d spatial on")
            {
                enableSpatial = true;
            }

            for (auto* mode : { "9.1.6", "7.1.4", "7.1.2", "5.1.4", "7.1", "5.1", "binaural" })
            {
                if (lower == mode || lower == torq::String (mode) + " mode"
                    || (lower.contains (mode) && (enableSpatial.has_value()
                                                  || lower.contains ("spatial") || lower.contains ("monitor")
                                                  || lower.contains ("mode") || lower.contains ("switch to")
                                                  || lower.contains ("set to"))))
                {
                    monitorMode = mode;
                    if (! enableSpatial.has_value())
                        enableSpatial = true;
                    break;
                }
            }

            if (enableSpatial.has_value() && hasTool (ctx.toolDefs, "set_spatial_mode"))
            {
                const auto schema = findToolParamsSchema (ctx.toolDefs, "set_spatial_mode");
                const auto enableKey = pickProperty (schema, { "enabled", "spatial", "enable", "on" });
                auto args = makeObject();
                setProp (args, enableKey, *enableSpatial);

                if (monitorMode.isNotEmpty())
                {
                    const auto monitorKey = pickProperty (schema, { "monitor", "mode", "monitor_mode", "format" });
                    const auto matched = matchEnumValue (schema, monitorKey, monitorMode);
                    setProp (args, monitorKey, matched.isNotEmpty() ? matched : monitorMode);
                }

                torq::var res;
                if (! ctx.call ("set_spatial_mode", args, res))
                    return ClauseOutcome::failed;

                ctx.summaries.add (res["step"].toString().isNotEmpty()
                                       ? res["step"].toString()
                                       : (*enableSpatial ? "Enable 3D Spatial" + (monitorMode.isNotEmpty() ? " (" + monitorMode + ")" : torq::String())
                                                         : torq::String ("Disable 3D Spatial")));
                return ClauseOutcome::succeeded;
            }
        }

        // 5. Track 3D spatial: "make <track> a 3d object", "put <track> on the bed", "raise <track> height to 0.7", "set <track> binaural to near"
        if (hasTool (ctx.toolDefs, "set_track_spatial"))
        {
            const auto schema = findToolParamsSchema (ctx.toolDefs, "set_track_spatial");

            // Role: object
            if (lower.contains ("3d object") || lower.endsWith (" an object") || lower.endsWith (" a object")
                || lower.endsWith (" to object") || lower.endsWith (" as object"))
            {
                torq::String body;
                if (startsWithWordIgnoreCase (clause, "make", body)
                    || startsWithWordIgnoreCase (clause, "set", body)
                    || startsWithWordIgnoreCase (clause, "convert", body))
                {
                    torq::String trackName;
                    for (auto* marker : { " a 3d object", " an object", " a object", " to 3d object", " as a 3d object", " as 3d object", " to object", " as object" })
                    {
                        if (const int idx = body.toLowerCase().indexOf (marker); idx > 0)
                        {
                            trackName = body.substring (0, idx).trim();
                            break;
                        }
                    }

                    if (trackName.isNotEmpty())
                    {
                        const auto roleKey = pickProperty (schema, { "role", "spatial_role" });
                        const auto roleVal = matchEnumValue (schema, roleKey, "object");
                        auto args = makeObject ({ { "track", ctx.resolveTrackRef (trackName) } });
                        setProp (args, roleKey, roleVal.isNotEmpty() ? roleVal : torq::String ("object"));

                        torq::var res;
                        if (! ctx.call ("set_track_spatial", args, res))
                            return ClauseOutcome::failed;

                        ctx.summaries.add (res["step"].toString().isNotEmpty() ? res["step"].toString() : "Set " + trackName + " to 3D Object");
                        return ClauseOutcome::succeeded;
                    }
                }
            }

            // Role: bed
            if (lower.endsWith (" on the bed") || lower.endsWith (" on bed") || lower.endsWith (" to bed")
                || lower.endsWith (" to the bed") || lower.endsWith (" a bed"))
            {
                torq::String body;
                if (startsWithWordIgnoreCase (clause, "put", body)
                    || startsWithWordIgnoreCase (clause, "set", body)
                    || startsWithWordIgnoreCase (clause, "make", body)
                    || startsWithWordIgnoreCase (clause, "route", body))
                {
                    torq::String trackName;
                    for (auto* marker : { " on the bed", " on bed", " to the bed", " to bed", " a bed" })
                    {
                        if (const int idx = body.toLowerCase().indexOf (marker); idx > 0)
                        {
                            trackName = body.substring (0, idx).trim();
                            break;
                        }
                    }

                    if (trackName.isNotEmpty())
                    {
                        const auto roleKey = pickProperty (schema, { "role", "spatial_role" });
                        const auto roleVal = matchEnumValue (schema, roleKey, "bed");
                        auto args = makeObject ({ { "track", ctx.resolveTrackRef (trackName) } });
                        setProp (args, roleKey, roleVal.isNotEmpty() ? roleVal : torq::String ("bed"));

                        torq::var res;
                        if (! ctx.call ("set_track_spatial", args, res))
                            return ClauseOutcome::failed;

                        ctx.summaries.add (res["step"].toString().isNotEmpty() ? res["step"].toString() : "Put " + trackName + " on the 7.1.2 Bed");
                        return ClauseOutcome::succeeded;
                    }
                }
            }

            // Height / Elevation / Z: "raise <track> height to 0.7", "set <track> elevation to 0.5"
            if (findWordIgnoreCase (lower, "height") >= 0 || findWordIgnoreCase (lower, "elevation") >= 0
                || findWordIgnoreCase (lower, "z") >= 0)
            {
                torq::String body;
                if (startsWithWordIgnoreCase (clause, "raise", body)
                    || startsWithWordIgnoreCase (clause, "lower", body)
                    || startsWithWordIgnoreCase (clause, "set", body))
                {
                    int kwIdx = findWordIgnoreCase (body, "height");
                    if (kwIdx < 0) kwIdx = findWordIgnoreCase (body, "elevation");
                    if (kwIdx < 0) kwIdx = findWordIgnoreCase (body, "z");

                    if (kwIdx > 0)
                    {
                        const auto trackName = body.substring (0, kwIdx).trim();
                        const auto afterKw = body.substring (kwIdx);
                        if (const auto pct = findNumberWithUnit (afterKw, { "%" }))
                        {
                            const double z = torq::jlimit (-1.0, 1.0, pct->value / 100.0);
                            const auto zKey = pickProperty (schema, { "z", "height", "elevation" });
                            auto args = makeObject ({ { "track", ctx.resolveTrackRef (trackName) } });
                            setProp (args, zKey, z);
                            torq::var res;
                            if (! ctx.call ("set_track_spatial", args, res))
                                return ClauseOutcome::failed;
                            ctx.summaries.add (res["step"].toString().isNotEmpty() ? res["step"].toString() : "Set " + trackName + " height Z to " + torq::String (z, 2));
                            return ClauseOutcome::succeeded;
                        }
                        if (const auto num = findFirstNumber (afterKw))
                        {
                            const double z = torq::jlimit (-1.0, 1.0, num->value);
                            const auto zKey = pickProperty (schema, { "z", "height", "elevation" });
                            auto args = makeObject ({ { "track", ctx.resolveTrackRef (trackName) } });
                            setProp (args, zKey, z);
                            torq::var res;
                            if (! ctx.call ("set_track_spatial", args, res))
                                return ClauseOutcome::failed;
                            ctx.summaries.add (res["step"].toString().isNotEmpty() ? res["step"].toString() : "Set " + trackName + " height Z to " + torq::String (z, 2));
                            return ClauseOutcome::succeeded;
                        }
                    }
                }
            }

            // Binaural distance: "set <track> binaural to near|mid|far|off"
            if (const int binIdx = findWordIgnoreCase (clause, "binaural"); binIdx > 0)
            {
                torq::String body;
                if (startsWithWordIgnoreCase (clause, "set", body))
                {
                    const int kw = findWordIgnoreCase (body, "binaural");
                    if (kw > 0)
                    {
                        const auto trackName = body.substring (0, kw).trim();
                        const auto after = body.substring (kw + 8).toLowerCase();
                        torq::String mode;
                        for (auto* m : { "off", "near", "mid", "far" })
                            if (findWordIgnoreCase (after, m) >= 0)
                                mode = m;

                        if (trackName.isNotEmpty() && mode.isNotEmpty())
                        {
                            const auto binKey = pickProperty (schema, { "binaural", "binaural_mode" });
                            const auto binVal = matchEnumValue (schema, binKey, mode);
                            auto args = makeObject ({ { "track", ctx.resolveTrackRef (trackName) } });
                            setProp (args, binKey, binVal.isNotEmpty() ? binVal : mode);

                            torq::var res;
                            if (! ctx.call ("set_track_spatial", args, res))
                                return ClauseOutcome::failed;

                            ctx.summaries.add (res["step"].toString().isNotEmpty() ? res["step"].toString() : "Set " + trackName + " binaural to " + mode);
                            return ClauseOutcome::succeeded;
                        }
                    }
                }
            }
        }

        // 6. Create pattern (and optional 4-on-the-floor rhythmic preset)
        // Must come before generic add_track when "pattern" is NOT "pattern track"
        if ((startsWithWordIgnoreCase (clause, "create", rem) || startsWithWordIgnoreCase (clause, "make", rem)
             || startsWithWordIgnoreCase (clause, "add", rem) || startsWithWordIgnoreCase (clause, "new", rem))
            && findWordIgnoreCase (rem, "pattern") >= 0
            && findWordIgnoreCase (rem, "pattern track") < 0)
        {
            if (! hasTool (ctx.toolDefs, "create_pattern"))
                return ClauseOutcome::unmatched;

            const auto schema = findToolParamsSchema (ctx.toolDefs, "create_pattern");
            auto args = makeObject();

            // Optional bar count: "4-bar", "4 bar", "4 bars"
            int bars = 1;
            if (const auto m = findNumberWithUnit (rem, { "-bar", "-bars", "bars", "bar" }))
            {
                bars = torq::jlimit (1, 256, (int) std::llround (m->value));
                setProp (args, pickProperty (schema, { "bars" }), bars);
            }

            // Optional name: "named X" or "called X"
            torq::String patternName;
            int nameIdx = findWordIgnoreCase (rem, "named");
            int kwLen = 5;
            if (nameIdx < 0)
            {
                nameIdx = findWordIgnoreCase (rem, "called");
                kwLen = 6;
            }
            if (nameIdx >= 0)
            {
                patternName = unquote (rem.substring (nameIdx + kwLen));
                if (patternName.isNotEmpty())
                    setProp (args, pickProperty (schema, { "name" }), patternName);
            }

            const bool fourOnFloor = lower.contains ("4 on the floor") || lower.contains ("4-on-the-floor")
                                     || lower.contains ("four on the floor") || lower.contains ("four-on-the-floor")
                                     || lower.contains ("house kick");

            if (fourOnFloor && patternName.isEmpty())
            {
                patternName = "Four on the Floor";
                setProp (args, pickProperty (schema, { "name" }), patternName);
            }

            torq::var createRes;
            if (! ctx.call ("create_pattern", args, createRes))
                return ClauseOutcome::failed;

            ctx.summaries.add (createRes["step"].toString().isNotEmpty() ? createRes["step"].toString() : torq::String ("Create pattern"));

            if (fourOnFloor && hasTool (ctx.toolDefs, "set_pattern_steps"))
            {
                const auto trackRef = ctx.firstDrumOrInstrumentTrack();
                if (! trackRef.isVoid())
                {
                    const auto stepSchema = findToolParamsSchema (ctx.toolDefs, "set_pattern_steps");
                    const auto patKey = pickProperty (stepSchema, { "pattern", "pattern_id" });
                    const auto patRef = createRes.hasProperty ("name") ? createRes["name"]
                                        : (createRes.hasProperty ("id") ? createRes["id"]
                                        : (createRes.hasProperty ("pattern") ? createRes["pattern"] : torq::var (patternName)));

                    auto stepArgs = makeObject ({ { "track", trackRef } });
                    setProp (stepArgs, patKey, patRef);

                    const auto gridKey = pickProperty (stepSchema, { "grid", "steps", "pattern_steps" });
                    const auto gridType = propertyType (stepSchema, gridKey);

                    if (gridType == "array")
                    {
                        torq::Array<torq::var> indices;
                        for (int b = 0; b < bars; ++b)
                            for (int s : { 0, 4, 8, 12 })
                                indices.add (b * 16 + s);
                        setProp (stepArgs, gridKey, torq::var (indices));
                    }
                    else
                    {
                        torq::String grid;
                        for (int b = 0; b < bars; ++b)
                            grid << "x...x...x...x...";
                        setProp (stepArgs, gridKey, grid);
                    }

                    const auto pitchKey = pickProperty (stepSchema, { "pitch", "note" });
                    if (stepSchema["properties"].hasProperty (pitchKey))
                        setProp (stepArgs, pitchKey, 36); // General MIDI Kick (C2)

                    torq::var stepRes;
                    if (ctx.call ("set_pattern_steps", stepArgs, stepRes) && stepRes["step"].toString().isNotEmpty())
                        ctx.summaries.add (stepRes["step"].toString());
                }
            }

            return ClauseOutcome::succeeded;
        }

        // 7. Add track: "add (audio|instrument|bus|folder|pattern) track [named X]"
        if (startsWithWordIgnoreCase (clause, "add", rem)
            || startsWithWordIgnoreCase (clause, "create", rem)
            || startsWithWordIgnoreCase (clause, "new", rem))
        {
            const auto body = stripLeadingArticle (rem);
            torq::String kind, tail;

            if (startsWithWordIgnoreCase (body, "audio track", tail))            kind = "audio";
            else if (startsWithWordIgnoreCase (body, "instrument track", tail))  kind = "instrument";
            else if (startsWithWordIgnoreCase (body, "midi track", tail))        kind = "instrument";
            else if (startsWithWordIgnoreCase (body, "synth track", tail))       kind = "instrument";
            else if (startsWithWordIgnoreCase (body, "bus track", tail))         kind = "bus";
            else if (startsWithWordIgnoreCase (body, "aux bus", tail))           kind = "bus";
            else if (startsWithWordIgnoreCase (body, "aux track", tail))         kind = "bus";
            else if (startsWithWordIgnoreCase (body, "bus", tail))               kind = "bus";
            else if (startsWithWordIgnoreCase (body, "folder track", tail))      kind = "folder";
            else if (startsWithWordIgnoreCase (body, "folder", tail))            kind = "folder";
            else if (startsWithWordIgnoreCase (body, "pattern track", tail))     kind = "pattern";

            if (kind.isNotEmpty())
            {
                torq::String name;
                torq::String afterKw;
                if (startsWithWordIgnoreCase (tail, "named", afterKw) || startsWithWordIgnoreCase (tail, "called", afterKw))
                    name = unquote (afterKw);
                else if (tail.isNotEmpty())
                    name = unquote (tail);

                const auto addSchema = findToolParamsSchema (ctx.toolDefs, "add_track");
                if (kind == "pattern" && ! enumAllows (addSchema, "kind", "pattern"))
                {
                    // Fallback to create_pattern if add_track does not accept kind="pattern".
                    if (hasTool (ctx.toolDefs, "create_pattern"))
                    {
                        auto args = makeObject();
                        if (name.isNotEmpty())
                            setProp (args, "name", name);
                        torq::var res;
                        if (! ctx.call ("create_pattern", args, res))
                            return ClauseOutcome::failed;
                        ctx.summaries.add (res["step"].toString().isNotEmpty() ? res["step"].toString() : torq::String ("Create pattern"));
                        return ClauseOutcome::succeeded;
                    }
                    return ClauseOutcome::unmatched;
                }

                auto args = makeObject ({ { "kind", kind } });
                if (name.isNotEmpty())
                    setProp (args, "name", name);

                torq::var res;
                if (! ctx.call ("add_track", args, res))
                    return ClauseOutcome::failed;

                ctx.summaries.add (res["step"].toString().isNotEmpty() ? res["step"].toString() : "Add " + kind + " track");
                return ClauseOutcome::succeeded;
            }
        }

        // 8. Add built-in effect to track: "add <effect> to <track>", "put <effect> on <track>", "insert <effect> on <track>"
        {
            torq::String body;
            bool isAddFx = startsWithWordIgnoreCase (clause, "add", body)
                           || startsWithWordIgnoreCase (clause, "put", body)
                           || startsWithWordIgnoreCase (clause, "insert", body);

            if (isAddFx)
            {
                int prepIdx = findWordIgnoreCase (body, "to");
                int prepLen = 2;
                if (prepIdx < 0)
                {
                    prepIdx = findWordIgnoreCase (body, "on");
                    prepLen = 2;
                }

                if (prepIdx > 0)
                {
                    const auto fxRaw = body.substring (0, prepIdx).trim();
                    const auto trackRaw = body.substring (prepIdx + prepLen).trim();
                    const auto fxName = resolveBuiltInEffectName (fxRaw);

                    if (fxName.isNotEmpty() && trackRaw.isNotEmpty())
                    {
                        torq::var res;
                        if (! ctx.call ("add_track_effect", makeObject ({ { "plugin", fxName }, { "track", ctx.resolveTrackRef (trackRaw) } }), res))
                            return ClauseOutcome::failed;

                        ctx.summaries.add (res["step"].toString().isNotEmpty() ? res["step"].toString() : "Add " + fxName + " to " + trackRaw);
                        return ClauseOutcome::succeeded;
                    }
                }
            }
        }

        // 9. Ducking & Sidechain: "duck <track> under <key> [by -6 dB]", "sidechain <track> from <key>"
        if (hasTool (ctx.toolDefs, "set_ducking"))
        {
            const auto schema = findToolParamsSchema (ctx.toolDefs, "set_ducking");

            if (startsWithWordIgnoreCase (clause, "unduck", rem)
                || startsWithWordIgnoreCase (clause, "disable ducking on", rem)
                || startsWithWordIgnoreCase (clause, "remove ducking from", rem)
                || startsWithWordIgnoreCase (clause, "remove ducking on", rem))
            {
                if (rem.isNotEmpty())
                {
                    auto args = makeObject ({ { "track", ctx.resolveTrackRef (rem) } });
                    const auto offKey = pickProperty (schema, { "remove", "off", "disable", "enabled" });
                    setProp (args, offKey, offKey == "enabled" ? torq::var (false) : torq::var (true));

                    torq::var res;
                    if (! ctx.call ("set_ducking", args, res))
                        return ClauseOutcome::failed;

                    ctx.summaries.add (res["step"].toString().isNotEmpty() ? res["step"].toString() : "Remove ducking from " + rem);
                    return ClauseOutcome::succeeded;
                }
            }

            torq::String body;
            const bool isDuck = startsWithWordIgnoreCase (clause, "duck", body);
            const bool isSidechain = ! isDuck && startsWithWordIgnoreCase (clause, "sidechain", body);

            if (isDuck || isSidechain)
            {
                int prepIdx = -1;
                int prepLen = 0;
                for (auto* p : { "under", "from", "with", "to" })
                {
                    if (const int idx = findWordIgnoreCase (body, p); idx > 0)
                    {
                        prepIdx = idx;
                        prepLen = (int) std::strlen (p);
                        break;
                    }
                }

                if (prepIdx > 0)
                {
                    const auto trackRaw = body.substring (0, prepIdx).trim();
                    auto rest = body.substring (prepIdx + prepLen).trim();
                    std::optional<double> amountDb;

                    if (const int byIdx = findWordIgnoreCase (rest, "by"); byIdx > 0)
                    {
                        if (const auto m = findNumberWithUnit (rest.substring (byIdx), { "db" }))
                            amountDb = -std::abs (m->value);
                        rest = rest.substring (0, byIdx).trim();
                    }
                    else if (const auto m = findNumberWithUnit (rest, { "db" }))
                    {
                        amountDb = -std::abs (m->value);
                        rest = rest.substring (0, m->start).trim();
                        if (rest.endsWithIgnoreCase ("at"))
                            rest = rest.dropLastCharacters (2).trim();
                    }

                    if (trackRaw.isNotEmpty() && rest.isNotEmpty())
                    {
                        const auto keyProp = pickProperty (schema, { "key", "key_track", "source" });
                        auto args = makeObject ({ { "track", ctx.resolveTrackRef (trackRaw) } });
                        setProp (args, keyProp, ctx.resolveTrackRef (rest));

                        if (amountDb)
                        {
                            const auto amtProp = pickProperty (schema, { "amount_db", "amount", "reduction_db" });
                            setProp (args, amtProp, torq::jlimit (-60.0, -1.0, *amountDb));
                        }

                        torq::var res;
                        if (! ctx.call ("set_ducking", args, res))
                            return ClauseOutcome::failed;

                        ctx.summaries.add (res["step"].toString().isNotEmpty() ? res["step"].toString()
                                                                                : "Duck " + trackRaw + " under " + rest);
                        return ClauseOutcome::succeeded;
                    }
                }
            }
        }

        // 10. Route track output to bus: "route <track> to <bus>", "output <track> to <bus>"
        if (startsWithWordIgnoreCase (clause, "route", rem) || startsWithWordIgnoreCase (clause, "output", rem))
        {
            const int toIdx = findWordIgnoreCase (rem, "to");
            if (toIdx > 0)
            {
                const auto trackRaw = rem.substring (0, toIdx).trim();
                auto busRaw = unquote (rem.substring (toIdx + 2).trim());
                if (busRaw.equalsIgnoreCase ("master") || busRaw.equalsIgnoreCase ("main") || busRaw.equalsIgnoreCase ("main mix"))
                    busRaw = "mix";

                if (trackRaw.isNotEmpty() && busRaw.isNotEmpty())
                {
                    const auto busRef = busRaw.equalsIgnoreCase ("mix") ? torq::var ("mix") : ctx.resolveTrackRef (busRaw);
                    torq::var res;
                    if (! ctx.call ("set_output", makeObject ({ { "track", ctx.resolveTrackRef (trackRaw) }, { "bus", busRef } }), res))
                        return ClauseOutcome::failed;

                    ctx.summaries.add (res["step"].toString().isNotEmpty() ? res["step"].toString() : "Route " + trackRaw + " to " + busRaw);
                    return ClauseOutcome::succeeded;
                }
            }
        }

        // 11. Send track to bus: "send <track> to <bus> at -6 dB", "remove send from <track> to <bus>"
        if (startsWithWordIgnoreCase (clause, "remove send from", rem))
        {
            const int toIdx = findWordIgnoreCase (rem, "to");
            if (toIdx > 0)
            {
                const auto trackRaw = rem.substring (0, toIdx).trim();
                const auto busRaw = rem.substring (toIdx + 2).trim();
                torq::var res;
                if (! ctx.call ("set_send", makeObject ({ { "track", ctx.resolveTrackRef (trackRaw) },
                                                          { "bus", ctx.resolveTrackRef (busRaw) },
                                                          { "remove", true } }), res))
                    return ClauseOutcome::failed;

                ctx.summaries.add (res["step"].toString().isNotEmpty() ? res["step"].toString() : "Remove send from " + trackRaw + " to " + busRaw);
                return ClauseOutcome::succeeded;
            }
        }

        if (startsWithWordIgnoreCase (clause, "send", rem))
        {
            const int toIdx = findWordIgnoreCase (rem, "to");
            if (toIdx > 0)
            {
                const auto trackRaw = rem.substring (0, toIdx).trim();
                auto rest = rem.substring (toIdx + 2).trim();
                const bool preFader = rest.containsIgnoreCase ("pre-fader") || rest.containsIgnoreCase ("prefader");
                rest = rest.replace ("pre-fader", "", true).replace ("prefader", "", true).trim();

                std::optional<double> levelDb;
                if (const auto m = findNumberWithUnit (rest, { "db" }))
                {
                    levelDb = m->value;
                    rest = rest.substring (0, m->start).trim();
                    torq::String trimmedAt;
                    if (endsWithWordIgnoreCase (rest, "at", trimmedAt))
                        rest = trimmedAt;
                }

                if (trackRaw.isNotEmpty() && rest.isNotEmpty())
                {
                    auto args = makeObject ({ { "track", ctx.resolveTrackRef (trackRaw) },
                                              { "bus", ctx.resolveTrackRef (rest) } });
                    if (levelDb)
                        setProp (args, "level", *levelDb);
                    if (preFader)
                        setProp (args, "pre_fader", true);

                    torq::var res;
                    if (! ctx.call ("set_send", args, res))
                        return ClauseOutcome::failed;

                    ctx.summaries.add (res["step"].toString().isNotEmpty() ? res["step"].toString() : "Send " + trackRaw + " to " + rest);
                    return ClauseOutcome::succeeded;
                }
            }
        }

        // 12. Mute / Unmute / Solo / Unsolo
        if (startsWithWordIgnoreCase (clause, "mute", rem) && rem.isNotEmpty())
        {
            torq::var res;
            if (! ctx.call ("set_track", makeObject ({ { "track", ctx.resolveTrackRef (rem) }, { "mute", true } }), res))
                return ClauseOutcome::failed;
            ctx.summaries.add (res["step"].toString().isNotEmpty() ? res["step"].toString() : "Mute " + rem);
            return ClauseOutcome::succeeded;
        }

        if (startsWithWordIgnoreCase (clause, "unmute", rem) && rem.isNotEmpty())
        {
            torq::var res;
            if (! ctx.call ("set_track", makeObject ({ { "track", ctx.resolveTrackRef (rem) }, { "mute", false } }), res))
                return ClauseOutcome::failed;
            ctx.summaries.add (res["step"].toString().isNotEmpty() ? res["step"].toString() : "Unmute " + rem);
            return ClauseOutcome::succeeded;
        }

        if (startsWithWordIgnoreCase (clause, "solo", rem) && rem.isNotEmpty())
        {
            torq::var res;
            if (! ctx.call ("set_track", makeObject ({ { "track", ctx.resolveTrackRef (rem) }, { "solo", true } }), res))
                return ClauseOutcome::failed;
            ctx.summaries.add (res["step"].toString().isNotEmpty() ? res["step"].toString() : "Solo " + rem);
            return ClauseOutcome::succeeded;
        }

        if (startsWithWordIgnoreCase (clause, "unsolo", rem) && rem.isNotEmpty())
        {
            torq::var res;
            if (! ctx.call ("set_track", makeObject ({ { "track", ctx.resolveTrackRef (rem) }, { "solo", false } }), res))
                return ClauseOutcome::failed;
            ctx.summaries.add (res["step"].toString().isNotEmpty() ? res["step"].toString() : "Unsolo " + rem);
            return ClauseOutcome::succeeded;
        }

        // 13. Pan track: "pan <track> 30% left", "pan <track> right", "center <track>"
        if (startsWithWordIgnoreCase (clause, "center", rem) || startsWithWordIgnoreCase (clause, "centre", rem))
        {
            if (rem.isNotEmpty())
            {
                torq::var res;
                if (! ctx.call ("set_track", makeObject ({ { "track", ctx.resolveTrackRef (rem) }, { "pan", 0.0 } }), res))
                    return ClauseOutcome::failed;
                ctx.summaries.add (res["step"].toString().isNotEmpty() ? res["step"].toString() : "Center " + rem);
                return ClauseOutcome::succeeded;
            }
        }

        if (startsWithWordIgnoreCase (clause, "pan", rem) && rem.isNotEmpty())
        {
            std::optional<double> panVal;
            torq::String trackRaw;

            const int leftIdx = findWordIgnoreCase (rem, "left");
            const int rightIdx = findWordIgnoreCase (rem, "right");
            const int centerIdx = findWordIgnoreCase (rem, "center") >= 0 ? findWordIgnoreCase (rem, "center")
                                                                          : findWordIgnoreCase (rem, "centre");

            if (centerIdx > 0)
            {
                trackRaw = rem.substring (0, centerIdx).trim();
                panVal = 0.0;
            }
            else if (leftIdx > 0 || rightIdx > 0)
            {
                const bool isLeft = leftIdx > 0 && (rightIdx < 0 || leftIdx < rightIdx);
                const int dirIdx = isLeft ? leftIdx : rightIdx;
                const int dirLen = isLeft ? 4 : 5;
                const double sign = isLeft ? -1.0 : 1.0;

                double amount = 1.0;
                int cutAt = dirIdx;

                if (const auto pct = findNumberWithUnit (rem, { "%", "percent" }))
                {
                    amount = torq::jlimit (0.0, 1.0, std::abs (pct->value) / 100.0);
                    cutAt = torq::jmin (cutAt, pct->start);
                }
                else if (const auto afterDir = findFirstNumber (rem.substring (dirIdx + dirLen)))
                {
                    amount = std::abs (afterDir->value);
                    if (amount > 1.0)
                        amount /= 100.0;
                    amount = torq::jlimit (0.0, 1.0, amount);
                }
                else
                {
                    // Check for a number right before "left"/"right" (e.g. "pan Vocals 30 left")
                    auto beforeDir = rem.substring (0, dirIdx).trim();
                    torq::String strippedHard;
                    if (endsWithWordIgnoreCase (beforeDir, "hard", strippedHard))
                    {
                        beforeDir = strippedHard;
                        cutAt = beforeDir.length();
                    }
                    else
                    {
                        const int lastSpace = beforeDir.lastIndexOfChar (' ');
                        if (lastSpace > 0)
                        {
                            const auto tok = beforeDir.substring (lastSpace + 1).trim();
                            int endP = 0;
                            if (const auto n = parseNumberAt (tok, 0, endP); n && endP == tok.length())
                            {
                                amount = std::abs (*n);
                                if (amount > 1.0)
                                    amount /= 100.0;
                                amount = torq::jlimit (0.0, 1.0, amount);
                                cutAt = lastSpace;
                            }
                        }
                    }
                }

                trackRaw = rem.substring (0, cutAt).trim();
                torq::String stripped;
                if (endsWithWordIgnoreCase (trackRaw, "to", stripped))
                    trackRaw = stripped;
                if (endsWithWordIgnoreCase (trackRaw, "hard", stripped))
                    trackRaw = stripped;

                panVal = sign * amount;
            }
            else if (const auto num = findFirstNumber (rem))
            {
                trackRaw = rem.substring (0, num->start).trim();
                torq::String stripped;
                if (endsWithWordIgnoreCase (trackRaw, "to", stripped))
                    trackRaw = stripped;
                double v = num->value;
                if (std::abs (v) > 1.0)
                    v /= 100.0;
                panVal = torq::jlimit (-1.0, 1.0, v);
            }

            if (panVal && trackRaw.isNotEmpty())
            {
                torq::var res;
                if (! ctx.call ("set_track", makeObject ({ { "track", ctx.resolveTrackRef (trackRaw) }, { "pan", *panVal } }), res))
                    return ClauseOutcome::failed;
                ctx.summaries.add (res["step"].toString().isNotEmpty() ? res["step"].toString() : "Pan " + trackRaw);
                return ClauseOutcome::succeeded;
            }
        }

        // 14. Track volume / gain (absolute and relative)
        // Relative: "turn <track> down 3 dB", "turn <track> up 2 dB"
        if (startsWithWordIgnoreCase (clause, "turn", rem))
        {
            const int downIdx = findWordIgnoreCase (rem, "down");
            const int upIdx = findWordIgnoreCase (rem, "up");
            if (downIdx > 0 || upIdx > 0)
            {
                const bool isDown = downIdx > 0 && (upIdx < 0 || downIdx < upIdx);
                const int dirIdx = isDown ? downIdx : upIdx;
                const int dirLen = isDown ? 4 : 2;
                const auto trackRaw = rem.substring (0, dirIdx).trim();
                const auto after = rem.substring (dirIdx + dirLen).trim();

                std::optional<double> delta;
                if (const auto m = findNumberWithUnit (after, { "db" }))
                    delta = std::abs (m->value);
                else if (const auto n = findFirstNumber (after))
                    delta = std::abs (n->value);

                if (trackRaw.isNotEmpty() && delta)
                {
                    const auto trackRef = ctx.resolveTrackRef (trackRaw);
                    const auto currentVol = ctx.trackVolumeDb (trackRef);
                    if (! currentVol)
                    {
                        ctx.errors.add ("There is no track called " + trackRaw.quoted() + ".");
                        return ClauseOutcome::failed;
                    }

                    const double nextVol = torq::jlimit (-60.0, 12.0, *currentVol + (isDown ? -(*delta) : *delta));
                    torq::var res;
                    if (! ctx.call ("set_track", makeObject ({ { "track", trackRef }, { "volume", nextVol } }), res))
                        return ClauseOutcome::failed;

                    ctx.summaries.add (res["step"].toString().isNotEmpty() ? res["step"].toString()
                                                                            : "Set " + trackRaw + " volume to " + torq::String (nextVol, 1) + " dB");
                    return ClauseOutcome::succeeded;
                }
            }
        }

        // Absolute: "set <track> volume to -6 dB", "set <track> gain to -6 dB", "<track> volume -6 dB"
        {
            torq::String body = clause;
            torq::String afterSet;
            if (startsWithWordIgnoreCase (clause, "set", afterSet))
                body = afterSet;

            int kwIdx = findWordIgnoreCase (body, "volume");
            int kwLen = 6;
            if (kwIdx < 0)
            {
                kwIdx = findWordIgnoreCase (body, "gain");
                kwLen = 4;
            }
            if (kwIdx < 0)
            {
                kwIdx = findWordIgnoreCase (body, "level");
                kwLen = 5;
            }

            if (kwIdx == 0)
            {
                torq::String afterOf;
                if (startsWithWordIgnoreCase (body.substring (kwLen), "of", afterOf))
                {
                    if (const int toIdx = findWordIgnoreCase (afterOf, "to"); toIdx > 0)
                    {
                        const auto trackRaw = afterOf.substring (0, toIdx).trim();
                        const auto afterTo = afterOf.substring (toIdx + 2).trim();
                        std::optional<double> dbVal;
                        if (const auto m = findNumberWithUnit (afterTo, { "db", "dbfs" }))
                            dbVal = m->value;
                        else if (const auto n = findFirstNumber (afterTo))
                            dbVal = n->value;

                        if (trackRaw.isNotEmpty() && dbVal)
                        {
                            torq::var res;
                            if (! ctx.call ("set_track", makeObject ({ { "track", ctx.resolveTrackRef (trackRaw) }, { "volume", *dbVal } }), res))
                                return ClauseOutcome::failed;

                            ctx.summaries.add (res["step"].toString().isNotEmpty() ? res["step"].toString()
                                                                                    : "Set " + trackRaw + " volume to " + torq::String (*dbVal, 1) + " dB");
                            return ClauseOutcome::succeeded;
                        }
                    }
                }
            }

            if (kwIdx > 0)
            {
                const auto trackRaw = body.substring (0, kwIdx).trim();
                const auto afterKw = body.substring (kwIdx + kwLen).trim();

                std::optional<double> dbVal;
                if (const auto m = findNumberWithUnit (afterKw, { "db", "dbfs" }))
                    dbVal = m->value;
                else if (const auto n = findFirstNumber (afterKw))
                    dbVal = n->value;

                if (trackRaw.isNotEmpty() && dbVal)
                {
                    torq::var res;
                    if (! ctx.call ("set_track", makeObject ({ { "track", ctx.resolveTrackRef (trackRaw) }, { "volume", *dbVal } }), res))
                        return ClauseOutcome::failed;

                    ctx.summaries.add (res["step"].toString().isNotEmpty() ? res["step"].toString()
                                                                            : "Set " + trackRaw + " volume to " + torq::String (*dbVal, 1) + " dB");
                    return ClauseOutcome::succeeded;
                }
            }
        }

        return ClauseOutcome::unmatched;
    }
}

//==============================================================================
Result run (Workspace& workspace, const torq::String& request)
{
    Result out;
    const auto trimmed = request.trim();
    if (trimmed.isEmpty())
        return out;

    const auto clauses = splitClauses (trimmed);
    if (clauses.isEmpty())
        return out;

    ExecContext ctx { workspace, workspace.tools(), {}, {} };
    int succeeded = 0;
    int failed = 0;

    for (const auto& clause : clauses)
    {
        if (looksLikeQuestionOrCreativePrompt (clause))
        {
            out.unmatched.add (clause);
            continue;
        }

        auto outcome = tryPanelCommand (ctx, clause);

        if (outcome == ClauseOutcome::unmatched)
        {
            if (workspace.isSession())
                outcome = trySessionCommand (ctx, clause);
            else if (! workspace.isSequence())
                outcome = tryFileCommand (ctx, clause);
        }

        if (outcome == ClauseOutcome::succeeded)
        {
            ++succeeded;
        }
        else if (outcome == ClauseOutcome::failed)
        {
            ++failed;
            out.unmatched.add (clause);
        }
        else
        {
            out.unmatched.add (clause);
        }
    }

    out.handled = (succeeded > 0 && failed == 0 && out.unmatched.isEmpty());
    out.partial = (succeeded > 0 && ! out.handled);

    torq::StringArray answerParts;
    if (! ctx.summaries.isEmpty())
        answerParts.add (ctx.summaries.joinIntoString ("; ") + ".");
    if (! ctx.errors.isEmpty())
        answerParts.add (ctx.errors.joinIntoString (" "));

    out.answer = answerParts.joinIntoString (" ");
    return out;
}
}
