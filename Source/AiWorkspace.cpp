#include "Sampler.h"
#include "AiWorkspace.h"
#include "SignalConsole.h"
#include "AudioEngine.h"
#include "AudioEdits.h"
#include "FadeShape.h"
#include "InstrumentPresets.h"
#include "Loudness.h"
#include "MatchEq.h"
#include "Sequences.h"

namespace Ai
{
namespace
{
    using Snapshot = AudioDocument::Snapshot;

    //==============================================================================
    // The effects the edit tool runs, through Sequences (the code the menu commands run).
    // Settings are in the commands' dialog units, with the dialogs' ranges; a missing setting
    // takes the default here.
    struct Setting
    {
        const char* id;
        const char* meaning;
        double low, high, fallback;
    };

    struct Effect
    {
        const char* kind;
        const char* meaning;
        std::vector<Setting> settings;
    };

    const std::vector<Effect>& effects()
    {
        static const std::vector<Effect> list {
            { "gain", "Change the level", { { "db", "gain in dB", -48, 48, 0 } } },
            { "normalize", "Scale so the peak is at a level", { { "db", "peak level in dBFS", -48, 0, -1 },
                                                                { "apart", "0: channels together, 1: each channel on its own", 0, 1, 0 } } },
            { "matchLoudness", "Set the integrated loudness (EBU R128)", { { "target", "target in LUFS", -70, 0, -16 },
                                                                           { "ceiling", "true peak ceiling in dBTP", -30, 0, -1 },
                                                                           { "limit", "0: stop short when the ceiling stops the gain, 1: reach the target with a true-peak limiter", 0, 1, 0 } } },
            { "deliverySpec", "Meet a delivery spec: integrated loudness within a tolerance of a target and the true peak under a ceiling (EBU R128: -23, 0.5, -1; ATSC A/85: -24, 2, -2; online: -16 or -14, 1, -1)",
              { { "target", "LUFS", -70, 0, -23 }, { "tolerance", "LU", 0.1, 10, 0.5 }, { "ceiling", "dBTP", -30, 0, -1 } } },
            { "dither", "Dither to a bit depth: the last step before saving at that depth", { { "bits", "0: 16 bits, 1: 24 bits", 0, 1, 0 },
                                                                                               { "shaping", "noise shaping: 0 none, 1 light, 2 strong", 0, 2, 1 } } },
            { "invert", "Invert the polarity", {} },
            { "reverse", "Play backwards", {} },
            { "removeDc", "Remove DC offset", {} },
            { "swapChannels", "Swap left and right", {} },
            { "invertLeft", "Invert the polarity of the left channel only (stereo)", {} },
            { "invertRight", "Invert the polarity of the right channel only (stereo)", {} },
            { "leftToRight", "Copy the left channel over the right (stereo)", {} },
            { "rightToLeft", "Copy the right channel over the left (stereo)", {} },
            { "mono", "Mix the whole file to mono", {} },
            { "stereo", "Make the whole file stereo", {} },
            { "balance", "Balance between channels", { { "pan", "-100 (left) to 100 (right)", -100, 100, 0 } } },
            { "stereoWidth", "Stereo width", { { "width", "% (0 mono, 100 unchanged, 200 widest)", 0, 200, 100 } } },
            { "multibandWidth", "Stereo width in three bands", { { "lowCrossover", "Hz", 20, 10000, 200 }, { "highCrossover", "Hz", 40, 20000, 4000 },
                                                                 { "low", "% for the lows", 0, 200, 100 }, { "mid", "% for the middle", 0, 200, 100 },
                                                                 { "high", "% for the highs", 0, 200, 100 } } },
            { "transientShaper", "Transient shaper in three bands: each band's attacks and sustain turned up or down",
              { { "lowCrossover", "Hz", 20, 10000, 200 }, { "highCrossover", "Hz, at least an octave above the low", 40, 20000, 3000 },
                { "lowAttack", "dB for the lows' attacks", -12, 12, 0 }, { "lowSustain", "dB for the lows' sustain", -12, 12, 0 },
                { "midAttack", "dB for the middle's attacks", -12, 12, 0 }, { "midSustain", "dB for the middle's sustain", -12, 12, 0 },
                { "highAttack", "dB for the highs' attacks", -12, 12, 0 }, { "highSustain", "dB for the highs' sustain", -12, 12, 0 },
                { "output", "dB", -24, 24, 0 }, { "linearPhase", "0: minimum-phase band split, 1: linear phase (peaks held)", 0, 1, 0 } } },
            { "exciter", "Exciter (saturation) in three bands, each driven into a curve and mixed back",
              { { "lowCrossover", "Hz", 20, 10000, 200 }, { "highCrossover", "Hz, at least an octave above the low", 40, 20000, 3000 },
                { "lowDrive", "dB into the curve for the lows (0 leaves them)", 0, 36, 0 }, { "lowCurve", "0 tube, 1 tape, 2 transistor", 0, 2, 0 }, { "lowMix", "% of the shaped lows", 0, 100, 100 },
                { "midDrive", "dB for the middle", 0, 36, 0 }, { "midCurve", "0 tube, 1 tape, 2 transistor", 0, 2, 0 }, { "midMix", "% of the shaped middle", 0, 100, 100 },
                { "highDrive", "dB for the highs", 0, 36, 0 }, { "highCurve", "0 tube, 1 tape, 2 transistor", 0, 2, 0 }, { "highMix", "% of the shaped highs", 0, 100, 100 },
                { "output", "dB", -24, 24, 0 }, { "linearPhase", "0: minimum-phase band split, 1: linear phase (peaks held)", 0, 1, 0 } } },
            { "echo", "Echo", { { "delay", "ms", 1, 5000, 250 }, { "feedback", "%", 0, 95, 30 } } },
            { "tremolo", "Tremolo", { { "rate", "Hz", 0.1, 50, 5 }, { "depth", "%", 0, 100, 50 } } },
            { "eqBand", "One EQ band", { { "type", "0 bell, 1 low shelf, 2 high shelf, 3 high-pass, 4 low-pass", 0, 4, 0 },
                                         { "frequency", "Hz", 20, 20000, 1000 }, { "gain", "dB (bell and shelves)", -48, 48, 0 },
                                         { "q", "Q (0.71 is a gentle slope)", 0.05, 50, 0.71 } } },
            { "compressor", "Compressor", { { "threshold", "dB", -80, 0, -20 }, { "ratio", "to 1", 1, 100, 4 }, { "knee", "dB", 0, 24, 6 },
                                            { "attack", "ms", 0.01, 1000, 10 }, { "release", "ms", 1, 5000, 100 }, { "makeup", "dB", -48, 48, 0 } } },
            { "limiter", "Limiter", { { "gain", "dB before the limiter", -48, 48, 0 }, { "ceiling", "dBFS", -48, 0, -1 }, { "release", "ms", 1, 5000, 50 },
                                      { "lookahead", "ms", 0.1, 50, 5 }, { "peaks", "0 sample peaks, 1 true peaks", 0, 1, 1 } } },
            { "maximizer", "Loudness maximizer", { { "gain", "dB", 0, 24, 3 }, { "ceiling", "dBTP", -24, 0, -1 },
                                                   { "character", "0 transparent, 1 balanced, 2 loud", 0, 2, 1 },
                                                   { "emphasis", "transient emphasis %", 0, 100, 0 } } },
            { "deEsser", "De-esser", { { "frequency", "Hz", 1000, 16000, 6000 }, { "threshold", "dB", -60, 0, -30 }, { "reduction", "dB", 0, 24, 6 },
                                       { "mode", "0 turn down the high band, 1 the whole sound", 0, 1, 0 } } },
            { "deplosive", "De-plosive (pops on p and b)", { { "corner", "Hz", 60, 400, 150 }, { "threshold", "dB over the typical lows", 3, 30, 10 },
                                                             { "reduction", "dB", 0, 40, 12 } } },
            { "breath", "Breath control", { { "threshold", "dB under the speech", 6, 40, 20 }, { "reduction", "dB", 0, 40, 12 } } },
            { "levelSpeech", "Level speech to an even loudness", { { "target", "LUFS", -40, -5, -20 }, { "boost", "largest boost dB", 0, 30, 12 },
                                                                   { "cut", "largest cut dB", 0, 30, 12 }, { "silence", "silence below, LUFS", -80, -20, -50 },
                                                                   { "speed", "fastest change dB/s", 1, 30, 30 } } },
            { "dereverb", "Reduce reverb", { { "time", "the room's reverb time in s", 0.1, 10, 1 }, { "reduction", "dB", 0, 30, 12 } } },
            { "chorus", "Chorus", { { "rate", "Hz", 0.01, 10, 0.8 }, { "delay", "ms", 0, 50, 20 }, { "depth", "ms", 0, 50, 5 },
                                    { "feedback", "-0.95 to 0.95", -0.95, 0.95, 0 }, { "mix", "%", 0, 100, 50 }, { "spread", "stereo degrees", 0, 180, 90 } } },
            { "flanger", "Flanger", { { "rate", "Hz", 0.01, 10, 0.25 }, { "delay", "ms", 0, 50, 2 }, { "depth", "ms", 0, 50, 2 },
                                      { "feedback", "-0.95 to 0.95", -0.95, 0.95, 0.5 }, { "mix", "%", 0, 100, 50 }, { "spread", "stereo degrees", 0, 180, 90 } } },
            { "phaser", "Phaser", { { "rate", "Hz", 0.01, 10, 0.5 }, { "low", "Hz", 20, 20000, 200 }, { "high", "Hz", 20, 20000, 4000 },
                                    { "stages", "0 to 5 for 2, 4, 6, 8, 10 or 12 stages", 0, 5, 1 }, { "feedback", "-0.95 to 0.95", -0.95, 0.95, 0.5 },
                                    { "mix", "%", 0, 100, 50 }, { "spread", "stereo degrees", 0, 180, 90 } } },
            { "reverb", "Reverb", { { "preDelay", "ms", 0, 200, 20 }, { "decay", "s", 0.1, 20, 1.5 }, { "size", "%", 50, 150, 100 },
                                    { "damping", "%", 0, 100, 50 }, { "width", "%", 0, 100, 100 }, { "mix", "%", 0, 100, 25 } } },
            { "centre", "Remove the centre of a stereo mix (what is the same in both channels, such as a lead vocal) between two frequencies, or keep it alone",
              { { "keep", "0: remove the centre, 1: keep the centre alone", 0, 1, 0 }, { "low", "Hz", 20, 20000, 100 }, { "high", "Hz, above low", 20, 20000, 8000 },
                { "reduction", "dB", 0, 40, 20 } } },
            { "phase", "Automatic phase correction of a stereo file: line up a channel that lags the other, and turn over one found upside down",
              { { "most", "the most offset looked for, ms", 0.1, 50, 5 }, { "turnOver", "1: turn over a channel found upside down, 0: leave it", 0, 1, 1 } } },
            { "extremeStretch", "Extreme stretch: many times longer, smeared into a texture (changes the file's length)",
              { { "factor", "times as long", 1, 1000, 8 }, { "window", "s", 0.05, 2, 0.25 } } },
            { "pitchCorrect", "Pitch correction of a solo voice or instrument to a key's notes",
              { { "key", "0 C, 1 C#, 2 D, 3 D#, 4 E, 5 F, 6 F#, 7 G, 8 G#, 9 A, 10 A#, 11 B", 0, 11, 0 },
                { "scale", "0 chromatic (every note), 1 major, 2 minor", 0, 2, 0 }, { "speed", "ms to reach the note (0 instant)", 0, 500, 20 },
                { "strength", "%", 0, 100, 100 } } },
            { "removeHum", "Remove mains hum and its harmonics with narrow notches", { { "frequency", "Hz: 50 or 60, or any hum", 20, 1000, 50 },
                                                                                        { "harmonics", "how many multiples to notch", 1, 40, 8 },
                                                                                        { "q", "notch narrowness (5 wide, 200 narrow)", 5, 200, 30 } } },
            { "declip", "Repair clipping: rebuild flattened peaks", { { "threshold", "% of the peak counted as clipped", 50, 100, 99 },
                                                                      { "keepPeak", "1: scale so the rebuilt peaks reach the old level, 0: let them rise above it", 0, 1, 1 } } },
            { "clickRepair", "Click repair: remove clicks, crackle and mouth clicks", { { "threshold", "dB a click stands above the background (lower finds more)", 3, 60, 18 },
                                                                                        { "length", "ms: longer events are left", 0.1, 20, 3 },
                                                                                        { "voice", "1 for speech (mouth de-click), 0 otherwise", 0, 1, 0 } } },
            { "noiseReduction", "Noise reduction from a print: a range of the noise alone (printStart to printEnd, seconds) is learnt, then lowered in the range",
              { { "printStart", "s", 0, 1.0e7, 0 }, { "printEnd", "s, at least about 0.1 s after printStart", 0, 1.0e7, 0.5 },
                { "reduction", "dB", 0, 60, 12 }, { "threshold", "dB above the print counted as signal", -10, 20, 3 } } },
            { "adaptiveDenoise", "Adaptive noise reduction: follows changing noise with no print", { { "reduction", "dB", 0, 40, 12 },
                                                                                                    { "threshold", "dB above the tracked noise counted as signal", 0, 12, 3 },
                                                                                                    { "tracking", "s", 0.5, 5, 1.5 } } },
            { "dialogueIsolation", "Lower everything that isn't speech", { { "reduction", "dB", 0, 40, 12 }, { "sensitivity", "how readily sound counts as speech, %", 0, 100, 50 } } },
            { "spill", "Lower wind, clothing rustle and bleed under speech", { { "wind", "dB", 0, 40, 12 }, { "corner", "wind's top, Hz", 60, 400, 150 },
                                                                               { "rustle", "dB", 0, 40, 12 }, { "bleed", "dB", 0, 40, 12 },
                                                                               { "bleedThreshold", "dB under the speech that counts as bleed", 6, 40, 20 } } },
            { "ambienceMatch", "Fill gaps and quiet places with room tone learnt from a range of the room alone (printStart to printEnd, seconds)",
              { { "printStart", "s", 0, 1.0e7, 0 }, { "printEnd", "s", 0, 1.0e7, 0.5 }, { "level", "dB against the print", -24, 12, 0 },
                { "fillQuiet", "1: only where quieter than the print, 0: add everywhere", 0, 1, 1 } } },
            { "wowFlutter", "Correct tape or vinyl wow and flutter (slow pitch drift)", { { "fastest", "Hz: faster drift is left (vibrato)", 0.5, 20, 4 },
                                                                                          { "amount", "%", 0, 100, 100 } } },
            { "azimuth", "Azimuth correction: line up a stereo tape's channels as they drift", { { "most", "ms looked for", 0.5, 50, 5 }, { "amount", "%", 0, 100, 100 } } },
            { "spectralRecovery", "Rebuild highs lost to a low-pass (old MP3s, phone lines)", { { "cutoff", "Hz where the highs stop (0: found from the audio, else 1000 to 16000)", 0, 16000, 0 },
                                                                                                { "level", "dB against the continued slope", -24, 6, -3 },
                                                                                                { "highest", "Hz rebuilt up to", 2000, 20000, 16000 } } },
            { "rebalance", "Rebalance a mix: raise or lower the voice, bass, drums and the rest", { { "voice", "dB", -40, 12, 0 }, { "bass", "dB", -40, 12, 0 },
                                                                                                    { "drums", "dB", -40, 12, 0 }, { "rest", "dB", -40, 12, 0 },
                                                                                                    { "corner", "bass's top, Hz", 60, 300, 150 } } },
            { "dialogueContour", "Reshape the pitch at the end of each spoken phrase (turn a question into a statement)",
              { { "semitones", "where the ending lands", -12, 12, -2 }, { "ending", "s of the phrase's end reshaped", 0.1, 1.5, 0.4 },
                { "curve", "-1 early, 0 straight, 1 late", -1, 1, 0 } } },
            { "spectralAttenuate", "Raise or lower one band of frequencies in the range", { { "low", "Hz", 0, 96000, 1000 }, { "high", "Hz, above low", 0, 96000, 2000 },
                                                                                             { "db", "dB", -60, 24, -12 } } },
            { "spectralRemove", "Remove one band of frequencies in the range entirely", { { "low", "Hz", 0, 96000, 1000 }, { "high", "Hz, above low", 0, 96000, 2000 } } },
            { "graphicEq10", "10-band graphic EQ (octaves from 31.5 Hz to 16 kHz)", { { "hz31", "dB", -12, 12, 0 }, { "hz63", "dB", -12, 12, 0 }, { "hz125", "dB", -12, 12, 0 }, { "hz250", "dB", -12, 12, 0 }, { "hz500", "dB", -12, 12, 0 }, { "hz1k", "dB", -12, 12, 0 }, { "hz2k", "dB", -12, 12, 0 }, { "hz4k", "dB", -12, 12, 0 }, { "hz8k", "dB", -12, 12, 0 }, { "hz16k", "dB", -12, 12, 0 } } },
            { "multibandCompressor", "Three-band compressor", { { "lowCrossover", "Hz", 20, 20000, 200 }, { "highCrossover", "Hz", 20, 20000, 2000 }, { "output", "dB", -24, 24, 0 },
                                                                 { "lowThreshold", "dBFS", -80, 0, -20 }, { "lowRatio", ":1", 1, 100, 2 }, { "lowAttack", "ms", 0.01, 1000, 10 },
                                                                 { "lowRelease", "ms", 1, 5000, 100 }, { "lowMakeup", "dB", -48, 48, 0 },
                                                                 { "midThreshold", "dBFS", -80, 0, -20 }, { "midRatio", ":1", 1, 100, 2 }, { "midAttack", "ms", 0.01, 1000, 10 },
                                                                 { "midRelease", "ms", 1, 5000, 100 }, { "midMakeup", "dB", -48, 48, 0 },
                                                                 { "highThreshold", "dBFS", -80, 0, -20 }, { "highRatio", ":1", 1, 100, 2 }, { "highAttack", "ms", 0.01, 1000, 10 },
                                                                 { "highRelease", "ms", 1, 5000, 100 }, { "highMakeup", "dB", -48, 48, 0 } } },
            { "noiseGate", "Silence everything quieter than a level for at least a length", { { "level", "dBFS", -120, 0, -60 }, { "length", "s", 0.001, 600, 0.5 } } },
            { "gainRamp", "Gain that changes evenly across the range", { { "from", "dB at the start", -96, 24, 0 }, { "to", "dB at the end", -96, 24, -6 } } },
            { "panRamp", "Pan (balance) that moves evenly across the range", { { "from", "-100 left to 100 right", -100, 100, -100 }, { "to", "-100 to 100", -100, 100, 100 } } },
            { "fadeEdges", "Short fades at both edges of the range (stops clicks at the edits)", { { "ms", "ms", 0.1, 10000, 10 },
                                                                                                   { "shape", "0 S-curve, 1 linear, 2 equal power, 3 slow, 4 fast", 0, 4, 0 } } },
            { "crossfadeLoop", "Crossfade the range's end into its start so it loops without a click", { { "ms", "ms", 0.1, 10000, 50 } } },
            { "silenceOutside", "Silence everything outside the range", {} },
            { "silenceLeft", "Silence the left channel in the range", {} },
            { "silenceRight", "Silence the right channel in the range", {} },
            { "normalizeRegions", "Normalize each region on its own (the range is ignored)", { { "db", "peak in dBFS", -48, 0, -1 } } },
            { "fadeRegions", "Fade in and out at each region's edges (the range is ignored)", { { "ms", "ms", 0.1, 10000, 10 },
                                                                                               { "shape", "0 S-curve, 1 linear, 2 equal power, 3 slow, 4 fast", 0, 4, 0 } } },
            { "reverseRegions", "Reverse each region in place (the range is ignored)", {} },
            { "shortenPauses", "Shorten every pause in the whole file (quieter than a level) to a length (changes the file's length; the range is ignored)",
              { { "level", "dBFS", -120, 0, -50 }, { "length", "s each pause is left at", 0.001, 600, 0.5 } } },
            { "generateTone", "Insert a tone or sweep at the range's start (changes the file's length)",
              { { "wave", "0 sine, 1 square, 2 triangle, 3 sawtooth", 0, 3, 0 }, { "frequency", "Hz", 1, 20000, 1000 }, { "endFrequency", "Hz (a sweep when it differs)", 1, 20000, 1000 },
                { "level", "peak dBFS", -96, 0, -12 }, { "length", "s", 0.001, 600, 1 }, { "fade", "ms", 0, 1000, 5 } } },
            { "generateNoise", "Insert noise at the range's start (changes the file's length)",
              { { "colour", "0 white, 1 pink, 2 brown", 0, 2, 0 }, { "level", "RMS dBFS (at most -6 white, -20 pink or brown)", -96, -6, -20 },
                { "length", "s", 0.001, 600, 1 }, { "fade", "ms", 0, 1000, 5 } } },
            { "stretch", "Change the length, keeping the pitch", { { "percent", "the new length in % of now", 50, 200, 100 } } },
            { "pitch", "Change the pitch, keeping the length", { { "semitones", "semitones", -12, 12, 0 } } },
        };
        return list;
    }

