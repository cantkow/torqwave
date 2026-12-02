#include "Surround.h"

namespace Surround
{
int layoutChannels (Layout layout) noexcept
{
    switch (layout)
    {
        case Layout::mono:         return 1;
        case Layout::stereo:
        case Layout::headphones:   return 2;
        case Layout::fiveOne:      return fiveOneChannels;
        case Layout::fiveOneFour:  return fiveOneFourChannels;
        case Layout::sevenOne:     return sevenOneChannels;
        case Layout::sevenOneTwo:  return sevenOneTwoChannels;
        case Layout::sevenOneFour: return sevenOneFourChannels;
        case Layout::nineOneSix:   return nineOneSixChannels;
    }
    return 2;
}

Layout defaultLayoutForChannels (int numChannels) noexcept
{
    switch (numChannels)
    {
        case 1:  return Layout::mono;
        case 2:  return Layout::stereo;
        case 6:  return Layout::fiveOne;
        case 8:  return Layout::sevenOne;
        case 10: return Layout::sevenOneTwo;
        case 12: return Layout::sevenOneFour;
        case 16: return Layout::nineOneSix;
        default: return Layout::stereo;
    }
}

torq::String layoutBs2051Name (Layout layout)
{
    switch (layout)
    {
        case Layout::mono:         return "0+1+0";
        case Layout::stereo:       return "0+2+0";
        case Layout::headphones:   return "System Z";
        case Layout::fiveOne:      return "0+5+0";
        case Layout::fiveOneFour:  return "4+5+0";
        case Layout::sevenOne:     return "0+7+0";
        case Layout::sevenOneTwo:  return "2+7+0";
        case Layout::sevenOneFour: return "4+7+0";
        case Layout::nineOneSix:   return "6+9+0";
    }
    return "0+2+0";
}

torq::String layoutDisplayName (Layout layout)
{
    switch (layout)
    {
        case Layout::mono:         return "Mono (0+1+0)";
        case Layout::stereo:       return "Stereo (0+2+0)";
        case Layout::headphones:   return "Headphones (System Z)";
        case Layout::fiveOne:      return "5.1 (0+5+0)";
        case Layout::fiveOneFour:  return "5.1.4 (4+5+0)";
        case Layout::sevenOne:     return "7.1 (0+7+0)";
        case Layout::sevenOneTwo:  return "7.1.2 (2+7+0)";
        case Layout::sevenOneFour: return "7.1.4 (4+7+0)";
        case Layout::nineOneSix:   return "9.1.6 (6+9+0)";
    }
    return "Stereo (0+2+0)";
}

const std::vector<SpeakerSpec>& layoutSpeakers (Layout layout)
{
    // Nominal polar angles per ITU-R BS.2051-3 (Systems A, B, D, I, J, Z) and Table 1,
    // paired with allocentric Cartesian coordinates per BS.2127-1 Section 11.2 and BS.2094-2 Table 2B.
    // Note on 9.1.6 wide speakers (M+/-060): Cartesian y = 0.667 follows BS.2094-2 Table 1B (M_FSL67/M_FSR67)
    // for AP_00010819 (satisfying all BS.2127-1 7.3.10 preconditions).
    static const std::vector<SpeakerSpec> monoSpec {
        { 0, "M", "M+000", 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, false }
    };
    static const std::vector<SpeakerSpec> stereoSpec {
        { 0, "L", "M+030",  30.0f, 0.0f, -1.0f, 1.0f, 0.0f, false },
        { 1, "R", "M-030", -30.0f, 0.0f,  1.0f, 1.0f, 0.0f, false }
    };
    static const std::vector<SpeakerSpec> headphonesSpec {
        { 0, "HP_L", "HP_L",  90.0f, 0.0f, -1.0f, 0.0f, 0.0f, false },
        { 1, "HP_R", "HP_R", -90.0f, 0.0f,  1.0f, 0.0f, 0.0f, false }
    };
    static const std::vector<SpeakerSpec> fiveOneSpec {
        { 0, "L",   "M+030",   30.0f,   0.0f, -1.0f,  1.0f,  0.0f, false },
        { 1, "R",   "M-030",  -30.0f,   0.0f,  1.0f,  1.0f,  0.0f, false },
        { 2, "C",   "M+000",    0.0f,   0.0f,  0.0f,  1.0f,  0.0f, false },
        { 3, "LFE", "LFE1",     0.0f, -30.0f, -1.0f,  1.0f, -1.0f, true  },
        { 4, "Ls",  "M+110",  110.0f,   0.0f, -1.0f, -1.0f,  0.0f, false },
        { 5, "Rs",  "M-110", -110.0f,   0.0f,  1.0f, -1.0f,  0.0f, false }
    };
    static const std::vector<SpeakerSpec> fiveOneFourSpec {
        { 0, "L",   "M+030",   30.0f,   0.0f, -1.0f,  1.0f,  0.0f, false },
        { 1, "R",   "M-030",  -30.0f,   0.0f,  1.0f,  1.0f,  0.0f, false },
        { 2, "C",   "M+000",    0.0f,   0.0f,  0.0f,  1.0f,  0.0f, false },
        { 3, "LFE", "LFE1",     0.0f, -30.0f, -1.0f,  1.0f, -1.0f, true  },
        { 4, "Ls",  "M+110",  110.0f,   0.0f, -1.0f, -1.0f,  0.0f, false },
        { 5, "Rs",  "M-110", -110.0f,   0.0f,  1.0f, -1.0f,  0.0f, false },
        { 6, "Ltf", "U+030",   30.0f,  30.0f, -1.0f,  1.0f,  1.0f, false },
        { 7, "Rtf", "U-030",  -30.0f,  30.0f,  1.0f,  1.0f,  1.0f, false },
        { 8, "Ltr", "U+110",  110.0f,  30.0f, -1.0f, -1.0f,  1.0f, false },
        { 9, "Rtr", "U-110", -110.0f,  30.0f,  1.0f, -1.0f,  1.0f, false }
    };
    static const std::vector<SpeakerSpec> sevenOneSpec {
        // WAV channel mask 0x63F order: L R C LFE Lrs Rrs Lss Rss
        { 0, "L",   "M+030",   30.0f,   0.0f, -1.0f,  1.0f,  0.0f, false },
        { 1, "R",   "M-030",  -30.0f,   0.0f,  1.0f,  1.0f,  0.0f, false },
        { 2, "C",   "M+000",    0.0f,   0.0f,  0.0f,  1.0f,  0.0f, false },
        { 3, "LFE", "LFE1",     0.0f, -30.0f, -1.0f,  1.0f, -1.0f, true  },
        { 4, "Lrs", "M+135",  135.0f,   0.0f, -1.0f, -1.0f,  0.0f, false },
        { 5, "Rrs", "M-135", -135.0f,   0.0f,  1.0f, -1.0f,  0.0f, false },
        { 6, "Lss", "M+090",   90.0f,   0.0f, -1.0f,  0.0f,  0.0f, false },
        { 7, "Rss", "M-090",  -90.0f,   0.0f,  1.0f,  0.0f,  0.0f, false }
    };
    static const std::vector<SpeakerSpec> sevenOneTwoSpec {
        { 0, "L",   "M+030",   30.0f,   0.0f, -1.0f,  1.0f,  0.0f, false },
        { 1, "R",   "M-030",  -30.0f,   0.0f,  1.0f,  1.0f,  0.0f, false },
        { 2, "C",   "M+000",    0.0f,   0.0f,  0.0f,  1.0f,  0.0f, false },
        { 3, "LFE", "LFE1",     0.0f, -30.0f, -1.0f,  1.0f, -1.0f, true  },
        { 4, "Lss", "M+090",   90.0f,   0.0f, -1.0f,  0.0f,  0.0f, false },
        { 5, "Rss", "M-090",  -90.0f,   0.0f,  1.0f,  0.0f,  0.0f, false },
        { 6, "Lrs", "M+135",  135.0f,   0.0f, -1.0f, -1.0f,  0.0f, false },
        { 7, "Rrs", "M-135", -135.0f,   0.0f,  1.0f, -1.0f,  0.0f, false },
        { 8, "Ltm", "U+090",   90.0f,  30.0f, -1.0f,  0.0f,  1.0f, false },
        { 9, "Rtm", "U-090",  -90.0f,  30.0f,  1.0f,  0.0f,  1.0f, false }
    };
    static const std::vector<SpeakerSpec> sevenOneFourSpec {
        {  0, "L",   "M+030",   30.0f,   0.0f, -1.0f,  1.0f,  0.0f, false },
        {  1, "R",   "M-030",  -30.0f,   0.0f,  1.0f,  1.0f,  0.0f, false },
        {  2, "C",   "M+000",    0.0f,   0.0f,  0.0f,  1.0f,  0.0f, false },
        {  3, "LFE", "LFE1",     0.0f, -30.0f, -1.0f,  1.0f, -1.0f, true  },
        {  4, "Lss", "M+090",   90.0f,   0.0f, -1.0f,  0.0f,  0.0f, false },
        {  5, "Rss", "M-090",  -90.0f,   0.0f,  1.0f,  0.0f,  0.0f, false },
        {  6, "Lrs", "M+135",  135.0f,   0.0f, -1.0f, -1.0f,  0.0f, false },
        {  7, "Rrs", "M-135", -135.0f,   0.0f,  1.0f, -1.0f,  0.0f, false },
        {  8, "Ltf", "U+045",   45.0f,  30.0f, -1.0f,  1.0f,  1.0f, false },
        {  9, "Rtf", "U-045",  -45.0f,  30.0f,  1.0f,  1.0f,  1.0f, false },
        { 10, "Ltr", "U+135",  135.0f,  30.0f, -1.0f, -1.0f,  1.0f, false },
        { 11, "Rtr", "U-135", -135.0f,  30.0f,  1.0f, -1.0f,  1.0f, false }
    };
    static const std::vector<SpeakerSpec> nineOneSixSpec {
        {  0, "L",   "M+030",   30.0f,   0.0f, -1.0f,  1.0f,  0.0f, false },
        {  1, "R",   "M-030",  -30.0f,   0.0f,  1.0f,  1.0f,  0.0f, false },
        {  2, "C",   "M+000",    0.0f,   0.0f,  0.0f,  1.0f,  0.0f, false },
        {  3, "LFE", "LFE1",     0.0f, -30.0f, -1.0f,  1.0f, -1.0f, true  },
        {  4, "Lss", "M+090",   90.0f,   0.0f, -1.0f,  0.0f,  0.0f, false },
        {  5, "Rss", "M-090",  -90.0f,   0.0f,  1.0f,  0.0f,  0.0f, false },
        {  6, "Lrs", "M+135",  135.0f,   0.0f, -1.0f, -1.0f,  0.0f, false },
        {  7, "Rrs", "M-135", -135.0f,   0.0f,  1.0f, -1.0f,  0.0f, false },
        {  8, "Lw",  "M+060",   60.0f,   0.0f, -1.0f,  0.667f, 0.0f, false },
        {  9, "Rw",  "M-060",  -60.0f,   0.0f,  1.0f,  0.667f, 0.0f, false },
        { 10, "Ltf", "U+045",   45.0f,  30.0f, -1.0f,  1.0f,  1.0f, false },
        { 11, "Rtf", "U-045",  -45.0f,  30.0f,  1.0f,  1.0f,  1.0f, false },
        { 12, "Ltm", "U+090",   90.0f,  30.0f, -1.0f,  0.0f,  1.0f, false },
        { 13, "Rtm", "U-090",  -90.0f,  30.0f,  1.0f,  0.0f,  1.0f, false },
        { 14, "Ltr", "U+135",  135.0f,  30.0f, -1.0f, -1.0f,  1.0f, false },
        { 15, "Rtr", "U-135", -135.0f,  30.0f,  1.0f, -1.0f,  1.0f, false }
    };

    switch (layout)
    {
        case Layout::mono:         return monoSpec;
        case Layout::stereo:       return stereoSpec;
        case Layout::headphones:   return headphonesSpec;
        case Layout::fiveOne:      return fiveOneSpec;
        case Layout::fiveOneFour:  return fiveOneFourSpec;
        case Layout::sevenOne:     return sevenOneSpec;
        case Layout::sevenOneTwo:  return sevenOneTwoSpec;
        case Layout::sevenOneFour: return sevenOneFourSpec;
        case Layout::nineOneSix:   return nineOneSixSpec;
    }
    return stereoSpec;
}

torq::String channelName (Layout layout, int channel)
{
    if (layout == Layout::mono)
        return {};

    const auto& speakers = layoutSpeakers (layout);
    if (torq::isPositiveAndBelow (channel, (int) speakers.size()))
        return speakers[(size_t) channel].shortName;

    return torq::String (channel + 1);
}

torq::String ituSpeakerLabel (Layout layout, int channel)
{
    const auto& speakers = layoutSpeakers (layout);
    if (torq::isPositiveAndBelow (channel, (int) speakers.size()))
        return speakers[(size_t) channel].ituLabel;

    return torq::String (channel + 1);
}

torq::String channelName (int numChannels, int channel)
{
    if (numChannels == 1)
        return {};

    if (numChannels == 2 && torq::isPositiveAndBelow (channel, 2))
        return channel == 0 ? "L" : "R";

    if (numChannels == fiveOneChannels && torq::isPositiveAndBelow (channel, fiveOneChannels))
        return torq::StringArray { "L", "R", "C", "LFE", "Ls", "Rs" }[channel];

    if (numChannels == sevenOneChannels && torq::isPositiveAndBelow (channel, sevenOneChannels))
        return torq::StringArray { "L", "R", "C", "LFE", "Lrs", "Rrs", "Lss", "Rss" }[channel];

    if (numChannels == sevenOneTwoChannels && torq::isPositiveAndBelow (channel, sevenOneTwoChannels))
        return torq::StringArray { "L", "R", "C", "LFE", "Lss", "Rss", "Lrs", "Rrs", "Ltm", "Rtm" }[channel];

    if (numChannels == sevenOneFourChannels && torq::isPositiveAndBelow (channel, sevenOneFourChannels))
        return torq::StringArray { "L", "R", "C", "LFE", "Lss", "Rss", "Lrs", "Rrs", "Ltf", "Rtf", "Ltr", "Rtr" }[channel];

    if (numChannels == nineOneSixChannels && torq::isPositiveAndBelow (channel, nineOneSixChannels))
        return torq::StringArray { "L", "R", "C", "LFE", "Lss", "Rss", "Lrs", "Rrs", "Lw", "Rw", "Ltf", "Rtf", "Ltm", "Rtm", "Ltr", "Rtr" }[channel];

    return torq::String (channel + 1);
}

void foldDown (const float* const* in, float* left, float* right, int numFrames)
{
    for (int i = 0; i < numFrames; ++i)
    {
        const auto centre = foldGain * in[2][i];
        const auto l = in[0][i] + centre + foldGain * in[4][i];
        const auto r = in[1][i] + centre + foldGain * in[5][i];
        left[i] = l;
        right[i] = r;
    }
}

void foldDown (const float* const* in, int numChannels, float* left, float* right, int numFrames)
{
    if (numChannels == fiveOneChannels)
    {
        foldDown (in, left, right, numFrames);
        return;
    }

    if (numChannels == sevenOneChannels)
    {
        for (int i = 0; i < numFrames; ++i)
        {
            const auto centre = foldGain * in[2][i];
            left[i] = in[0][i] + centre + foldGain * in[4][i] + foldGain * in[6][i];
            right[i] = in[1][i] + centre + foldGain * in[5][i] + foldGain * in[7][i];
        }
        return;
    }

    if (numChannels == sevenOneTwoChannels)
    {
        for (int i = 0; i < numFrames; ++i)
        {
            const auto centre = foldGain * in[2][i];
            left[i] = in[0][i] + centre + foldGain * (in[4][i] + in[6][i] + in[8][i]);
            right[i] = in[1][i] + centre + foldGain * (in[5][i] + in[7][i] + in[9][i]);
        }
        return;
    }

    if (numChannels == sevenOneFourChannels)
    {
        for (int i = 0; i < numFrames; ++i)
        {
            const auto centre = foldGain * in[2][i];
            left[i] = in[0][i] + centre + foldGain * (in[4][i] + in[6][i] + in[8][i] + in[10][i]);
            right[i] = in[1][i] + centre + foldGain * (in[5][i] + in[7][i] + in[9][i] + in[11][i]);
        }
        return;
    }

    if (numChannels == nineOneSixChannels)
    {
        for (int i = 0; i < numFrames; ++i)
        {
            const auto centre = foldGain * in[2][i];
            left[i] = in[0][i] + centre + foldGain * (in[4][i] + in[6][i] + in[8][i] + in[10][i] + in[12][i] + in[14][i]);
            right[i] = in[1][i] + centre + foldGain * (in[5][i] + in[7][i] + in[9][i] + in[11][i] + in[13][i] + in[15][i]);
        }
        return;
    }

    foldDown (in, left, right, numFrames);
}

void foldDown (const float* const* in, Layout layout, float* left, float* right, int numFrames)
{
    if (layout == Layout::stereo || layout == Layout::headphones)
    {
        for (int i = 0; i < numFrames; ++i)
        {
            left[i] = in[0][i];
            right[i] = in[1][i];
        }
        return;
    }
    if (layout == Layout::mono)
    {
        for (int i = 0; i < numFrames; ++i)
            left[i] = right[i] = in[0][i];
        return;
    }
    // 5.1.4 (L R C LFE Ls Rs Ltf Rtf Ltr Rtr) has the same even=left, odd=right channel pattern
    // as 7.1.2 (10 ch) past LFE, so foldDown(in, 10, ...) applies identically.
    foldDown (in, layoutChannels (layout), left, right, numFrames);
}

void foldDownAdd (const float* const* in, int numChannels, float* left, float* right, int numFrames)
{
    if (numChannels == fiveOneChannels)
    {
        for (int i = 0; i < numFrames; ++i)
        {
            const auto centre = foldGain * in[2][i];
            left[i]  += in[0][i] + centre + foldGain * in[4][i];
            right[i] += in[1][i] + centre + foldGain * in[5][i];
        }
        return;
    }

    if (numChannels == sevenOneChannels)
    {
        for (int i = 0; i < numFrames; ++i)
        {
            const auto centre = foldGain * in[2][i];
            left[i]  += in[0][i] + centre + foldGain * in[4][i] + foldGain * in[6][i];
            right[i] += in[1][i] + centre + foldGain * in[5][i] + foldGain * in[7][i];
        }
        return;
    }

    if (numChannels == sevenOneTwoChannels)
    {
        for (int i = 0; i < numFrames; ++i)
        {
            const auto centre = foldGain * in[2][i];
            left[i]  += in[0][i] + centre + foldGain * (in[4][i] + in[6][i] + in[8][i]);
            right[i] += in[1][i] + centre + foldGain * (in[5][i] + in[7][i] + in[9][i]);
        }
        return;
    }

    if (numChannels == sevenOneFourChannels)
    {
        for (int i = 0; i < numFrames; ++i)
        {
            const auto centre = foldGain * in[2][i];
            left[i]  += in[0][i] + centre + foldGain * (in[4][i] + in[6][i] + in[8][i] + in[10][i]);
            right[i] += in[1][i] + centre + foldGain * (in[5][i] + in[7][i] + in[9][i] + in[11][i]);
        }
        return;
    }

    if (numChannels == nineOneSixChannels)
    {
        for (int i = 0; i < numFrames; ++i)
        {
            const auto centre = foldGain * in[2][i];
            left[i]  += in[0][i] + centre + foldGain * (in[4][i] + in[6][i] + in[8][i] + in[10][i] + in[12][i] + in[14][i]);
            right[i] += in[1][i] + centre + foldGain * (in[5][i] + in[7][i] + in[9][i] + in[11][i] + in[13][i] + in[15][i]);
        }
        return;
    }

    for (int i = 0; i < numFrames; ++i)
    {
        const auto centre = foldGain * in[2][i];
        left[i]  += in[0][i] + centre + foldGain * in[4][i];
        right[i] += in[1][i] + centre + foldGain * in[5][i];
    }
}

torq::Array<torq::File> orderForCombining (torq::Array<torq::File> files)
{
    const auto layout = [] (int count) -> torq::StringArray
    {
        if (count == fiveOneChannels)
            return { "l", "r", "c", "lfe", "ls", "rs" };

        if (count == sevenOneChannels)
            return { "l", "r", "c", "lfe", "lrs", "rrs", "lss", "rss" };

        if (count == sevenOneTwoChannels)
            return { "l", "r", "c", "lfe", "lss", "rss", "lrs", "rrs", "ltm", "rtm" };

        if (count == sevenOneFourChannels)
            return { "l", "r", "c", "lfe", "lss", "rss", "lrs", "rrs", "ltf", "rtf", "ltr", "rtr" };

        if (count == nineOneSixChannels)
            return { "l", "r", "c", "lfe", "lss", "rss", "lrs", "rrs", "lw", "rw", "ltf", "rtf", "ltm", "rtm", "ltr", "rtr" };

        return {};
    };
    const auto names = layout (files.size());
    std::vector<std::pair<int, torq::File>> placed;

    for (auto& f : files)
    {
        const auto stem = f.getFileNameWithoutExtension().toLowerCase();
        const auto cut = torq::jmax (stem.lastIndexOfChar (' '), stem.lastIndexOfChar ('_'), stem.lastIndexOfChar ('-'), stem.lastIndexOfChar ('.'));
        placed.emplace_back (cut >= 0 ? names.indexOf (stem.substring (cut + 1)) : -1, f);
    }

    std::sort (placed.begin(), placed.end(), [] (auto& a, auto& b) { return a.first < b.first; });
    auto named = ! names.isEmpty();

    for (size_t i = 0; named && i < placed.size(); ++i)
        named = placed[i].first == (int) i;

    if (named)
    {
        torq::Array<torq::File> ordered;

        for (auto& p : placed)
            ordered.add (p.second);

        return ordered;
    }

    std::sort (files.begin(), files.end(), [] (const torq::File& a, const torq::File& b)
    {
        return a.getFileName().compareNatural (b.getFileName()) < 0;
    });
    return files;
}

torq::String channelFileName (const torq::String& stem, int numChannels, int channel)
{
    const auto name = channelName (numChannels, channel);
    return stem + " " + (name.isNotEmpty() ? name : torq::String (channel + 1));
}

torq::BigInteger extraOutputs (int numChannels, int outputPairFirstChannel, bool separateOutputs)
{
    torq::BigInteger outputs;

    if (separateOutputs && numChannels > 2)
        outputs.setRange (outputPairFirstChannel + 2, torq::jmin (numChannels, maxPlayedChannels) - 2, true);

    return outputs;
}
}
