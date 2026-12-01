#include "Surround.h"

namespace Surround
{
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
    if (numChannels != sevenOneChannels)
    {
        foldDown (in, left, right, numFrames);
        return;
    }

    for (int i = 0; i < numFrames; ++i)
    {
        const auto centre = foldGain * in[2][i];
        left[i] = in[0][i] + centre + foldGain * in[4][i] + foldGain * in[6][i];
        right[i] = in[1][i] + centre + foldGain * in[5][i] + foldGain * in[7][i];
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