    const Effect* effectFor (const torq::String& kind)
    {
        for (auto& e : effects())
            if (kind == e.kind)
                return &e;

        return nullptr;
    }

    //==============================================================================
    torq::var object (std::initializer_list<std::pair<const char*, torq::var>> fields)
    {
        auto o = std::make_unique<torq::DynamicObject>();

        for (auto& [name, value] : fields)
            o->setProperty (name, value);

        return torq::var (o.release());
    }

    torq::var failure (const torq::String& error)    { return object ({ { "ok", false }, { "error", error } }); }

    double round (double x, int places)
    {
        const auto scale = std::pow (10.0, places);
        return std::round (x * scale) / scale;
    }

    torq::var decibels (double x)    { return std::isfinite (x) ? torq::var (round (x, 2)) : torq::var ("-inf"); }

    bool isNumber (const torq::var& v)   { return v.isInt() || v.isInt64() || v.isDouble(); }

    torq::String stripMarkdownFence (const torq::String& raw)
    {
        auto t = raw.trim();
        if (! t.startsWith ("```"))
            return t;

        t = t.substring (3);
        const auto nl = t.indexOfChar ('\n');
        const auto cr = t.indexOfChar ('\r');
        const auto lineEnd = (nl >= 0 && cr >= 0) ? torq::jmin (nl, cr) : torq::jmax (nl, cr);

        if (lineEnd >= 0)
        {
            const auto firstLine = t.substring (0, lineEnd).trim();
            if (! firstLine.startsWithChar ('{') && ! firstLine.startsWithChar ('['))
                t = t.substring (lineEnd + 1);
        }
        else
        {
            const auto s = t.trimStart();
            if (s.startsWithIgnoreCase ("json"))
            {
                const auto after = s.substring (4);
                if (after.isEmpty() || torq::CharacterFunctions::isWhitespace (after[0]) || after[0] == '{' || after[0] == '[')
                    t = after;
            }
        }

        t = t.trim();
        if (t.endsWith ("```"))
            t = t.dropLastCharacters (3).trim();

        return t;
    }

    bool isSecondsField (const torq::String& fieldName, const torq::String& description)
    {
        const auto f = fieldName.toLowerCase();
        for (auto* sec : { "seconds", "start", "end", "at", "time", "min_seconds", "fade_in", "fade_out",
                           "loop_length", "loop_start", "loop_end", "printstart", "printend", "decay",
                           "tracking", "window", "ending" })
            if (f == sec)
                return true;

        if (f.endsWith ("_ms") || f == "ms" || f == "delay" || f == "attack" || f == "release" || f == "lookahead" || f == "predelay")
            return false;

        const auto d = description.toLowerCase();
        return d.contains ("seconds") && ! d.contains ("ms");
    }

    bool isMillisecondsField (const torq::String& fieldName)
    {
        const auto f = fieldName.toLowerCase();
        return f == "ms" || f.endsWith ("_ms") || f == "delay" || f == "attack" || f == "release" || f == "lookahead" || f == "predelay";
    }

    std::optional<double> parseCoercedNumber (const torq::String& raw, const torq::String& fieldName, const torq::String& description)
    {
        const auto t = raw.trim();
        if (t.isEmpty())
            return std::nullopt;

        if (t.containsIgnoreCase ("inf") || t.contains (torq::CharPointer_UTF8 ("\xe2\x88\x9e")))
            return std::nullopt;

        int pos = 0;
        if (t[pos] == '+' || t[pos] == '-')
            ++pos;

        bool hasDigit = false;
        while (pos < t.length() && torq::CharacterFunctions::isDigit (t[pos]))
        {
            hasDigit = true;
            ++pos;
        }

        if (pos < t.length() && t[pos] == '.')
        {
            ++pos;
            while (pos < t.length() && torq::CharacterFunctions::isDigit (t[pos]))
            {
                hasDigit = true;
                ++pos;
            }
        }

        if (! hasDigit)
            return std::nullopt;

        if (pos < t.length() && (t[pos] == 'e' || t[pos] == 'E'))
        {
            int expPos = pos + 1;
            if (expPos < t.length() && (t[expPos] == '+' || t[expPos] == '-'))
                ++expPos;

            bool expDigits = false;
            while (expPos < t.length() && torq::CharacterFunctions::isDigit (t[expPos]))
            {
                expDigits = true;
                ++expPos;
            }

            if (expDigits)
                pos = expPos;
        }

        const double baseVal = t.substring (0, pos).getDoubleValue();
        if (! std::isfinite (baseVal))
            return std::nullopt;

        const auto suffix = t.substring (pos).trim().toLowerCase();
        if (suffix.isEmpty())
            return baseVal;

        if (suffix == "khz")
            return baseVal * 1000.0;

        if (suffix == "ms" || suffix == "msec" || suffix == "msecs" || suffix == "millisecond" || suffix == "milliseconds")
            return isSecondsField (fieldName, description) ? baseVal * 0.001 : baseVal;

        if (suffix == "s" || suffix == "sec" || suffix == "secs" || suffix == "second" || suffix == "seconds")
            return isMillisecondsField (fieldName) ? baseVal * 1000.0 : baseVal;

        for (auto* unit : { "db", "dbfs", "dbtp", "lufs", "lu", "bpm", "%", "percent", "hz",
                            "st", "semitone", "semitones", "bar", "bars", "beat", "beats",
                            "deg", "degrees", "x", ":1" })
            if (suffix == unit)
                return baseVal;

        return std::nullopt;
    }

    torq::var coerceValueAgainstSchema (torq::var value, const torq::var& schema, const torq::String& fieldName)
    {
        if (! schema.isObject())
            return value;

        const auto& typeVar = schema["type"];
        if (typeVar.isArray())
            return value; // union type such as ["string", "number", "boolean"]: preserve original value

        const auto type = typeVar.toString().trim().toLowerCase();
        const auto desc = schema["description"].toString();

        if (type == "boolean")
        {
            if (value.isBool())
                return value;

            if (value.isString())
            {
                const auto s = value.toString().trim().toLowerCase();
                if (s == "true" || s == "yes" || s == "1" || s == "on")
                    return torq::var (true);
                if (s == "false" || s == "no" || s == "0" || s == "off")
                    return torq::var (false);
            }
            else if (isNumber (value))
            {
                const auto n = (double) value;
                if (torq::approximatelyEqual (n, 0.0))
                    return torq::var (false);
                if (torq::approximatelyEqual (n, 1.0))
                    return torq::var (true);
            }

            return value;
        }

        if (type == "number" || type == "integer")
        {
            if (value.isString())
            {
                if (const auto num = parseCoercedNumber (value.toString(), fieldName, desc))
                {
                    if (type == "integer")
                    {
                        const auto rounded = (torq::int64) std::llround (*num);
                        if (rounded >= std::numeric_limits<int>::min() && rounded <= std::numeric_limits<int>::max())
                            return torq::var ((int) rounded);
                        return torq::var (rounded);
                    }
                    return torq::var (*num);
                }
            }
            else if (type == "integer" && value.isDouble())
            {
                const auto rounded = (torq::int64) std::llround ((double) value);
                if (rounded >= std::numeric_limits<int>::min() && rounded <= std::numeric_limits<int>::max())
                    return torq::var ((int) rounded);
                return torq::var (rounded);
            }

            return value;
        }

        if (type == "array")
        {
            if (value.isString())
            {
                torq::var parsedArr;
                if (torq::JSON::parse (stripMarkdownFence (value.toString()), parsedArr).wasOk() && parsedArr.isArray())
                    value = parsedArr;
            }

            if (auto* arr = value.getArray())
            {
                const auto& itemSchema = schema["items"];
                if (itemSchema.isObject())
                {
                    torq::Array<torq::var> out;
                    out.ensureStorageAllocated (arr->size());
                    for (const auto& elem : *arr)
                        out.add (coerceValueAgainstSchema (elem, itemSchema, fieldName));
                    return torq::var (out);
                }
            }

            return value;
        }

        if (type == "object" || schema.hasProperty ("properties") || schema.hasProperty ("additionalProperties"))
        {
            if (value.isString())
            {
                torq::var parsedObj;
                if (torq::JSON::parse (stripMarkdownFence (value.toString()), parsedObj).wasOk() && parsedObj.isObject())
                    value = parsedObj;
            }

            if (auto* obj = value.getDynamicObject())
            {
                const auto& props = schema["properties"];
                const auto& addProps = schema["additionalProperties"];
                auto coerced = std::make_unique<torq::DynamicObject>();

                for (const auto& entry : obj->getProperties())
                {
                    const auto key = entry.name.toString();
                    if (props.isObject() && props.hasProperty (entry.name))
                        coerced->setProperty (entry.name, coerceValueAgainstSchema (entry.value, props[entry.name], key));
                    else if (addProps.isObject())
                        coerced->setProperty (entry.name, coerceValueAgainstSchema (entry.value, addProps, key));
                    else
                        coerced->setProperty (entry.name, entry.value);
                }

                return torq::var (coerced.release());
            }
        }

        return value;
    }

    struct SessionTrackDigest
    {
        torq::String name;
        float gainDb = 0.0f;
        float pan = 0.0f;
        bool mute = false;
        bool solo = false;
        torq::uint32 outputBusId = 0;
        size_t sendCount = 0;
        SpatialRole spatialRole = SpatialRole::bed;
        float surroundZ = 0.0f;
        BinauralMode binauralMode = BinauralMode::mid;
        torq::uint32 duckingKeyId = 0;
        float duckingAmountDb = 0.0f;
    };

    struct SessionDigest
    {
        double tempo = 120.0;
        int beatsPerBar = 4;
        bool spatial = false;
        SpatialMonitorMode spatialMonitor = SpatialMonitorMode::binaural;
        size_t trackCount = 0;
        size_t patternCount = 0;
        size_t sceneCount = 0;
        size_t markerCount = 0;
        std::map<torq::uint32, SessionTrackDigest> tracks;
    };

