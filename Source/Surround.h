#pragma once

#include <torq/TorqHeader.h>

/** Surround and 3D spatial channel layouts:
    - 5.1 (6 ch): L R C LFE Ls Rs
    - 7.1 (8 ch): L R C LFE Lrs Rrs Lss Rss (WAV channel mask order)
    - 7.1.2 (10 ch): L R C LFE Lss Rss Lrs Rrs Ltm Rtm (standard Dolby Atmos / ITU-R BS.2076 bed order)
    - 7.1.4 (12 ch): L R C LFE Lss Rss Lrs Rrs Ltf Rtf Ltr Rtr
    - 9.1.6 (16 ch): L R C LFE Lss Rss Lrs Rrs Lw Rw Ltf Rtf Ltm Rtm Ltr Rtr

    Folding down to stereo uses ITU-R BS.775 gains: each side gets its own front channel, plus
    centre, side/rear surrounds, and height channels at -3 dB (0.7071). The LFE is left out. */
namespace Surround
{
    constexpr int fiveOneChannels = 6;
    constexpr int sevenOneChannels = 8;
    constexpr int sevenOneTwoChannels = 10;
    constexpr int sevenOneFourChannels = 12;
    constexpr int nineOneSixChannels = 16;

    /** Whether a file of this many channels is a classic surround bed (5.1 or 7.1). */
    constexpr bool isSurround (int numChannels) noexcept
    {
        return numChannels == fiveOneChannels || numChannels == sevenOneChannels;
    }

    /** Whether a file or bus of this many channels is a 3D spatial bed/rig (7.1.2, 7.1.4, or 9.1.6). */
    constexpr bool isSpatialBed (int numChannels) noexcept
    {
        return numChannels == sevenOneTwoChannels
            || numChannels == sevenOneFourChannels
            || numChannels == nineOneSixChannels;
    }

    /** Whether a channel count is any recognised multichannel surround/spatial layout. */
    constexpr bool isMultichannelLayout (int numChannels) noexcept
    {
        return isSurround (numChannels) || isSpatialBed (numChannels);
    }

    constexpr float foldGain = 0.70710678f;   // -3 dB

    /** The most channels played out of their own interface outputs (up to 9.1.6 = 16 ch). */
    constexpr int maxPlayedChannels = 16;

    /** Maximum total tracks in a pro ADM BWF master (7.1.2 bed + up to 118 dynamic objects). */
    constexpr int maxAdmTracks = 128;

    /** A channel's short name for stereo, 5.1, 7.1, 7.1.2, 7.1.4, and 9.1.6, otherwise its 1-based number. */
    torq::String channelName (int numChannels, int channel);

    /** Folds numFrames of 5.1 (six channel pointers in file order) down to stereo. */
    void foldDown (const float* const* fiveOne, float* left, float* right, int numFrames);

    /** Folds numFrames of 5.1, 7.1, 7.1.2, 7.1.4, or 9.1.6 down to stereo. */
    void foldDown (const float* const* surround, int numChannels, float* left, float* right, int numFrames);

    /** The interface outputs (counted from 0) that a file's channels past the first two play out of,
        when it plays to separate outputs: the outputs after the output pair, one each, for up to
        maxPlayedChannels channels. Nothing for mono or stereo, or when not playing to separate outputs. */
    torq::BigInteger extraOutputs (int numChannels, int outputPairFirstChannel, bool separateOutputs);

    /** Files to put side by side as one file's channels, in order: 6 (5.1), 8 (7.1), 10 (7.1.2),
        12 (7.1.4), or 16 (9.1.6) files whose names end in the channel names go in that order;
        otherwise natural name order. */
    torq::Array<torq::File> orderForCombining (torq::Array<torq::File>);

    /** The name for a file holding one channel of another: "Mix L.wav" for the left of "Mix.wav". */
    torq::String channelFileName (const torq::String& stem, int numChannels, int channel);
}
