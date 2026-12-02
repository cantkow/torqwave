#pragma once

#include <torq/TorqHeader.h>
#include <vector>

/** Surround and 3D spatial channel layouts (ITU-R BS.2051-3 & BS.2094-2):
    - 2.0 (0+2+0, BS.2051 System A): L R
    - Headphones (BS.2051 System Z): HP_L HP_R
    - 5.1 (0+5+0, BS.2051 System B, 6 ch): L R C LFE Ls Rs
    - 5.1.4 (4+5+0, BS.2051 System D, 10 ch): L R C LFE Ls Rs Ltf Rtf Ltr Rtr
    - 7.1 (0+7+0, BS.2051 System I, 8 ch): L R C LFE Lrs Rrs Lss Rss (WAV channel mask order)
    - 7.1.2 (2+7+0, BS.2094-2, 10 ch): L R C LFE Lss Rss Lrs Rrs Ltm Rtm (Dolby Atmos / ADM bed order)
    - 7.1.4 (4+7+0, BS.2051 System J, 12 ch): L R C LFE Lss Rss Lrs Rrs Ltf Rtf Ltr Rtr
    - 9.1.6 (6+9+0, BS.2094-2, 16 ch): L R C LFE Lss Rss Lrs Rrs Lw Rw Ltf Rtf Ltm Rtm Ltr Rtr

    Folding down to stereo uses ITU-R BS.775 gains: each side gets its own front channel, plus
    centre, side/rear surrounds, and height channels at -3 dB (0.7071). The LFE is left out. */
namespace Surround
{
    constexpr int fiveOneChannels = 6;
    constexpr int fiveOneFourChannels = 10;
    constexpr int sevenOneChannels = 8;
    constexpr int sevenOneTwoChannels = 10;
    constexpr int sevenOneFourChannels = 12;
    constexpr int nineOneSixChannels = 16;

    /** Explicit loudspeaker/output layout identifier (disambiguates 10-ch 5.1.4 vs 7.1.2 and
        carries BS.2051-3 U+M+B and speaker label metadata). */
    enum class Layout
    {
        mono,
        stereo,        // BS.2051-3 System A (0+2+0)
        headphones,    // BS.2051-3 System Z (HP_L, HP_R)
        fiveOne,       // BS.2051-3 System B (0+5+0)
        fiveOneFour,   // BS.2051-3 System D (4+5+0)
        sevenOne,      // BS.2051-3 System I (0+7+0, WAV order)
        sevenOneTwo,   // BS.2094-2 (2+7+0)
        sevenOneFour,  // BS.2051-3 System J (4+7+0)
        nineOneSix     // BS.2094-2 (6+9+0)
    };

    /** Nominal polar (BS.2051-3) and Cartesian/allocentric (BS.2127-1 / BS.2094-2) speaker metadata. */
    struct SpeakerSpec
    {
        int channel = 0;
        const char* shortName = "";    // DAW short label: L, R, C, LFE, Ls, Lss, Lrs, Lw, Ltf, Ltm, Ltr...
        const char* ituLabel = "";     // BS.2051-3 / BS.2094-2 label: M+030, U+045, LFE1, HP_L...
        float azDeg = 0.0f;            // Nominal azimuth in degrees (+ left, - right)
        float elDeg = 0.0f;            // Nominal elevation in degrees (+ up)
        float cartX = 0.0f;            // Allocentric Cartesian X in [-1, 1] (+ right)
        float cartY = 1.0f;            // Allocentric Cartesian Y in [-1, 1] (+ front)
        float cartZ = 0.0f;            // Allocentric Cartesian Z in [-1, 1] (+ up)
        bool isLfe = false;
    };

    /** Channel count for an explicit Layout. */
    int layoutChannels (Layout) noexcept;

    /** Default Layout inferred from a bare channel count (10 defaults to 7.1.2). */
    Layout defaultLayoutForChannels (int numChannels) noexcept;

    /** BS.2051-3 U+M+B layout identifier ("0+2+0", "0+5+0", "4+5+0", "0+7+0", "2+7+0", "4+7+0", "6+9+0", "System Z"). */
    torq::String layoutBs2051Name (Layout);

    /** Human-readable layout label combining common and U+M+B forms. */
    torq::String layoutDisplayName (Layout);

    /** Complete ordered speaker specifications for a Layout. */
    const std::vector<SpeakerSpec>& layoutSpeakers (Layout);

    /** DAW short channel name for an explicit Layout. */
    torq::String channelName (Layout, int channel);

    /** BS.2051-3 / BS.2094-2 speaker label ("M+030", "U+045", "LFE1", "HP_L", etc.) for an explicit Layout. */
    torq::String ituSpeakerLabel (Layout, int channel);

    /** Whether a file of this many channels is a classic surround bed (5.1 or 7.1). */
    constexpr bool isSurround (int numChannels) noexcept
    {
        return numChannels == fiveOneChannels || numChannels == sevenOneChannels;
    }

    /** Whether a file or bus of this many channels is a 3D spatial bed/rig (7.1.2 / 5.1.4, 7.1.4, or 9.1.6). */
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

    /** Folds numFrames of 5.1 (six channel pointers in file order) down to stereo (overwrites left/right). */
    void foldDown (const float* const* fiveOne, float* left, float* right, int numFrames);

    /** Folds numFrames of 5.1, 7.1, 7.1.2, 7.1.4, or 9.1.6 down to stereo (overwrites left/right). */
    void foldDown (const float* const* surround, int numChannels, float* left, float* right, int numFrames);

    /** Folds numFrames of an explicit Layout down to stereo (overwrites left/right). */
    void foldDown (const float* const* surround, Layout layout, float* left, float* right, int numFrames);

    /** Folds numFrames of 5.1, 7.1, 7.1.2, 7.1.4, or 9.1.6 down to stereo additively (+= into left/right). */
    void foldDownAdd (const float* const* surround, int numChannels, float* left, float* right, int numFrames);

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