    SessionDigest captureSessionDigest (const SessionState& s)
    {
        SessionDigest d;
        d.tempo = s.tempo;
        d.beatsPerBar = s.beatsPerBar;
        d.spatial = s.spatial;
        d.spatialMonitor = s.spatialMonitor;
        d.trackCount = s.tracks.size();
        d.patternCount = s.patterns.size();
        d.sceneCount = s.scenes.size();
        d.markerCount = s.markers.size();

        for (const auto& t : s.tracks)
        {
            d.tracks[t.id] = { t.name, t.gainDb, t.pan, t.mute, t.solo, t.outputBusId, t.sends.size(),
                               t.spatialRole, t.surroundPan.z, t.binauralMode,
                               t.ducking.keyTrackId, t.ducking.amountDb };
        }

        return d;
    }

    torq::String sessionDeltaSummary (const SessionDigest& before, const SessionDigest& after)
    {
        torq::StringArray parts;

        if (! torq::approximatelyEqual (before.tempo, after.tempo))
            parts.add ("tempo " + torq::String (before.tempo, 1) + " -> " + torq::String (after.tempo, 1) + " BPM");

        if (before.beatsPerBar != after.beatsPerBar)
            parts.add ("meter " + torq::String (before.beatsPerBar) + "/4 -> " + torq::String (after.beatsPerBar) + "/4");

        if (before.spatial != after.spatial || (after.spatial && before.spatialMonitor != after.spatialMonitor))
            parts.add ("spatial " + torq::String (before.spatial ? spatialMonitorModeName (before.spatialMonitor) : "off")
                       + " -> " + torq::String (after.spatial ? spatialMonitorModeName (after.spatialMonitor) : "off"));

        if (before.trackCount != after.trackCount)
            parts.add ("tracks " + torq::String ((int) before.trackCount) + " -> " + torq::String ((int) after.trackCount));

        if (before.patternCount != after.patternCount)
            parts.add ("patterns " + torq::String ((int) before.patternCount) + " -> " + torq::String ((int) after.patternCount));

        if (before.sceneCount != after.sceneCount)
            parts.add ("scenes " + torq::String ((int) before.sceneCount) + " -> " + torq::String ((int) after.sceneCount));

        if (before.markerCount != after.markerCount)
            parts.add ("markers " + torq::String ((int) before.markerCount) + " -> " + torq::String ((int) after.markerCount));

        for (const auto& [id, afterT] : after.tracks)
        {
            const auto it = before.tracks.find (id);
            if (it == before.tracks.end())
                continue;

            const auto& beforeT = it->second;
            if (std::abs (beforeT.gainDb - afterT.gainDb) >= 0.05f)
                parts.add (afterT.name + " vol " + torq::String (beforeT.gainDb, 1) + " -> " + torq::String (afterT.gainDb, 1) + " dB");

            if (std::abs (beforeT.pan - afterT.pan) >= 0.005f)
                parts.add (afterT.name + " pan " + torq::String ((int) std::round (beforeT.pan * 100.0f)) + "% -> "
                           + torq::String ((int) std::round (afterT.pan * 100.0f)) + "%");

            if (beforeT.mute != afterT.mute)
                parts.add (afterT.name + " mute " + torq::String (beforeT.mute ? "on" : "off") + " -> " + torq::String (afterT.mute ? "on" : "off"));

            if (beforeT.solo != afterT.solo)
                parts.add (afterT.name + " solo " + torq::String (beforeT.solo ? "on" : "off") + " -> " + torq::String (afterT.solo ? "on" : "off"));

            if (beforeT.spatialRole != afterT.spatialRole)
                parts.add (afterT.name + " role " + spatialRoleName (beforeT.spatialRole) + " -> " + spatialRoleName (afterT.spatialRole));

            if (std::abs (beforeT.surroundZ - afterT.surroundZ) >= 0.01f)
                parts.add (afterT.name + " Z " + torq::String (beforeT.surroundZ, 2) + " -> " + torq::String (afterT.surroundZ, 2));

            if (beforeT.binauralMode != afterT.binauralMode)
                parts.add (afterT.name + " binaural " + binauralModeName (beforeT.binauralMode) + " -> " + binauralModeName (afterT.binauralMode));

            if (beforeT.duckingKeyId != afterT.duckingKeyId || (afterT.duckingKeyId != 0 && std::abs (beforeT.duckingAmountDb - afterT.duckingAmountDb) >= 0.05f))
                parts.add (afterT.name + " ducking " + (beforeT.duckingKeyId != 0 ? torq::String (beforeT.duckingAmountDb, 1) + " dB" : torq::String ("off"))
                           + " -> " + (afterT.duckingKeyId != 0 ? torq::String (afterT.duckingAmountDb, 1) + " dB" : torq::String ("off")));

            if (parts.size() >= 4)
                break;
        }

        return parts.joinIntoString (", ");
    }

    //==============================================================================
    // The tool definitions, as JSON. Times are seconds from the start of the file.
    torq::String effectCatalogue()
    {
        torq::String text;

        for (auto& e : effects())
        {
            text << e.kind << ": " << e.meaning;

            if (! e.settings.empty())
            {
                torq::StringArray parts;

                for (auto& s : e.settings)
                    parts.add (torq::String (s.id) + " (" + s.meaning + ", " + torq::String (s.low) + " to " + torq::String (s.high)
                               + ", default " + torq::String (s.fallback) + ")");

                text << ". Settings: " << parts.joinIntoString ("; ");
            }

            text << ".\n";
        }

        return text;
    }
}

//==============================================================================
torq::var Workspace::toolDefinitions()
{
    static const torq::var tools = []
    {
        const auto range = R"("start": { "type": "number", "description": "seconds; leave out start and end for the selection, or the whole file without one" },
                              "end": { "type": "number", "description": "seconds" })";

        torq::String json = R"([
  { "name": "get_state", "description": "The file: name, sample rate, channels, length, the selection, markers and the effect chain's size. Call this first.",
    "parameters": { "type": "object", "properties": {} } },
  { "name": "measure", "description": "Measure a range: integrated loudness (LUFS), loudness range (LU), maximum short-term loudness, true peak (dBTP), sample peak, and each channel's peak, RMS and DC offset, and the stereo correlation.",
    "parameters": { "type": "object", "properties": { RANGE } } },
  { "name": "spectrum", "description": "The long-term spectrum of a range: the level in dBFS of each octave band from 31.5 Hz to 16 kHz.",
    "parameters": { "type": "object", "properties": { RANGE } } },
  { "name": "find", "description": "Find sounds (stretches above the threshold between quiet stretches), silences (quiet stretches with sound on both sides) or clipping. Returns their times, at most 100.",
    "parameters": { "type": "object", "properties": {
      "what": { "type": "string", "enum": ["sounds", "silences", "clipping"] },
      "threshold_db": { "type": "number", "description": "dBFS; default -50 for sounds and silences, -0.1 for clipping" },
      "min_seconds": { "type": "number", "description": "shortest quiet stretch that separates sounds or counts as a silence; default 0.3" } },
      "required": ["what"] } },
  { "name": "list_markers", "description": "The markers and regions, with their numbers, names and times.",
    "parameters": { "type": "object", "properties": {} } },
  { "name": "select", "description": "Set the selection that later tools work on when they are given no times. Give start and end, or all: true for the whole file, or none: true to clear it.",
    "parameters": { "type": "object", "properties": { RANGE, "all": { "type": "boolean" }, "none": { "type": "boolean" } } } },
  { "name": "edit", "description": "Run one of Torqwave's effects or edits on a range. Settings not given take their defaults. The kinds:\nEFFECTS",
    "parameters": { "type": "object", "properties": {
      "kind": { "type": "string", "enum": [KINDS] },
      "settings": { "type": "object", "description": "the kind's settings by name, as numbers", "additionalProperties": { "type": "number" } },
      RANGE },
      "required": ["kind"] } },
  { "name": "fade", "description": "Fade in at the start of a range, or out at its end.",
    "parameters": { "type": "object", "properties": {
      "direction": { "type": "string", "enum": ["in", "out"] },
      "seconds": { "type": "number", "description": "the fade's length; default the whole range" },
      "shape": { "type": "string", "enum": ["s-curve", "linear", "equal-power", "slow", "fast"], "description": "default s-curve" },
      RANGE },
      "required": ["direction"] } },
  { "name": "trim_silence", "description": "Cut the quiet ends off the file: everything before the first and after the last moment above the threshold.",
    "parameters": { "type": "object", "properties": { "threshold_db": { "type": "number", "description": "dBFS; default -60" } } } },
  { "name": "delete", "description": "Delete a range: the audio after it moves earlier.",
    "parameters": { "type": "object", "properties": { RANGE } } },
  { "name": "crop", "description": "Keep only a range and delete the rest.",
    "parameters": { "type": "object", "properties": { RANGE } } },
  { "name": "silence", "description": "Replace a range with silence, keeping its length.",
    "parameters": { "type": "object", "properties": { RANGE } } },
  { "name": "insert_silence", "description": "Insert silence at a time.",
    "parameters": { "type": "object", "properties": { "at": { "type": "number", "description": "seconds" }, "seconds": { "type": "number" } }, "required": ["at", "seconds"] } },
  { "name": "add_marker", "description": "Add a marker at a time, or a region from start to end.",
    "parameters": { "type": "object", "properties": { RANGE, "name": { "type": "string" } }, "required": ["start"] } },
  { "name": "rename_marker", "description": "Rename a marker or region by its number from list_markers.",
    "parameters": { "type": "object", "properties": { "number": { "type": "integer" }, "name": { "type": "string" } }, "required": ["number", "name"] } },
  { "name": "delete_marker", "description": "Delete a marker or region by its number from list_markers.",
    "parameters": { "type": "object", "properties": { "number": { "type": "integer" } }, "required": ["number"] } },
  { "name": "list_plugins", "description": "The plug-ins Torqwave knows: its built-in effects and the AU, VST3 and LV2 plug-ins on this computer, with a summary of what each does when the plug-in catalogue has one. Search by name, maker, category or summary.",
    "parameters": { "type": "object", "properties": { "search": { "type": "string" }, "instruments": { "type": "boolean", "description": "true for instruments only; default effects only" } } } },
  { "name": "describe_plugin", "description": "What the plug-in catalogue knows of a plug-in, without opening it: what it does and is for, its parameters (name, unit, range or choices, default) and its presets' names. Use it to choose a plug-in before adding one.",
    "parameters": { "type": "object", "properties": { "plugin": { "type": "string", "description": "its id or name from list_plugins" } }, "required": ["plugin"] } },
  { "name": "list_chain", "description": "The effect chain (the effects rack): each slot's number, plug-in and whether it is bypassed.",
    "parameters": { "type": "object", "properties": {} } },
  { "name": "add_plugin", "description": "Add an effect plug-in to the chain, by its id or name from list_plugins. Returns its slot number.",
    "parameters": { "type": "object", "properties": { "plugin": { "type": "string" }, "position": { "type": "integer", "description": "slot number to insert at; default the end" } }, "required": ["plugin"] } },
  { "name": "get_parameters", "description": "A slot's parameters: name, value as the plug-in shows it, and the choices for a switch or menu.",
    "parameters": { "type": "object", "properties": { "slot": { "type": "integer" }, "search": { "type": "string", "description": "only parameters whose name contains this" } }, "required": ["slot"] } },
  { "name": "set_parameters", "description": "Set a slot's parameters by name. Write each value as the plug-in shows it (\"-12 dB\", \"4:1\", \"2.5 kHz\") or as a choice's name. Returns what the plug-in took.",
    "parameters": { "type": "object", "properties": { "slot": { "type": "integer" },
      "values": { "type": "object", "description": "parameter name: value", "additionalProperties": { "type": ["string", "number", "boolean"] } } },
      "required": ["slot", "values"] } },
  { "name": "bypass_plugin", "description": "Bypass a slot, or turn it back on.",
    "parameters": { "type": "object", "properties": { "slot": { "type": "integer" }, "bypassed": { "type": "boolean" } }, "required": ["slot", "bypassed"] } },
  { "name": "move_plugin", "description": "Move a slot to another place in the chain.",
    "parameters": { "type": "object", "properties": { "slot": { "type": "integer" }, "to": { "type": "integer" } }, "required": ["slot", "to"] } },
  { "name": "remove_plugin", "description": "Remove a slot from the chain.",
    "parameters": { "type": "object", "properties": { "slot": { "type": "integer" } }, "required": ["slot"] } },
  { "name": "apply_chain", "description": "Render a range through the chain's plug-ins into the audio, then empty the chain (as Apply Effects Rack does), so they aren't heard twice.",
    "parameters": { "type": "object", "properties": { RANGE } } },
  { "name": "open_panel", "description": "Show or hide a Torqwave panel, window, or settings dialog (score, piano_roll, spatial, mixer, track_inspector, effects_rack, keyboard, sequencer, sequence_library, idea_board, sound_library, files, levels, spectrum, phase, tonal_balance, statistics, video, pitch_editor, selection, clip_properties, clip_list, markers, undo_history, session_notes, track_instrument, control_surface, audio_settings, plugins, shortcuts, settings, or user_guide).",
    "parameters": { "type": "object", "properties": { "panel": { "type": "string" }, "show": { "type": "boolean" } }, "required": ["panel"] } },
  { "name": "search_ui", "description": "Search Torqwave's live menus, submenus, keyboard shortcuts, settings/options, panels, and right-click context menus. Always call this when the user asks where a menu item, option, setting, shortcut, panel, or UI control lives.",
    "parameters": { "type": "object", "properties": {
      "query": { "type": "string", "description": "keywords to search for, e.g. \"automation\", \"spatial\", \"binaural\", \"adm\", \"midi learn\", \"theme\", \"export\", or \"rotate\". Empty lists top items in category." },
      "category": { "type": "string", "enum": ["all", "menu", "context_menu", "panel", "settings"], "description": "optional filter" },
      "limit": { "type": "integer", "description": "max results, default 20, up to 50" }
    } } }
])";

        torq::StringArray kinds;

        for (auto& e : effects())
            kinds.add (torq::String (e.kind).quoted());

        json = json.replace ("RANGE", range)
                   .replace ("KINDS", kinds.joinIntoString (", "))
                   .replace ("EFFECTS", torq::JSON::toString (effectCatalogue()).unquoted());

        torq::var parsed;
        const auto result = torq::JSON::parse (json, parsed);
        jassert (result.wasOk());
        torq::ignoreUnused (result);

        torq::Array<torq::var> list;

        if (auto* functions = parsed.getArray())
            for (auto& f : *functions)
                list.add (object ({ { "type", "function" }, { "function", f } }));

        return torq::var (list);
    }();

    return tools;
}

torq::String Workspace::instructions()
{
    return "You are the assistant inside Torqwave, an audio editor. The user asks for changes to the audio file open in it, "
           "and you make them with the tools. You work on a copy: the user sees your changes as a plan and decides whether to "
           "apply it, as one undo step. So make the changes asked for, then stop and say in a sentence or two what the plan "
           "does. Times are in seconds from the start of the file. Look before you change: call get_state first, and measure "
           "or find to choose settings from the audio itself rather than guessing. A file can have silence around its sound: when "
           "the request speaks of the sound (its start, its end, its last second), find where the sound is first. Change only "
           "what was asked. If the request "
           "is unclear or can't be done with these tools, make no changes and say so. Plug-ins are set through their "
           "parameters; you can't see or use their windows, so say when a plug-in needs something only its window offers. To "
           "choose a plug-in, read the summaries list_plugins gives and describe_plugin, and add only the one you will use, "
           "rather than adding plug-ins to look at them. A summary that begins \"Not known:\" means the catalogue doesn't know "
           "what that plug-in does. When the user asks where a menu option, setting, keyboard shortcut, panel, or right-click "
           "control is in Torqwave, call search_ui first instead of guessing, and use open_panel if they ask to open a window or panel.";
}

torq::var Workspace::tools() const
{
    if (! isSession() && ! isSequence())
        return toolDefinitions();

    // The session's or sequence's tools, and the plug-in/UI look tools so it can say what is there.
    auto list = isSequence() ? SequenceTools::toolDefinitions() : SessionTools::toolDefinitions();
    const auto fileTools = toolDefinitions();

    if (auto* file = fileTools.getArray())
        for (auto& t : *file)
            if (const auto name = t["function"]["name"].toString();
                name == "list_plugins" || name == "describe_plugin" || name == "open_panel" || name == "search_ui")
                list.add (t);

    return torq::var (list);
}

torq::String Workspace::systemMessage() const
{
    if (isSequence())
    {
        const auto& c = sequenceTools->getContext();
        const auto& q = c.sequence;
        torq::String open;
        open << "The Sequencer has " << q.name.quoted() << " open: " << (q.role.isNotEmpty() ? "a " + q.role + " part" : torq::String ("a part"))
             << (q.subRole.isNotEmpty() ? " (" + q.subRole + ")" : torq::String()) << ", " << q.beatsPerBar << " beats to a bar, "
             << torq::String (q.bars(), 2).trimCharactersAtEnd ("0").trimCharactersAtEnd (".") << " bars long"
             << (q.key.isNotEmpty() ? ", in " + q.key : torq::String (", with no key set"))
             << ", played on " << (c.instrument.isNotEmpty() ? c.instrument : torq::String ("no instrument yet"))
             << (c.instrumentAbout.isNotEmpty() ? " (" + c.instrumentAbout.trimCharactersAtEnd (".") + ")" : torq::String())
             << " at " << c.tempo << " BPM"
             << (c.sessionTempo > 0.0 ? "; the open session's tempo is " + torq::String (c.sessionTempo) + " BPM" : torq::String())
             << (c.sessionKey.isNotEmpty() ? "; the session is in " + c.sessionKey : torq::String()) << ". ";

        return "You are the assistant inside Torqwave, an audio editor with a Sequencer. The user asks you to write or look at the "
               "sequence open in it. You work on a copy: what you write is shown as a plan and goes in only when the user applies it, as "
               "one undo step; suggestions are shown for the user to apply. Change only what was asked. If the request is unclear or "
               "can't be done with these tools, make no changes and say so. When asked where a menu option, setting, shortcut, panel, "
               "or right-click control is in Torqwave, call search_ui first instead of guessing. "
               + open + SequenceTools::instructions();
    }

    if (! isSession())
        return instructions();

    return "You are the assistant inside Torqwave, an audio editor. The user asks for changes to the multitrack session open in it, "
           "and you make them with the tools. You work on a copy: the user sees your changes as a plan and decides whether to "
           "apply it, as one undo step. So make the changes asked for, then stop and say in a sentence or two what the plan does. "
           "Look before you change: call get_session first. Change only what was asked. If the request is unclear or can't be "
           "done with these tools, make no changes and say so. When asked where a menu option, setting, keyboard shortcut, panel, "
           "or right-click control is in Torqwave, call search_ui first instead of guessing (and use open_panel to open panels when asked). "
           + SessionTools::instructions();
}

//==============================================================================
Workspace::Workspace (Start s)
    : original (s.audio), audio (s.audio), sampleRate (s.sampleRate), selection (s.selection), markers (std::move (s.markers)),
      fileName (std::move (s.fileName)), plugins (std::move (s.plugins)), rackXml (std::move (s.rack)), formats (s.formats),
      catalogue (s.catalogue), uiCatalog (std::move (s.uiCatalog))
{
    // Always merge Torqwave's context-menu, panel, and interaction reference alongside the live menu/settings snapshot.
    std::set<torq::String> seenPaths;
    for (const auto& entry : uiCatalog)
        seenPaths.insert (entry.kind + "|" + entry.path.toLowerCase());

    for (auto& def : defaultUiCatalog())
    {
        const auto key = def.kind + "|" + def.path.toLowerCase();
        if (seenPaths.insert (key).second)
            uiCatalog.push_back (std::move (def));
    }
    if (s.session)
        sessionTools = std::make_unique<SessionTools> (std::move (*s.session), std::move (s.sessionName), steps, std::move (s.instruments),
                                                       [this] (const torq::String& wanted, torq::String& error) { return findPlugin (wanted, error, true); },
                                                       std::move (s.instrumentPresets), std::move (s.effects),
                                                       [this] (const torq::String& wanted, torq::String& error) { return findPlugin (wanted, error); });

    if (sessionTools != nullptr)
        sessionTools->setLibrary (std::move (s.library));

    if (s.sequence)
        sequenceTools = std::make_unique<SequenceTools> (std::move (*s.sequence), steps,
                                                         [this] (const torq::String& wanted, torq::String& error) { return findPlugin (wanted, error); });
}

Workspace::~Workspace() = default;

torq::String Workspace::secondsText (torq::int64 frame) const
{
    return torq::String ((double) frame / sampleRate, 3);
}

torq::String Workspace::rangeText (torq::Range<torq::int64> r) const
{
    if (audio != nullptr && r.getStart() == 0 && r.getEnd() == audio->getNumFrames())
        return "the whole file";

    return secondsText (r.getStart()) + " s to " + secondsText (r.getEnd()) + " s";
}

std::optional<torq::int64> Workspace::frameOf (const torq::var& seconds) const
{
    if (! isNumber (seconds) || ! std::isfinite ((double) seconds))
        return std::nullopt;

    return (torq::int64) std::llround ((double) seconds * sampleRate);
}

torq::Range<torq::int64> Workspace::rangeOf (const torq::var& args, torq::String& error) const
{
    const auto total = audio->getNumFrames();
    const auto hasStart = args.hasProperty ("start"), hasEnd = args.hasProperty ("end");

    if (! hasStart && ! hasEnd)
        return selection.isEmpty() ? torq::Range<torq::int64> (0, total) : selection;

    const auto start = hasStart ? frameOf (args["start"]) : std::optional<torq::int64> (0);
    const auto end = hasEnd ? frameOf (args["end"]) : std::optional<torq::int64> (total);

    if (! start || ! end)
    {
        error = "start and end must be numbers of seconds.";
        return {};
    }

    // A little past the end (a rounded length) is the end.
    const auto slack = (torq::int64) (sampleRate * 0.01);

    if (*start < 0 || *start >= total || *end > total + slack || *end <= *start)
    {
        error = "the range must be inside the file (0 to " + secondsText (total) + " s), with end after start.";
        return {};
    }

    return { *start, torq::jmin (*end, total) };
}

void Workspace::change (Snapshot next, const torq::String& step)
{
    audio = std::move (next);
    steps.add (step);
}

torq::String Workspace::fileDeltaSummary (const AudioDocument::Snapshot& before,
                                          const AudioDocument::Snapshot& after,
                                          double rate)
{
    if (before == nullptr || after == nullptr || before == after || rate <= 0.0)
        return {};

    const auto formatDb = [] (double db)
    {
        return std::isfinite (db) ? torq::String (db, 1) : torq::String ("-inf");
    };

    const auto peakDbOf = [] (const AudioDocument::Snapshot& snap) -> double
    {
        if (snap == nullptr || snap->getNumFrames() == 0)
            return -HUGE_VAL;

        const auto levels = AudioEdits::channelLevels (*snap, 0, snap->getNumFrames());
        double peak = 0.0;
        for (const auto& ch : levels)
            peak = torq::jmax (peak, (double) ch.peak);

        return peak > 0.0 ? torq::Decibels::gainToDecibels (peak, -300.0) : -HUGE_VAL;
    };

    torq::StringArray parts;

    if (before->getNumFrames() != after->getNumFrames())
    {
        parts.add ("length " + torq::String ((double) before->getNumFrames() / rate, 2)
                   + " s -> " + torq::String ((double) after->getNumFrames() / rate, 2) + " s");
    }

    if (before->getNumChannels() != after->getNumChannels())
        parts.add ("channels " + torq::String (before->getNumChannels()) + " -> " + torq::String (after->getNumChannels()));

    const double peakBefore = peakDbOf (before);
    const double peakAfter = peakDbOf (after);
    const bool peakDiffers = (std::isfinite (peakBefore) != std::isfinite (peakAfter))
                             || (std::isfinite (peakBefore) && std::abs (peakAfter - peakBefore) >= 0.05);

    if (peakDiffers)
        parts.add ("peak " + formatDb (peakBefore) + " -> " + formatDb (peakAfter) + " dBFS");

    const auto maxFrames = torq::jmax (before->getNumFrames(), after->getNumFrames());
    if (maxFrames > 0 && maxFrames <= (torq::int64) (rate * 600.0))
    {
        const auto loudBefore = Loudness::measure (*before, 0, before->getNumFrames(), rate);
        const auto loudAfter = Loudness::measure (*after, 0, after->getNumFrames(), rate);

        if (loudBefore.has_value() && loudAfter.has_value())
        {
            const double lb = loudBefore->integrated;
            const double la = loudAfter->integrated;
            const bool loudDiffers = (std::isfinite (lb) != std::isfinite (la))
                                     || (std::isfinite (lb) && std::abs (la - lb) >= 0.05);

            if (loudDiffers)
                parts.add ("loudness " + formatDb (lb) + " -> " + formatDb (la) + " LUFS");
        }
    }

    return parts.joinIntoString (", ");
}

torq::var Workspace::coerceToolArguments (const torq::String& tool,
                                          const torq::String& argumentsJson,
                                          const torq::var& toolDefs,
                                          torq::String& error)
{
    error = {};
    const auto cleaned = stripMarkdownFence (argumentsJson);

    if (cleaned.isEmpty())
        return torq::var (new torq::DynamicObject());

    torq::var parsed;
    if (! torq::JSON::parse (cleaned, parsed).wasOk())
    {
        error = "The arguments weren't valid JSON.";
        return {};
    }

    // Handle double-encoded JSON object string, e.g. "{\"bpm\": 128}".
    if (parsed.isString())
    {
        torq::var inner;
        const auto innerText = stripMarkdownFence (parsed.toString());
        if (innerText.startsWithChar ('{') && torq::JSON::parse (innerText, inner).wasOk() && inner.isObject())
            parsed = inner;
    }

    if (! parsed.isObject())
        parsed = torq::var (new torq::DynamicObject());

    if (auto* defs = toolDefs.getArray())
    {
        for (const auto& entry : *defs)
        {
            const auto& fn = entry.hasProperty ("function") ? entry["function"] : entry;
            if (fn["name"].toString() == tool)
            {
                const auto& paramsSchema = fn["parameters"];
                if (paramsSchema.isObject())
                    parsed = coerceValueAgainstSchema (parsed, paramsSchema, {});
                break;
            }
        }
    }

    return parsed;
}

torq::String Workspace::run (const torq::String& tool, const torq::String& argumentsJson)
{
    torq::String argError;
    const auto args = coerceToolArguments (tool, argumentsJson, tools(), argError);

    if (argError.isNotEmpty())
        return torq::JSON::toString (failure (argError), true);

    const auto oldSteps = steps;
    const auto audioBefore = audio;
    const std::optional<SessionDigest> sessionBefore = sessionTools != nullptr
        ? std::optional<SessionDigest> (captureSessionDigest (sessionTools->getState()))
        : std::nullopt;

    torq::var result;

    try
    {
        result = dispatch (tool, args);
    }
    catch (const std::exception& e)
    {
        result = failure (torq::String ("It failed: ") + e.what());
    }

    if (steps != oldSteps)
    {
        torq::String diffText;
        if (sessionTools != nullptr && sessionBefore.has_value())
            diffText = sessionDeltaSummary (*sessionBefore, captureSessionDigest (sessionTools->getState()));
        else if (audioBefore != audio)
            diffText = fileDeltaSummary (audioBefore, audio, sampleRate);

        const auto normalizedArgsJson = torq::JSON::toString (args, true);

        // Keep planSteps synchronized 1-to-1 with steps (even when a tool replaces/removes an earlier step).
        std::vector<PlanStep> synced;
        synced.reserve ((size_t) steps.size());
        size_t oldIdx = 0;
        int newIdx = 0;

        while (newIdx < steps.size() && oldIdx < planSteps.size())
        {
            if (planSteps[oldIdx].description == steps[newIdx])
            {
                synced.push_back (std::move (planSteps[oldIdx]));
                ++oldIdx;
                ++newIdx;
            }
            else
            {
                ++oldIdx;
            }
        }

        for (; newIdx < steps.size(); ++newIdx)
            synced.push_back ({ steps[newIdx], diffText, tool, normalizedArgsJson, true });

        planSteps = std::move (synced);
    }

    return torq::JSON::toString (result, true);
}

torq::var Workspace::dispatch (const torq::String& tool, const torq::var& a)
{
    if (tool == "open_panel")
        return openPanel (a);

    if (tool == "search_ui")
        return searchUi (a);

    if (sequenceTools != nullptr)
    {
        if (const auto result = sequenceTools->run (tool, a))
            return *result;

        if (tool == "list_plugins")     return listPlugins (a);
        if (tool == "describe_plugin")  return describePlugin (a);

        return failure ("There is no tool called " + tool.quoted() + " for a sequence.");
    }

    if (sessionTools != nullptr)
    {
        sessionTools->shouldStop = shouldStop;

        if (const auto result = sessionTools->run (tool, a))
            return *result;

        if (tool == "list_plugins")     return listPlugins (a);
        if (tool == "describe_plugin")  return describePlugin (a);

        return failure ("There is no tool called " + tool.quoted() + " for a session.");
    }

    if (audio == nullptr || audio->getNumFrames() == 0)
        return failure ("There is no audio open.");

    if (tool == "get_state")        return getState();
    if (tool == "measure")          return measure (a);
    if (tool == "spectrum")         return spectrum (a);
    if (tool == "find")             return find (a);
    if (tool == "list_markers")     return listMarkers();
    if (tool == "select")           return select (a);
    if (tool == "edit")             return edit (a);
    if (tool == "fade")             return fade (a);
    if (tool == "trim_silence")     return trimSilence (a);
    if (tool == "delete")           return cutOrCrop (a, false);
    if (tool == "crop")             return cutOrCrop (a, true);
    if (tool == "silence")          return silence (a);
    if (tool == "insert_silence")   return insertSilence (a);
    if (tool == "add_marker")       return addMarker (a);
    if (tool == "rename_marker")    return renameMarker (a);
    if (tool == "delete_marker")    return deleteMarker (a);
    if (tool == "list_plugins")     return listPlugins (a);
    if (tool == "describe_plugin")  return describePlugin (a);
    if (tool == "list_chain")       return listChain();
    if (tool == "add_plugin")       return addPlugin (a);
    if (tool == "get_parameters")   return getParameters (a);
    if (tool == "set_parameters")   return setParameters (a);
    if (tool == "bypass_plugin")    return bypassPlugin (a);
    if (tool == "move_plugin")      return movePlugin (a);
    if (tool == "remove_plugin")    return removePlugin (a);
    if (tool == "apply_chain")      return applyChain (a);

    return failure ("There is no tool called " + tool.quoted() + ".");
}

std::pair<torq::String, torq::String> Workspace::resolvePanelName (const torq::String& raw)
{
    auto k = raw.trim().toLowerCase().replaceCharacters ("/- ", "___");
    while (k.contains ("__"))
        k = k.replace ("__", "_");
    k = k.trimCharactersAtStart ("_").trimCharactersAtEnd ("_");

    if (k == "score" || k == "notation" || k == "score_notation" || k == "grand_staff")      return { "score", "Score / Notation" };
    if (k == "piano_roll" || k == "pianoroll" || k == "note_editor")                         return { "pianoRoll", "Piano Roll" };
    if (k == "spatial" || k == "spatial_monitor" || k == "spatial_renderer" || k == "3d_spatial" || k == "atmos" || k == "adm")
                                                                                             return { "spatial", "Spatial Renderer" };
    if (k == "mixer")                                                                        return { "mixer", "Mixer" };
    if (k == "track_inspector" || k == "inspector")                                          return { "inspector", "Track Inspector" };
    if (k == "effects_rack" || k == "rack" || k == "master_bus_effects")                     return { "rack", "Effects Rack" };
    if (k == "keyboard" || k == "on_screen_keyboard" || k == "midi_keyboard")                return { "keyboard", "On-Screen Keyboard" };
    if (k == "sequencer")                                                                    return { "sequencer", "Sequencer" };
    if (k == "sequence_library")                                                             return { "sequenceLibrary", "Sequence Library" };
    if (k == "idea_board" || k == "ideaboard")                                               return { "ideaBoard", "Idea Board" };
    if (k == "pattern_editor" || k == "patterneditor" || k == "channel_rack" || k == "channelrack" || k == "step_sequencer")
                                                                                             return { "patternEditor", "Pattern Editor" };
    if (k == "pattern_picker" || k == "patternpicker" || k == "patterns")                    return { "patternPicker", "Patterns" };
    if (k == "sound_library" || k == "soundlibrary")                                         return { "soundLibrary", "Sound Library" };
    if (k == "files" || k == "file_list")                                                    return { "files", "Files" };
    if (k == "levels" || k == "level_meter" || k == "meters")                                return { "levels", "Levels" };
    if (k == "spectrum" || k == "frequency_analysis" || k == "analyzer")                     return { "spectrum", "Frequency Analysis" };
    if (k == "phase" || k == "phase_meter" || k == "goniometer")                             return { "phase", "Phase Meter" };
    if (k == "tonal_balance" || k == "tonalbalance")                                         return { "tonalBalance", "Tonal Balance" };
    if (k == "statistics" || k == "amplitude_statistics")                                    return { "statistics", "Amplitude Statistics" };
    if (k == "video")                                                                        return { "video", "Video" };
    if (k == "pitch_editor" || k == "pitch")                                                 return { "pitch", "Pitch Editor" };
    if (k == "selection" || k == "selection_view")                                           return { "selection", "Selection/View" };
    if (k == "clip_properties" || k == "clipproperties")                                     return { "clipProperties", "Clip Properties" };
    if (k == "clip_list" || k == "cliplist")                                                 return { "clipList", "Clip List" };
    if (k == "markers" || k == "marker_list")                                                return { "markers", "Markers" };
    if (k == "undo_history" || k == "history")                                               return { "history", "Undo History" };
    if (k == "session_notes" || k == "notes")                                                return { "notes", "Session Notes" };
    if (k == "track_instrument" || k == "instrument" || k == "open_instrument")              return { "trackInstrument", "Track Instrument" };
    if (k == "control_surface" || k == "midi_learn" || k == "controllers")                   return { "controlSurface", "Control Surface" };
    if (k == "audio_settings" || k == "audio_device" || k == "audio_preferences")            return { "audioSettings", "Audio Settings" };
    if (k == "plugins" || k == "plugin_manager" || k == "vst" || k == "clap")                return { "plugins", "Plug-ins" };
    if (k == "shortcuts" || k == "keyboard_shortcuts" || k == "keybindings")                 return { "shortcuts", "Keyboard Shortcuts" };
    if (k == "settings" || k == "preferences" || k == "options" || k == "ai_settings")       return { "settings", "Settings" };
    if (k == "guide" || k == "user_guide" || k == "manual" || k == "help")                   return { "userGuide", "User Guide" };
    return {};
}

std::vector<Workspace::UiEntry> Workspace::defaultUiCatalog()
{
    return {
        { "context_menu", "Track Header / Track Lane Right-Click > Automation", "",
          "Show or hide automation lanes/envelopes for a track (Volume, Pan, 3D Surround X/Y/Height Z/Size/Width/LFE, Instrument and Effect parameters), switch per-track mode (Off, Read, Touch, Latch, Write), or clear envelopes. Also reachable via the 'A' button on each track header.", "", true, false },
        { "context_menu", "Track Header 'A' Button (Automation Envelopes & Mode)", "",
          "Click the A button on any track header in Multitrack view to set that track's automation mode (Off, Read, Touch, Latch, Write), show/hide Volume, Pan, Surround/3D, or Instrument/FX parameter automation envelopes, or clear envelopes.", "", true, false },
        { "context_menu", "Track Header / Track Lane Right-Click > 3D Spatial", "",
          "Enable 3D Spatial Master (7.1.2 Bed + up to 118 dynamic objects), route the track to 7.1.2 Bed or as a discrete 3D Object, toggle Stereo Object Pair, choose Binaural Room distance (Off, Near, Mid, Far), or open the 3D Spatial Monitor panel.", "spatial", true, false },
        { "context_menu", "Track Header Right-Click (Track Options)", "",
          "Automation submenu, 3D Spatial submenu, Folder, VCA, Group (1-8), Solo Safe, Invert Polarity, MIDI Learn, Instrument Track, Musical Timebase, 5.1/7.1 Track, Instrument chooser, Colour, Note, Hide, Delete Track/Bus/Folder, and Add Track/Instrument/Bus/Folder.", "", true, false },
        { "context_menu", "Audio / MIDI Clip Right-Click", "",
          "Switch takes, edit Clip Properties, Clip Effects, Convert to MIDI (Melody via YIN pitch tracking or Drums via 3-band transient detection + groove extraction), Edit in Place, Combine Sound, Add to Sound/Sequence Library, Colour, Lock, Mute, and Group/Ungroup clips.", "", true, false },
        { "panel", "Window > Spatial Renderer (3D Spatial Room Controls)", "",
          "Interactive 3D room wireframe: Left-drag moves the selected track in XY; Shift-drag or Scroll Wheel changes Height Z; Right-drag, Alt/Option-drag, or Middle-drag rotates/orbits the 3D room camera (Alt+scroll also orbits); Double-click resets the view; top-right buttons switch 3D, Top, Front, and Side camera angles. Includes Monitor Format (Binaural Headphones, Stereo, 5.1, 7.1, 7.1.2, 7.1.4, 9.1.6), 7.1.2 Bed vs 3D Object, Binaural Distance (Off/Near/Mid/Far), Elevation Z, Object Size, live BS.1770-4 LUFS/dBTP meters, and ADM BWF Export/Import.", "spatial", true, false },
        { "panel", "Window > Mixer (Channel Strips, Surround Pad & Scenes)", "",
          "Full multitrack mixer with per-track faders, pan, 3D Surround Pad (in surround/spatial sessions), FX insert slots, sends, solo/mute/polarity, Channel Strip presets (save/apply), and Mixer Scenes.", "mixer", true, false },
        { "panel", "Window > Track Inspector (Routing, Modulators & FX)", "",
          "Inspect selected track input/output routing, FX inserts, sends, Track-Level Modulators (tempo-synced/free LFOs and audio envelope followers targeting any plug-in parameter), and MIDI FX chain (Arpeggiator, Chord Trigger, Scale Lock, Note Echo).", "inspector", true, false },
        { "panel", "Window > Piano Roll (Note Editor, Ratchets, Grooves & Ghost Notes)", "",
          "Edit MIDI notes, velocity, per-note Ratchets (1x-8x), Micro-Timing offsets, Groove & Swing templates (MPC, Shuffle, extracted audio grooves), and cross-track Ghost Notes.", "pianoRoll", true, false },
        { "panel", "Window > Sequencing & Libraries > Pattern Editor (Channel Rack & Step Sequencer)", "",
          "FL-Studio-style multi-channel Pattern Editor (Channel Rack) with stacked instrument rows, beat-grouped step pads (8/12/16/32 steps per bar, 1-8 bars, swing), per-step velocity graph drawer, inline Piano Roll with sibling-channel ghost notes, PAT/SONG mode toggle, Split by Channel, and Save to Sequence Library.", "patternEditor", true, false },
        { "panel", "Window > Sequencing & Libraries > Pattern Picker (Drag & Brush Patterns onto Multitrack)", "",
          "Session Pattern Picker sidebar listing all multi-channel patterns with live note previews. Drag patterns onto Multitrack with live grid-snapped ghost previews, arm Pattern Brush to stamp linked clips across the timeline, right-click placed clips for Make Unique / Split by Channel / Unlink, or drag sequences from Sequence Library to import as patterns.", "patternPicker", true, false },
        { "panel", "Window > Score / Notation (Grand Staff & MusicXML)", "",
          "Grand-staff treble/bass notation editor with direct note editing and MusicXML 3.1 export.", "score", true, false },
        { "panel", "Multitrack > Controllers > Control Surface... (Hardware & MIDI Learn)", "",
          "Map external MIDI controllers, faders, knobs, and transport buttons via MIDI Learn (also available via right-click on a track header).", "controlSurface", true, false },
        { "settings", "File > Settings... (All App Preferences & AI / Ask Torq)", "",
          "Central preferences window with sections for General, Audio, Recording, Appearance/Theme, Sound Library, and AI (Ask Torq server URL, API key, and model selection).", "settings", true, false },
        { "settings", "Window > Audio Settings... (Audio/MIDI Devices & Buffer Size)", "",
          "Choose audio input/output devices, sample rate, buffer size, channel routing (up to 16 outputs for 9.1.6 spatial), and MIDI input/output ports.", "audioSettings", true, false },
        { "settings", "Window > Plug-ins... (VST3, VST2, AU, CLAP 1.2 & LV2 Scanner)", "",
          "Scan and manage third-party VST3, 64-bit VST2, Audio Unit, CLAP 1.2, and LV2 plug-ins out of process, view plug-in catalogue, and inspect failed plug-ins.", "plugins", true, false },
        { "settings", "Window > Keyboard Shortcuts... (Customize Key Bindings)", "",
          "View and customize keyboard shortcuts for all Torqwave commands.", "shortcuts", true, false }
    };
}

torq::var Workspace::searchUi (const torq::var& a) const
{
    const auto rawQuery = a["query"].toString().trim().toLowerCase();
    const auto category = a["category"].toString().trim().toLowerCase();
    const int limit = torq::jlimit (1, 50, a.hasProperty ("limit") ? (int) a["limit"] : 20);

    // Tokenize query and expand a few natural audio/DAW synonyms so searches like "automation controllers"
    // or "rotate 3d room" find exact menu paths, context menus, and panel controls cleanly.
    torq::StringArray tokens;
    tokens.addTokens (rawQuery, " ,;:/<>()[]\"'", "");
    tokens.removeEmptyStrings();

    torq::StringArray expanded = tokens;
    for (const auto& tok : tokens)
    {
        if (tok == "controller" || tok == "controllers" || tok == "cc" || tok == "lane" || tok == "lanes")
        {
            expanded.addIfNotAlreadyThere ("automation");
            expanded.addIfNotAlreadyThere ("envelope");
            expanded.addIfNotAlreadyThere ("control");
        }
        else if (tok == "rotate" || tok == "orbit" || tok == "camera" || tok == "angle" || tok == "spin")
        {
            expanded.addIfNotAlreadyThere ("rotate");
            expanded.addIfNotAlreadyThere ("orbit");
            expanded.addIfNotAlreadyThere ("spatial");
            expanded.addIfNotAlreadyThere ("room");
        }
        else if (tok == "atmos" || tok == "3d" || tok == "object" || tok == "objects" || tok == "bed")
        {
            expanded.addIfNotAlreadyThere ("spatial");
            expanded.addIfNotAlreadyThere ("adm");
            expanded.addIfNotAlreadyThere ("surround");
        }
        else if (tok == "prefs" || tok == "preferences" || tok == "options" || tok == "config")
        {
            expanded.addIfNotAlreadyThere ("settings");
        }
        else if (tok == "hotkey" || tok == "hotkeys" || tok == "keybind" || tok == "keybindings")
        {
            expanded.addIfNotAlreadyThere ("shortcut");
            expanded.addIfNotAlreadyThere ("shortcuts");
        }
    }

    struct Scored
    {
        int score = 0;
        const UiEntry* entry = nullptr;
    };

    std::vector<Scored> matches;
    matches.reserve (uiCatalog.size());

    for (const auto& entry : uiCatalog)
    {
        if (category.isNotEmpty() && category != "all" && entry.kind != category)
            continue;

        if (rawQuery.isEmpty())
        {
            matches.push_back ({ 1, &entry });
            continue;
        }

        const auto pathL = entry.path.toLowerCase();
        const auto descL = entry.description.toLowerCase();
        const auto keyL  = entry.shortcut.toLowerCase();
        const auto kindL = entry.kind.toLowerCase();

        int score = 0;
        if (pathL.contains (rawQuery)) score += 60;
        if (descL.contains (rawQuery)) score += 30;

        int directHits = 0;
        for (const auto& tok : tokens)
        {
            bool hit = false;
            if (pathL.contains (tok)) { score += 18; hit = true; }
            if (descL.contains (tok)) { score += 9;  hit = true; }
            if (keyL.contains (tok))  { score += 10; hit = true; }
            if (kindL.contains (tok)) { score += 5;  hit = true; }
            if (hit) ++directHits;
        }

        for (int i = tokens.size(); i < expanded.size(); ++i)
        {
            const auto& syn = expanded[i];
            if (pathL.contains (syn)) score += 8;
            if (descL.contains (syn)) score += 4;
        }

        if (directHits == tokens.size() && tokens.size() > 1)
            score += 25;

        if (score > 0)
            matches.push_back ({ score, &entry });
    }

    std::stable_sort (matches.begin(), matches.end(), [] (const Scored& lhs, const Scored& rhs)
    {
        return lhs.score > rhs.score;
    });

    torq::Array<torq::var> out;
    const int count = torq::jmin (limit, (int) matches.size());
    for (int i = 0; i < count; ++i)
    {
        const auto& e = *matches[(size_t) i].entry;
        auto* o = new torq::DynamicObject();
        o->setProperty ("kind", e.kind);
        o->setProperty ("path", e.path);
        if (e.shortcut.isNotEmpty())    o->setProperty ("shortcut", e.shortcut);
        if (e.description.isNotEmpty()) o->setProperty ("description", e.description);
        if (e.panelId.isNotEmpty())     o->setProperty ("panel_id", e.panelId);
        if (e.kind == "menu")
        {
            o->setProperty ("enabled", e.enabled);
            if (e.ticked) o->setProperty ("ticked", true);
        }
        out.add (torq::var (o));
    }

    return object ({ { "ok", true },
                     { "query", rawQuery },
                     { "matches", torq::var (out) },
                     { "total_matches", (int) matches.size() },
                     { "catalog_size", (int) uiCatalog.size() } });
}

torq::var Workspace::openPanel (const torq::var& a)
{
    const auto wanted = a["panel"].toString().trim();

    if (wanted.isEmpty())
        return failure ("Name the panel to open (for example: score, piano_roll, mixer, track_inspector, effects_rack, keyboard, sequencer, spectrum, or track_instrument).");

    const auto [id, title] = resolvePanelName (wanted);

    if (id.isEmpty())
        return failure ("There is no Window panel called " + wanted.quoted() + ".");

    const bool show = a.hasProperty ("show") ? (bool) a["show"] : true;
    panelActions.push_back ({ id, show });
    steps.add ((show ? "Show " : "Hide ") + title);
    return object ({ { "ok", true }, { "panel", id }, { "title", title }, { "show", show } });
}

//==============================================================================
torq::var Workspace::getState()
{
    torq::var sel;

    if (! selection.isEmpty())
        sel = object ({ { "start", round ((double) selection.getStart() / sampleRate, 3) },
                        { "end", round ((double) selection.getEnd() / sampleRate, 3) } });

    const auto slots = chainLoaded ? (int) chain.size() : (rackXml != nullptr ? rackXml->getNumChildElements() : 0);

    return object ({ { "ok", true },
                     { "file", fileName },
                     { "sample_rate", sampleRate },
                     { "channels", audio->getNumChannels() },
                     { "seconds", round ((double) audio->getNumFrames() / sampleRate, 3) },
                     { "selection", sel },
                     { "markers", (int) markers.size() },
                     { "chain_slots", slots },
                     { "changes_so_far", steps.size() } });
}

torq::var Workspace::measure (const torq::var& a)
{
    torq::String error;
    const auto r = rangeOf (a, error);

    if (error.isNotEmpty())
        return failure (error);

    const auto loud = Loudness::measure (*audio, r.getStart(), r.getEnd(), sampleRate);

    if (! loud.has_value())
        return failure ("Stopped.");

    torq::Array<torq::var> channels;
    const auto levels = AudioEdits::channelLevels (*audio, r.getStart(), r.getEnd());

    for (size_t c = 0; c < levels.size(); ++c)
        channels.add (object ({ { "channel", (int) c + 1 },
                                { "peak_dbfs", decibels (torq::Decibels::gainToDecibels ((double) levels[c].peak, -300.0)) },
                                { "rms_dbfs", decibels (torq::Decibels::gainToDecibels (levels[c].rms, -300.0)) },
                                { "dc_offset_percent", round (levels[c].mean * 100.0, 3) } }));

    const auto correlation = AudioEdits::stereoCorrelation (*audio, r.getStart(), r.getEnd());

    return object ({ { "ok", true },
                     { "range", rangeText (r) },
                     { "integrated_lufs", decibels (loud->integrated) },
                     { "loudness_range_lu", round (loud->range, 2) },
                     { "max_short_term_lufs", decibels (loud->maxShortTerm) },
                     { "true_peak_dbtp", decibels (loud->truePeak) },
                     { "sample_peak_dbfs", decibels (loud->samplePeak) },
                     { "channels", channels },
                     { "stereo_correlation", correlation ? torq::var (round (*correlation, 3)) : torq::var() } });
}

torq::var Workspace::spectrum (const torq::var& a)
{
    torq::String error;
    const auto r = rangeOf (a, error);

    if (error.isNotEmpty())
        return failure (error);

    const auto profile = MatchEq::measure (*audio, r.getStart(), r.getEnd(), sampleRate);

    if (! profile.has_value())
        return failure ("The range is too short (under 8,192 samples) or silent.");

    // Twelfth-octave points from 20 Hz: each octave band's power is the sum over its twelve points.
    auto bands = std::make_unique<torq::DynamicObject>();
    const std::array<const char*, 10> names { "31.5 Hz", "63 Hz", "125 Hz", "250 Hz", "500 Hz", "1 kHz", "2 kHz", "4 kHz", "8 kHz", "16 kHz" };

    for (size_t b = 0; b < names.size(); ++b)
    {
        const auto centre = 31.25 * std::pow (2.0, (double) b);
        double power = 0.0;
        int count = 0;

        for (int p = 0; p < MatchEq::numPoints; ++p)
        {
            const auto f = 20.0 * std::pow (2.0, (double) p / MatchEq::pointsPerOctave);

            if (f >= centre / std::sqrt (2.0) && f < centre * std::sqrt (2.0))
            {
                power += std::pow (10.0, profile->levelDb[(size_t) p] / 10.0);
                ++count;
            }
        }

        bands->setProperty (names[b], count > 0 ? decibels (10.0 * std::log10 (torq::jmax (power, 1.0e-30))) : torq::var());
    }

    return object ({ { "ok", true }, { "range", rangeText (r) }, { "octave_bands_dbfs", torq::var (bands.release()) } });
}

torq::var Workspace::find (const torq::var& a)
{
    const auto what = a["what"].toString();
    const auto clipping = what == "clipping";
    const auto thresholdDb = isNumber (a["threshold_db"]) ? (double) a["threshold_db"] : clipping ? -0.1 : -50.0;
    const auto level = (float) torq::Decibels::decibelsToGain (thresholdDb, -300.0);
    const auto minFrames = (torq::int64) ((isNumber (a["min_seconds"]) ? torq::jmax (0.001, (double) a["min_seconds"]) : 0.3) * sampleRate);
    constexpr size_t most = 100;
    torq::Array<torq::var> found;

    const auto add = [&] (torq::Range<torq::int64> r)
    {
        found.add (object ({ { "start", round ((double) r.getStart() / sampleRate, 3) }, { "end", round ((double) r.getEnd() / sampleRate, 3) } }));
    };

    if (what == "sounds")
        for (auto r : AudioEdits::soundsBetween (*audio, level, minFrames, most))
            add (r);
    else if (what == "silences")
        for (auto r : AudioEdits::pauses (*audio, level, minFrames, most))
            add (r);
    else if (clipping)
        for (auto start : AudioEdits::clippingStarts (*audio, level, 3, most))
            found.add (round ((double) start / sampleRate, 3));
    else
        return failure ("what must be sounds, silences or clipping.");

    return object ({ { "ok", true }, { "found", found }, { "count", found.size() }, { "at_most", (int) most } });
}

torq::var Workspace::listMarkers()
{
    torq::Array<torq::var> list;

    for (size_t i = 0; i < markers.size(); ++i)
    {
        const auto& m = markers[i];
        auto entry = object ({ { "number", (int) i + 1 }, { "name", m.name }, { "start", round ((double) m.start / sampleRate, 3) } });

        if (m.isRegion())
            entry.getDynamicObject()->setProperty ("end", round ((double) m.getEnd() / sampleRate, 3));

        list.add (entry);
    }

    return object ({ { "ok", true }, { "markers", list } });
}

//==============================================================================
torq::var Workspace::select (const torq::var& a)
{
    if ((bool) a["none"])
    {
        selection = {};
        return object ({ { "ok", true }, { "selection", "none" } });
    }

    if ((bool) a["all"])
    {
        selection = { 0, audio->getNumFrames() };
        return object ({ { "ok", true }, { "selection", rangeText (selection) } });
    }

    if (! a.hasProperty ("start") || ! a.hasProperty ("end"))
        return failure ("Give start and end, or all, or none.");

    torq::String error;
    const auto r = rangeOf (a, error);

    if (error.isNotEmpty())
        return failure (error);

    selection = r;
    return object ({ { "ok", true }, { "selection", rangeText (selection) } });
}

torq::var Workspace::edit (const torq::var& a)
{
    const auto kind = a["kind"].toString();
    const auto* effect = effectFor (kind);

    if (effect == nullptr)
        return failure ("There is no edit kind " + kind.quoted() + ".");

    torq::String error;
    const auto r = rangeOf (a, error);

    if (error.isNotEmpty())
        return failure (error);

    Sequences::Step step { kind, {}, nullptr };
    const auto& given = a["settings"];

    if (auto* o = given.getDynamicObject())
        for (auto& p : o->getProperties())
            if (std::none_of (effect->settings.begin(), effect->settings.end(), [&p] (const Setting& s) { return p.name.toString() == s.id; }))
                return failure (kind + " has no setting " + p.name.toString().quoted() + ".");

    for (auto& s : effect->settings)
    {
        auto value = s.fallback;

        if (given.hasProperty (s.id))
        {
            const auto& v = given[s.id];

            if (! isNumber (v) && ! v.isBool())
                return failure (torq::String (s.id) + " must be a number.");

            value = (double) v;

            if (value < s.low || value > s.high)
                return failure (torq::String (s.id) + " must be from " + torq::String (s.low) + " to " + torq::String (s.high) + ".");
        }

        step.values[s.id] = value;
    }

    const auto result = Sequences::apply (step, audio, r.getStart(), r.getEnd(), sampleRate, markers, nullptr,
                                          [this] (float) { return shouldStop == nullptr || ! shouldStop(); });

    if (result.error.isNotEmpty())
        return failure (result.error);

    if (result.snapshot == nullptr)
        return object ({ { "ok", true }, { "changed", false },
                         { "notes", result.notes.isEmpty() ? torq::String ("nothing was changed: the edit found nothing to do in that range, or the range is too short for it")
                                                           : result.notes.joinIntoString ("; ") } });

    const auto lengthChanged = result.snapshot->getNumFrames() != audio->getNumFrames();
    const auto settings = step.settingsText();
    change (result.snapshot, step.name() + (settings.isNotEmpty() && kind != "gain" ? " (" + settings + ")" : torq::String())
                                 + ", " + rangeText (r) + (result.notes.isEmpty() ? torq::String() : ": " + result.notes.joinIntoString ("; ")));

    if (lengthChanged)
    {
        markers = result.markers;
        markersEdited = true;

        if (! selection.isEmpty())
            selection = { result.start, result.end };
    }

    return object ({ { "ok", true }, { "changed", true }, { "step", steps[steps.size() - 1] },
                     { "notes", result.notes.joinIntoString ("; ") },
                     { "seconds_now", round ((double) audio->getNumFrames() / sampleRate, 3) } });
}

torq::var Workspace::fade (const torq::var& a)
{
    const auto direction = a["direction"].toString();

    if (direction != "in" && direction != "out")
        return failure ("direction must be in or out.");

    torq::String error;
    auto r = rangeOf (a, error);

    if (error.isNotEmpty())
        return failure (error);

    if (a.hasProperty ("seconds"))
    {
        const auto length = frameOf (a["seconds"]);

        if (! length || *length <= 0)
            return failure ("seconds must be a positive number.");

        const auto frames = torq::jmin (*length, r.getLength());
        r = direction == "in" ? torq::Range<torq::int64> (r.getStart(), r.getStart() + frames)
                              : torq::Range<torq::int64> (r.getEnd() - frames, r.getEnd());
    }

    const auto shapeId = a["shape"].toString();
    const std::map<torq::String, FadeShape> shapes { { "s-curve", FadeShape::sCurve }, { "linear", FadeShape::linear },
                                                     { "equal-power", FadeShape::equalPower }, { "slow", FadeShape::slow }, { "fast", FadeShape::fast } };
    const auto found = shapes.find (shapeId.isEmpty() ? torq::String ("s-curve") : shapeId);

    if (found == shapes.end())
        return failure ("shape must be one of s-curve, linear, equal-power, slow, fast.");

    change ((direction == "in" ? AudioEdits::fadeIn : AudioEdits::fadeOut) (*audio, r.getStart(), r.getEnd(), found->second),
            "Fade " + torq::String (direction == "in" ? "In" : "Out") + " (" + FadeShapes::displayName (found->second) + "), " + rangeText (r));
    return object ({ { "ok", true }, { "step", steps[steps.size() - 1] } });
}

torq::var Workspace::trimSilence (const torq::var& a)
{
    const auto thresholdDb = isNumber (a["threshold_db"]) ? (double) a["threshold_db"] : -60.0;
    const auto audible = AudioEdits::audibleRange (*audio, (float) torq::Decibels::decibelsToGain (thresholdDb, -300.0));

    if (! audible)
        return failure ("The whole file is at or below " + torq::String (thresholdDb, 1) + " dB.");

    if (audible->getLength() == audio->getNumFrames())
        return object ({ { "ok", true }, { "changed", false }, { "notes", "neither end is at or below the threshold" } });

    const auto before = audio->getNumFrames();
    markers = MarkerEdits::afterCrop (markers, audible->getStart(), audible->getEnd());
    markersEdited = true;
    selection = {};
    change (AudioEdits::crop (*audio, audible->getStart(), audible->getEnd()),
            "Trim Silence below " + torq::String (thresholdDb, 1) + " dB: " + secondsText (audible->getStart()) + " s off the start, "
                + secondsText (before - audible->getEnd()) + " s off the end");
    return object ({ { "ok", true }, { "changed", true }, { "step", steps[steps.size() - 1] },
                     { "seconds_now", round ((double) audio->getNumFrames() / sampleRate, 3) } });
}

torq::var Workspace::cutOrCrop (const torq::var& a, bool crop)
{
    torq::String error;
    const auto r = rangeOf (a, error);

    if (error.isNotEmpty())
        return failure (error);

    if (r.getLength() == audio->getNumFrames())
        return failure (crop ? "That keeps the whole file." : "That would delete the whole file.");

    const auto text = rangeText (r);

    if (crop)
    {
        markers = MarkerEdits::afterCrop (markers, r.getStart(), r.getEnd());
        change (AudioEdits::crop (*audio, r.getStart(), r.getEnd()), "Crop to " + text);
    }
    else
    {
        markers = MarkerEdits::afterReplace (markers, r.getStart(), r.getEnd(), 0);
        change (AudioEdits::remove (*audio, r.getStart(), r.getEnd()), "Delete " + text);
    }

    markersEdited = true;
    selection = {};
    return object ({ { "ok", true }, { "step", steps[steps.size() - 1] },
                     { "seconds_now", round ((double) audio->getNumFrames() / sampleRate, 3) } });
}

torq::var Workspace::silence (const torq::var& a)
{
    torq::String error;
    const auto r = rangeOf (a, error);

    if (error.isNotEmpty())
        return failure (error);

    change (AudioEdits::silence (*audio, r.getStart(), r.getEnd()), "Silence " + rangeText (r));
    return object ({ { "ok", true }, { "step", steps[steps.size() - 1] } });
}

torq::var Workspace::insertSilence (const torq::var& a)
{
    const auto at = frameOf (a["at"]);
    const auto length = frameOf (a["seconds"]);

    if (! at || *at < 0 || *at > audio->getNumFrames())
        return failure ("at must be inside the file (0 to " + secondsText (audio->getNumFrames()) + " s).");

    if (! length || *length <= 0 || (double) *length > sampleRate * 3600.0)
        return failure ("seconds must be more than 0 and at most an hour.");

    markers = MarkerEdits::afterReplace (markers, *at, *at, *length);
    markersEdited = true;
    selection = {};
    change (AudioEdits::insertSilence (*audio, *at, *length),
            "Insert " + secondsText (*length) + " s of Silence at " + secondsText (*at) + " s");
    return object ({ { "ok", true }, { "step", steps[steps.size() - 1] } });
}

torq::var Workspace::addMarker (const torq::var& a)
{
    const auto start = frameOf (a["start"]);

    if (! start || *start < 0 || *start > audio->getNumFrames())
        return failure ("start must be inside the file.");

    Marker m;
    m.start = *start;

    if (a.hasProperty ("end"))
    {
        torq::String error;
        const auto r = rangeOf (a, error);

        if (error.isNotEmpty())
            return failure (error);

        m.length = r.getLength();
    }

    m.name = a["name"].toString().trim();

    if (m.name.isEmpty())
        m.name = MarkerEdits::nextName (markers, m.isRegion());

    markers.push_back (m);
    MarkerEdits::sort (markers);
    markersEdited = true;
    steps.add ("Add " + torq::String (m.isRegion() ? "Region " : "Marker ") + m.name.quoted() + " at "
               + (m.isRegion() ? rangeText ({ m.start, m.getEnd() }) : secondsText (m.start) + " s"));
    return object ({ { "ok", true }, { "step", steps[steps.size() - 1] } });
}

torq::var Workspace::renameMarker (const torq::var& a)
{
    const auto n = (int) a["number"];
    const auto name = a["name"].toString().trim();

    if (! torq::isPositiveAndNotGreaterThan (n, (int) markers.size()) || n == 0)
        return failure ("There is no marker " + torq::String (n) + "; list_markers numbers them.");

    if (name.isEmpty())
        return failure ("The name is empty.");

    auto& m = markers[(size_t) n - 1];
    steps.add ("Rename " + m.name.quoted() + " to " + name.quoted());
    m.name = name;
    markersEdited = true;
    return object ({ { "ok", true }, { "step", steps[steps.size() - 1] } });
}

torq::var Workspace::deleteMarker (const torq::var& a)
{
    const auto n = (int) a["number"];

    if (! torq::isPositiveAndNotGreaterThan (n, (int) markers.size()) || n == 0)
        return failure ("There is no marker " + torq::String (n) + "; list_markers numbers them.");

    steps.add ("Delete " + torq::String (markers[(size_t) n - 1].isRegion() ? "Region " : "Marker ") + markers[(size_t) n - 1].name.quoted());
    markers.erase (markers.begin() + (n - 1));
    markersEdited = true;
    return object ({ { "ok", true }, { "step", steps[steps.size() - 1] }, { "note", "the markers after it are numbered one lower now" } });
}

//==============================================================================
torq::var Workspace::listPlugins (const torq::var& a)
{
    const auto search = a["search"].toString().trim();
    const auto instruments = (bool) a["instruments"];
    torq::Array<torq::var> list;
    constexpr int most = 200;
    int matched = 0;

    for (auto& d : plugins)
    {
        if (d.isInstrument != instruments)
            continue;

        const auto summary = catalogue != nullptr ? catalogue->summaryOf (d) : torq::String();

        if (search.isNotEmpty() && ! (d.name.containsIgnoreCase (search) || d.manufacturerName.containsIgnoreCase (search)
                                      || d.category.containsIgnoreCase (search) || d.descriptiveName.containsIgnoreCase (search)
                                      || summary.containsIgnoreCase (search)))
            continue;

        if (++matched <= most)
            list.add (object ({ { "name", d.name }, { "maker", d.manufacturerName }, { "format", d.pluginFormatName },
                                { "category", d.category }, { "id", d.createIdentifierString() },
                                { "summary", summary.isNotEmpty() ? torq::var (summary) : torq::var() } }));
    }

    return object ({ { "ok", true }, { "plugins", list }, { "count", matched },
                     { "note", matched > most ? torq::var ("only the first " + torq::String (most) + " are listed; search to narrow it") : torq::var() } });
}

torq::var Workspace::describePlugin (const torq::var& a)
{
    torq::String error;
    const auto d = findPlugin (a["plugin"].toString().trim(), error, true);

    if (! d)
        return failure (error);

    const auto facts = catalogue != nullptr ? catalogue->getFacts (*d) : torq::var();
    const auto understanding = catalogue != nullptr ? catalogue->getUnderstanding (*d) : std::nullopt;

    if (! understanding && (facts.isVoid() || facts.hasProperty ("error")))
        return failure ("The plug-in catalogue has nothing on " + d->name + " yet. Add it and use get_parameters to see its parameters.");

    auto result = object ({ { "ok", true }, { "plugin", d->name }, { "maker", d->manufacturerName }, { "format", d->pluginFormatName },
                            { "category", d->category }, { "id", d->createIdentifierString() } });

    if (understanding)
        result.getDynamicObject()->setProperty ("about", understanding->text);

    if (facts.isObject() && ! facts.hasProperty ("error"))
        for (auto* field : { "parameters", "parameterCount", "inputs", "outputs", "latency", "programs", "programCount" })
            result.getDynamicObject()->setProperty (field, facts[field]);
    else
        result.getDynamicObject()->setProperty ("note", "Its parameters haven't been read; add it and use get_parameters.");

    return result;
}

torq::String Workspace::loadChain()
{
    if (chainLoaded)
        return {};

    if (formats == nullptr)
        return "Plug-ins can't be used here.";

    chainLoaded = true;
    torq::StringArray missing;

    if (rackXml != nullptr)
        for (auto* slotXml : rackXml->getChildWithTagNameIterator ("SLOT"))
        {
            torq::PluginDescription d;

            if (auto* dx = slotXml->getChildByName ("PLUGIN"); dx == nullptr || ! d.loadFromXml (*dx))
                continue;

            torq::String error;
            auto plugin = formats->createPluginInstance (d, sampleRate, 512, error);

            if (plugin == nullptr)
            {
                missing.add (d.name);
                continue;
            }

            if (auto* stateXml = slotXml->getChildByName ("STATE"))
            {
                torq::MemoryBlock state;

                if (state.fromBase64Encoding (stateXml->getAllSubText()))
                    plugin->setStateInformation (state.getData(), (int) state.getSize());
            }

            chain.push_back ({ std::move (plugin), slotXml->getBoolAttribute ("bypassed") });
        }

    return missing.isEmpty() ? torq::String() : "These couldn't be opened and were left out: " + missing.joinIntoString (", ") + ".";
}

std::unique_ptr<torq::XmlElement> Workspace::createRackXml() const
{
    if (! chainLoaded)
        return rackXml != nullptr ? std::make_unique<torq::XmlElement> (*rackXml) : nullptr;

    auto xml = std::make_unique<torq::XmlElement> ("TORQWAVE_RACK");
    xml->setAttribute ("version", 1);

    for (auto& s : chain)
    {
        auto* slot = xml->createNewChildElement ("SLOT");
        slot->setAttribute ("bypassed", s.bypassed);
        slot->addChildElement (s.plugin->getPluginDescription().createXml().release());
        torq::MemoryBlock state;
        s.plugin->getStateInformation (state);
        slot->createNewChildElement ("STATE")->addTextElement (state.toBase64Encoding());
    }

    return xml;
}

Workspace::Slot* Workspace::slotOf (const torq::var& a, torq::String& error)
{
    if (error = loadChain(); error.isNotEmpty() && formats == nullptr)
        return nullptr;

    error = {};
    const auto n = (int) a["slot"];

    if (n < 1 || n > (int) chain.size())
    {
        error = chain.empty() ? "The chain is empty." : "There is no slot " + torq::String (n) + "; the chain has " + torq::String ((int) chain.size()) + ".";
        return nullptr;
    }

    return &chain[(size_t) n - 1];
}

torq::var Workspace::listChain()
{
    const auto note = loadChain();

    if (formats == nullptr)
        return failure (note);

    torq::Array<torq::var> list;

    for (size_t i = 0; i < chain.size(); ++i)
        list.add (object ({ { "slot", (int) i + 1 }, { "plugin", chain[i].plugin->getName() }, { "bypassed", chain[i].bypassed } }));

    return object ({ { "ok", true }, { "chain", list }, { "note", note.isNotEmpty() ? torq::var (note) : torq::var() } });
}

std::optional<torq::PluginDescription> Workspace::findPlugin (const torq::String& wanted, torq::String& error, bool instrumentsToo) const
{
    for (auto& d : plugins)
        if (d.createIdentifierString() == wanted)
            return d;

    torq::Array<torq::PluginDescription> named, partly;

    for (auto& d : plugins)
    {
        if (d.isInstrument && ! instrumentsToo)
            continue;

        if (d.name.equalsIgnoreCase (wanted))
            named.add (d);
        else if (d.name.containsIgnoreCase (wanted))
            partly.add (d);
    }

    const auto& matches = ! named.isEmpty() ? named : partly;

    if (matches.size() == 1)
        return matches.getFirst();

    // The same plug-in in several formats: the built-in, then VST3, then the rest.
    if (! matches.isEmpty() && std::all_of (matches.begin(), matches.end(), [&] (const torq::PluginDescription& d) { return d.name == matches.getFirst().name; }))
    {
        for (auto* format : { "Torqwave", "VST3", "CLAP", "AudioUnit", "VST2", "LV2" })
            for (auto& d : matches)
                if (d.pluginFormatName == format)
                    return d;

        return matches.getFirst();
    }

    if (matches.isEmpty())
        error = (instrumentsToo ? "No plug-in is called " : "No effect plug-in is called ") + wanted.quoted() + "; list_plugins shows them.";
    else
    {
        torq::StringArray names;

        for (auto& d : matches)
            names.add (d.name + " (" + d.manufacturerName + ", " + d.pluginFormatName + ")");

        error = wanted.quoted() + " could be any of these; give its id from list_plugins: " + names.joinIntoString ("; ") + ".";
    }

    return std::nullopt;
}

torq::var Workspace::addPlugin (const torq::var& a)
{
    if (formats == nullptr)
        return failure ("Plug-ins can't be used here.");

    const auto note = loadChain();
    torq::String error;
    const auto d = findPlugin (a["plugin"].toString().trim(), error);

    if (! d)
        return failure (error);

    if (d->isInstrument)
        return failure (d->name + " is an instrument; the chain takes effects.");

    auto plugin = formats->createPluginInstance (*d, sampleRate, 512, error);

    if (plugin == nullptr)
        return failure (d->name + " couldn't be opened: " + error);

    // Opened anyway, so its facts go into the catalogue for next time.
    if (catalogue != nullptr && ! catalogue->hasCurrentFacts (*d))
        catalogue->setFacts (*d, PluginCatalogue::factsOf (*plugin));

    const auto position = a.hasProperty ("position") ? torq::jlimit (1, (int) chain.size() + 1, (int) a["position"]) : (int) chain.size() + 1;
    const auto parameters = plugin->getParameters().size();
    chain.insert (chain.begin() + (position - 1), { std::move (plugin), false });
    chainEdited = true;
    steps.add ("Add " + d->name + " to the effects rack, slot " + torq::String (position));

    return object ({ { "ok", true }, { "slot", position }, { "plugin", d->name }, { "parameters", parameters },
                     { "note", note.isNotEmpty() ? torq::var (note) : torq::var() } });
}

torq::var Workspace::getParameters (const torq::var& a)
{
    torq::String error;
    auto* slot = slotOf (a, error);

    if (slot == nullptr)
        return failure (error);

    const auto search = a["search"].toString().trim();
    torq::Array<torq::var> list;
    constexpr int most = 300;
    int matched = 0;

    for (auto* p : slot->plugin->getParameters())
    {
        const auto name = p->getName (100);

        if (search.isNotEmpty() && ! name.containsIgnoreCase (search))
            continue;

        if (++matched > most)
            continue;

        list.add (PluginCatalogue::parameterFacts (*p, true));
    }

    return object ({ { "ok", true }, { "plugin", slot->plugin->getName() }, { "parameters", list }, { "count", matched },
                     { "note", matched > most ? torq::var ("only the first " + torq::String (most) + "; search to narrow it") : torq::var() } });
}

torq::var Workspace::setParameters (const torq::var& a)
{
    torq::String error;
    auto* slot = slotOf (a, error);

    if (slot == nullptr)
        return failure (error);

    auto* values = a["values"].getDynamicObject();

    if (values == nullptr || values->getProperties().isEmpty())
        return failure ("values must name at least one parameter.");

    const auto& all = slot->plugin->getParameters();
    torq::Array<torq::var> results;
    torq::StringArray changed;

    for (auto& entry : values->getProperties())
    {
        const auto wanted = entry.name.toString();
        torq::AudioProcessorParameter* parameter = nullptr;

        for (auto* p : all)
            if (p->getName (100).equalsIgnoreCase (wanted))
                parameter = p;

        if (parameter == nullptr)
            for (auto* p : all)
                if (auto* hosted = dynamic_cast<torq::HostedAudioProcessorParameter*> (p); hosted != nullptr && hosted->getParameterID() == wanted)
                    parameter = p;

        if (parameter == nullptr)
        {
            results.add (object ({ { "name", wanted }, { "ok", false }, { "error", "no such parameter; get_parameters lists them" } }));
            continue;
        }

        const auto& v = entry.value;
        const auto text = v.isBool() ? torq::String ((bool) v ? "On" : "Off") : v.toString();
        torq::String problem;
        const auto now = Parameters::set (*parameter, text, problem);

        if (problem.isNotEmpty())
            results.add (object ({ { "name", parameter->getName (100) }, { "ok", false }, { "error", problem }, { "value", now } }));
        else
        {
            results.add (object ({ { "name", parameter->getName (100) }, { "ok", true }, { "value", now } }));
            changed.add (parameter->getName (100) + " " + now);
        }
    }

    if (! changed.isEmpty())
    {
        chainEdited = true;
        const auto n = (int) a["slot"];
        steps.add ("Set " + slot->plugin->getName() + " (slot " + torq::String (n) + "): " + changed.joinIntoString (", "));
    }

    return object ({ { "ok", ! changed.isEmpty() }, { "results", results } });
}

torq::var Workspace::bypassPlugin (const torq::var& a)
{
    torq::String error;
    auto* slot = slotOf (a, error);

    if (slot == nullptr)
        return failure (error);

    slot->bypassed = (bool) a["bypassed"];
    chainEdited = true;
    steps.add (torq::String (slot->bypassed ? "Bypass " : "Turn on ") + slot->plugin->getName() + " (slot " + a["slot"].toString() + ")");
    return object ({ { "ok", true }, { "step", steps[steps.size() - 1] } });
}

torq::var Workspace::movePlugin (const torq::var& a)
{
    torq::String error;

    if (slotOf (a, error) == nullptr)
        return failure (error);

    const auto from = (int) a["slot"] - 1;
    const auto to = torq::jlimit (0, (int) chain.size() - 1, (int) a["to"] - 1);
    auto moved = std::move (chain[(size_t) from]);
    chain.erase (chain.begin() + from);
    chain.insert (chain.begin() + to, std::move (moved));
    chainEdited = true;
    steps.add ("Move " + chain[(size_t) to].plugin->getName() + " to slot " + torq::String (to + 1));
    return object ({ { "ok", true }, { "step", steps[steps.size() - 1] } });
}

torq::var Workspace::removePlugin (const torq::var& a)
{
    torq::String error;

    if (slotOf (a, error) == nullptr)
        return failure (error);

    const auto index = (int) a["slot"] - 1;
    steps.add ("Remove " + chain[(size_t) index].plugin->getName() + " from the effects rack");
    chain.erase (chain.begin() + index);
    chainEdited = true;
    return object ({ { "ok", true }, { "step", steps[steps.size() - 1] }, { "note", "the slots after it are numbered one lower now" } });
}

torq::var Workspace::applyChain (const torq::var& a)
{
    if (formats == nullptr)
        return failure ("Plug-ins can't be used here.");

    loadChain();

    if (std::all_of (chain.begin(), chain.end(), [] (const Slot& s) { return s.bypassed; }))
        return failure ("The chain has no plug-in that isn't bypassed.");

    torq::String error;
    const auto r = rangeOf (a, error);

    if (error.isNotEmpty())
        return failure (error);

    std::shared_ptr<const torq::XmlElement> xml (createRackXml().release());
    const auto result = Sequences::apply ({ "rack", {}, xml }, audio, r.getStart(), r.getEnd(), sampleRate, markers, formats,
                                          [this] (float) { return shouldStop == nullptr || ! shouldStop(); });

    if (result.error.isNotEmpty())
        return failure (result.error);

    torq::StringArray names;

    for (auto& s : chain)
        if (! s.bypassed)
            names.add (s.plugin->getName());

    rendered = xml;
    chain.clear();
    chainEdited = true;
    change (result.snapshot, "Apply Effects Rack (" + names.joinIntoString (", ") + "), " + rangeText (r) + "; the rack is emptied");
    return object ({ { "ok", true }, { "step", steps[steps.size() - 1] } });
}

//==============================================================================
namespace Parameters
{
std::optional<double> numberIn (const torq::String& text)
{
    const auto t = text.trim();
    const auto start = t.indexOfAnyOf ("+-0123456789.");

    if (start < 0)
        return std::nullopt;

    auto end = start + 1;

    while (end < t.length() && torq::String ("0123456789.eE").containsChar (t[end]))
        ++end;

    const auto digits = t.substring (start, end);

    if (! digits.containsAnyOf ("0123456789"))
        return std::nullopt;

    auto value = digits.getDoubleValue();
    const auto rest = t.substring (end).trimStart();

    if (rest.startsWithChar ('k') || rest.startsWithChar ('K'))
        value *= 1000.0;

    // "-inf", "-∞": as low as a decibel reads.
    if (t.containsIgnoreCase ("inf") || t.contains (torq::CharPointer_UTF8 ("\xe2\x88\x9e")))
        return std::nullopt;

    return value;
}

torq::String set (torq::AudioProcessorParameter& p, const torq::String& value, torq::String& error)
{
    const auto text = value.trim();
    const auto choices = p.getAllValueStrings();

    // A choice by its name.
    if (! choices.isEmpty())
    {
        const auto index = choices.indexOf (text, true);

        if (index >= 0)
        {
            p.setValueNotifyingHost (choices.size() > 1 ? (float) index / (float) (choices.size() - 1) : 0.0f);
            return p.getCurrentValueAsText();
        }
    }

    const auto readsAs = [&p] (float normalised) { return p.getText (normalised, 100).trim(); };
    const auto wanted = numberIn (text);

    // The plug-in's own reading of the text.
    const auto first = torq::jlimit (0.0f, 1.0f, p.getValueForText (text));
    const auto firstReads = readsAs (first);

    const auto close = [] (double a, double b) { return std::abs (a - b) <= torq::jmax (0.01, std::abs (b) * 0.01); };

    if (firstReads.equalsIgnoreCase (text) || (wanted && numberIn (firstReads) && close (*numberIn (firstReads), *wanted)))
    {
        p.setValueNotifyingHost (first);
        return p.getCurrentValueAsText();
    }

    if (! wanted)
    {
        error = "it isn't one of the choices or a number";

        if (! choices.isEmpty())
            error << ": " << choices.joinIntoString (", ");

        return p.getCurrentValueAsText();
    }

    // The plug-in read it wrongly: search the range for the number, which rises or falls with it.
    const auto low = numberIn (readsAs (0.0f)), high = numberIn (readsAs (1.0f));

    if (! low || ! high || torq::exactlyEqual (*low, *high))
    {
        error = "the plug-in didn't take " + text.quoted() + " and its values aren't numbers to search";
        return p.getCurrentValueAsText();
    }

    const auto rising = *high > *low;

    if (*wanted < torq::jmin (*low, *high) || *wanted > torq::jmax (*low, *high))
    {
        error = "outside its range, " + readsAs (0.0f) + " to " + readsAs (1.0f);
        return p.getCurrentValueAsText();
    }

    auto a = 0.0f, b = 1.0f;

    for (int i = 0; i < 40; ++i)
    {
        const auto mid = 0.5f * (a + b);
        const auto at = numberIn (readsAs (mid));

        if (! at)
            break;

        if ((*at < *wanted) == rising)
            a = mid;
        else
            b = mid;
    }

    const auto best = std::abs (numberIn (readsAs (a)).value_or (*low) - *wanted) <= std::abs (numberIn (readsAs (b)).value_or (*high) - *wanted) ? a : b;
    p.setValueNotifyingHost (best);
    const auto now = p.getCurrentValueAsText();

    if (const auto reached = numberIn (readsAs (best)); ! reached || ! close (*reached, *wanted))
        error = "the nearest it reaches is " + now;

    return now;
}
}

//==============================================================================
std::vector<SessionTools::Effect> readChain (const TrackEffects& chains, torq::uint32 trackId)
{
    std::vector<SessionTools::Effect> chain;

    for (int i = 0; i < chains.getNumSlots (trackId); ++i)
    {
        auto* p = chains.getPlugin (trackId, i);

        if (p == nullptr)
            continue;

        SessionTools::Effect effect;
        effect.slotId = chains.getSlotId (trackId, i);
        effect.plugin = p->getPluginDescription();
        effect.instrument = p == chains.getInstrument (trackId);
        effect.bypassed = chains.isBypassed (trackId, i);

        // Torqwave Sampler: what it holds.
        if (auto* sampler = dynamic_cast<BuiltInEffects::SamplerProcessor*> (p))
        {
            const auto zones = sampler->getZones();
            const auto how = sampler->getSlicing();
            effect.zones = (int) zones.size();

            if (zones.empty())
            {
                effect.about = "no sample yet";
            }
            else if (how.on)
            {
                effect.about = torq::String (zones.size()) + " slices of " + zones[0].file.getFileName().quoted() + ", cut at " + Sampler::sliceSourceNames()[(int) how.source].toLowerCase()
                               + ", one a key from " + Instrument::pitchName (zones.front().lowKey) + " to " + Instrument::pitchName (zones.back().lowKey);
            }
            else
            {
                torq::StringArray each;

                for (size_t z = 0; z < zones.size() && z < 8; ++z)
                    each.add ("zone " + torq::String (z + 1) + ": " + (zones[z].file != torq::File() ? zones[z].file.getFileName().quoted() : torq::String ("no file"))
                              + (zones[z].sample == nullptr ? " (missing)" : "") + ", root " + Instrument::pitchName (zones[z].root) + ", keys " + Instrument::pitchName (zones[z].lowKey) + " to "
                              + Instrument::pitchName (zones[z].highKey) + (zones[z].loop != 0 && ! zones[z].oneShot ? ", looped" : "") + (zones[z].oneShot ? ", one-shot" : ""));

                effect.about = each.joinIntoString ("; ") + (zones.size() > 8 ? "; and " + torq::String (zones.size() - 8) + " more" : torq::String());
            }
        }

        std::map<const torq::AudioProcessorParameter*, torq::String> ids;

        for (auto& [id, parameter] : TrackEffects::parametersById (*p))
            ids[parameter] = id;

        for (auto* parameter : p->getParameters())
        {
            const auto id = ids.find (parameter);

            if (id == ids.end())
                continue;

            SessionTools::Parameter about;
            about.id = id->second;
            about.name = parameter->getName (64);
            about.value = parameter->getValue();
            const auto label = parameter->getLabel().trim();
            const auto reads = [&] (float v)
            {
                const auto text = parameter->getText (v, 64).trim();
                return label.isEmpty() || text.endsWith (label) ? text : text + " " + label;
            };

            about.text = reads (about.value);
            about.lowest = reads (0.0f);
            about.highest = reads (1.0f);

            if (const auto steps = parameter->getNumSteps(); parameter->isDiscrete() && steps > 1 && steps <= 32)
                for (int step = 0; step < steps; ++step)
                    about.choices.add (reads ((float) step / (float) (steps - 1)));

            effect.parameters.push_back (std::move (about));
        }

        chain.push_back (std::move (effect));
    }

    return chain;
}

std::optional<torq::MemoryBlock> stateFor (const SessionTools::InstrumentLoad& load, torq::String& error)
{
    if (load.preset.isEmpty())
        return std::nullopt;

    auto state = load.factory ? FactorySounds::stateOf (load.plugin, load.preset) : InstrumentPresets::userStore().load (load.plugin, load.preset);

    if (! state)
        error = "The " + torq::String (load.factory ? "factory sound " : "preset ") + load.preset.quoted() + " for " + load.plugin.name + " couldn't be read.";

    return state;
}

bool applySynthChange (AudioEngine& engine, const SessionTools::SynthChange& change)
{
    if (change.apply != nullptr)
        return engine.changeInstrument (change.trackId, change.apply);

    return engine.changeInstrument (change.trackId, [&change] (torq::AudioPluginInstance& plugin)
    {
        auto* synth = dynamic_cast<BuiltInEffects::BasicSynthProcessor*> (&plugin);

        if (synth == nullptr || (change.table != nullptr && ! torq::isPositiveAndBelow (change.oscillator, WaveSynth::numOscillators)))
            return false;

        if (change.patch != nullptr)
            SignalConsole::apply (*synth, *change.patch);

        if (change.table != nullptr)
        {
            synth->setSampledTable (change.oscillator, change.table);

            if (auto* table = synth->parameter ("osc" + torq::String (change.oscillator + 1) + "Table"))
                table->setValueNotifyingHost (table->convertTo0to1 ((float) WaveTables::Table::sampled));
        }

        return true;
    });
}

void loadVoices (AudioEngine& engine, const std::vector<SessionTools::VoiceLoad>& voices, std::function<void (const torq::String&)> done)
{
    std::map<torq::uint32, std::shared_ptr<torq::XmlElement>> chains;

    for (auto& v : voices)
        if (v.effects != nullptr)
            chains[v.trackId] = v.effects;

    if (chains.empty())
    {
        if (done != nullptr)
            done ({});

        return;
    }

    // As SequenceKit::addToSession and a dropped sequence load theirs.
    engine.session.markEffectsChanged();
    engine.loadTrackEffects (std::move (chains), std::move (done));
}

void applyChainChange (AudioEngine& engine, const SessionTools::ChainChange& change, std::function<void (const torq::String&)> done)
{
    applyChainChange (engine, change, [done = std::move (done)] (const torq::String& errors, const std::map<torq::uint32, torq::uint32>&)
    {
        if (done != nullptr)
            done (errors);
    });
}

void applyChainChange (AudioEngine& engine, const SessionTools::ChainChange& change,
                       std::function<void (const torq::String&, const std::map<torq::uint32, torq::uint32>&)> done)
{
    constexpr torq::uint32 provisionalSlotBit = 0x80000000u;
    const auto isPlannedNew = [] (torq::uint32 slotId) noexcept { return slotId == 0 || slotId >= provisionalSlotBit; };

    const auto& chains = engine.getTrackEffects();
    const auto trackId = change.trackId;
    std::set<torq::uint32> kept, before;

    for (auto& slot : change.chain)
        if (! isPlannedNew (slot.slotId))
            kept.insert (slot.slotId);

    // The effects the plan takes off (never the instrument), from the end so places hold.
    for (int i = chains.getNumSlots (trackId); --i >= 0;)
        if (chains.getPlugin (trackId, i) != chains.getInstrument (trackId) && kept.count (chains.getSlotId (trackId, i)) == 0)
            engine.removeTrackPlugin (trackId, i);

    for (int i = 0; i < chains.getNumSlots (trackId); ++i)
        before.insert (chains.getSlotId (trackId, i));

    // The ones it adds load at the end, in its order; then everything is put in place and set.
    auto added = std::make_shared<torq::XmlElement> ("EFFECTS");

    for (auto& slot : change.chain)
    {
        if (isPlannedNew (slot.slotId))
        {
            auto* xml = added->createNewChildElement ("SLOT");
            xml->setAttribute ("bypassed", slot.bypassed);
            xml->addChildElement (slot.plugin.createXml().release());
        }
    }

    const auto arrange = [&engine, change, before, done, isPlannedNew] (const torq::String& loadErrors)
    {
        const auto& fx = engine.getTrackEffects();
        const auto id = change.trackId;
        torq::StringArray errors;

        if (loadErrors.isNotEmpty())
            errors.add (loadErrors);

        // The slots that loaded, in the order they were added; one that didn't is passed over.
        std::vector<torq::uint32> fresh;

        for (int i = 0; i < fx.getNumSlots (id); ++i)
            if (before.count (fx.getSlotId (id, i)) == 0)
                fresh.push_back (fx.getSlotId (id, i));

        std::map<torq::uint32, torq::uint32> slotIdMap;
        std::vector<std::pair<torq::uint32, const SessionTools::Slot*>> order;
        size_t next = 0;

        for (auto& slot : change.chain)
        {
            if (! isPlannedNew (slot.slotId))
            {
                if (fx.findSlot (id, slot.slotId) != nullptr)
                    order.emplace_back (slot.slotId, &slot);
            }
            else if (next < fresh.size())
            {
                if (auto* p = fx.findSlot (id, fresh[next]); p != nullptr && p->getPluginDescription().isDuplicateOf (slot.plugin))
                {
                    const auto realSlotId = fresh[next++];
                    if (slot.slotId >= provisionalSlotBit)
                        slotIdMap[slot.slotId] = realSlotId;
                    order.emplace_back (realSlotId, &slot);
                }
            }
        }

        const auto indexOf = [&fx, id] (torq::uint32 slotId)
        {
            for (int i = 0; i < fx.getNumSlots (id); ++i)
                if (fx.getSlotId (id, i) == slotId)
                    return i;

            return -1;
        };

        // The instrument stays first, whether the chain names it or the plan loads it.
        auto place = fx.getInstrument (id) != nullptr ? 1 : 0;

        for (auto& [slotId, slot] : order)
        {
            if (slot->instrument)
                continue;

            if (const auto at = indexOf (slotId); at >= 0 && at != place)
                engine.moveTrackPlugin (id, at, place);

            ++place;
        }

        for (auto& [slotId, slot] : order)
        {
            const auto at = indexOf (slotId);

            if (! slot->instrument && at >= 0 && fx.isBypassed (id, at) != slot->bypassed)
                engine.setTrackPluginBypassed (id, at, slot->bypassed);

            auto* plugin = slot->settings.empty() ? nullptr : fx.findSlot (id, slotId);

            if (plugin == nullptr)
                continue;

            const auto parameters = TrackEffects::parametersById (*plugin);

            for (auto& setting : slot->settings)
            {
                torq::AudioProcessorParameter* targetParam = nullptr;
                if (const auto p = parameters.find (setting.parameterId); p != parameters.end())
                {
                    targetParam = p->second;
                }
                else
                {
                    // Fallback: unique case-insensitive name match for newly added plug-ins.
                    int nameMatches = 0;
                    for (auto* candidate : plugin->getParameters())
                    {
                        if (candidate->getName (64).trim().equalsIgnoreCase (setting.parameterId.trim()))
                        {
                            targetParam = candidate;
                            ++nameMatches;
                        }
                    }
                    if (nameMatches != 1)
                        targetParam = nullptr;
                }

                if (targetParam == nullptr)
                {
                    errors.add (plugin->getName() + " has no parameter " + setting.parameterId.quoted() + " now.");
                }
                else if (setting.value)
                {
                    targetParam->setValueNotifyingHost (*setting.value);
                }
                else
                {
                    torq::String error;
                    Parameters::set (*targetParam, setting.text, error);

                    if (error.isNotEmpty())
                        errors.add (plugin->getName() + ": " + error);
                }
            }

            engine.session.markEffectsChanged();
        }

        if (done != nullptr)
            done (errors.joinIntoString ("\n"), slotIdMap);
    };

    if (added->getNumChildElements() == 0)
    {
        arrange ({});
        return;
    }

    engine.session.markEffectsChanged();
    engine.loadTrackEffects ({ { trackId, added } }, arrange);
}
}
