#pragma once

#include <torq/TorqHeader.h>
#include "FileInfo.h"
#include "PictureMap.h"

/** Opening and writing the formats Torqwave doesn't read or write itself, through an ffmpeg
    the user has installed (it is not part of Torqwave). */
namespace Ffmpeg
{
    /** The ffmpeg program: the first found of Homebrew's (/opt/homebrew/bin, /usr/local/bin),
        MacPorts' (/opt/local/bin) and the folders on the PATH. On Windows, ffmpeg.exe on the PATH,
        then where winget, Scoop and Chocolatey put the programs they install. Nothing if there is none. */
    torq::File find();

    /** File types offered to open through ffmpeg, besides those read directly. Video files give
        their first audio stream. */
    const torq::StringArray& importExtensions();

    /** Decodes the first audio stream of source into a 32-bit float WAV (RF64 when over 4 GB), at
        its own sample rate and channels. keepGoing (if given) is asked every 50 ms; false stops
        ffmpeg. Returns an error message, or empty on success. */
    torq::String decode (const torq::File& ffmpeg, const torq::File& source, const torq::File& wav,
                         const std::function<bool()>& keepGoing = {});

    struct Target
    {
        torq::String name, extension, codec;
        bool hasBitRate = false;   // lossy: takes a bit rate in kbps
        torq::Array<int> bitRates; // offered, highest first
        int defaultBitRate = 0;
    };

    /** The formats offered to export through ffmpeg. */
    const std::vector<Target>& targets();

    /** Encodes a WAV into target with ffmpeg (kbps for the lossy ones), with the info's tags, through a
        temporary file beside the target. Returns an error message, or empty on success. */
    torq::String encode (const torq::File& ffmpeg, const torq::File& wav, const torq::File& target, const Target&, int kbps,
                         const std::function<bool()>& keepGoing = {}, const FileInfo& info = {});

    /** How the audio goes into a video of this type (by its extension): AAC at 320 kbps in MP4 and
        M4V, 24-bit PCM in MOV and AVI, 24-bit FLAC in MKV and Opus at 256 kbps in WebM. */
    struct VideoAudio
    {
        torq::String codec, description;
        int kbps = 0;   // 0: lossless
    };

    VideoAudio audioForVideo (const torq::File& video);

    /** Writes target, of the video's type, with the WAV's audio as its only sound, encoded by
        audioForVideo, and the video's tags. Other sound tracks and subtitles are left out. The
        picture:
        - with the identity map (the sound's length never changed by an edit), the video's picture
          streams copied as they are (not re-encoded), with its chapters;
        - otherwise cut to follow the sound by the map, black where the sound has no picture or runs
          past the video's end, and encoded again (H.264 at CRF 18 in MP4, M4V, MOV and MKV, VP9 in
          WebM, MPEG-4 Part 2 in AVI), without chapters, which no longer fit.
        Through a temporary file beside the target, which must not be the video. Returns an error
        message, or empty on success. */
    torq::String replaceAudio (const torq::File& ffmpeg, const torq::File& video, const torq::File& wav, const torq::File& target,
                               const std::function<bool()>& keepGoing = {}, const PictureMap& picture = {}, double soundSeconds = 0.0);

    /** A video's first picture stream: its size, frame rate and length (all 0 when it can't be read),
        and the timecode of its first frame where the file has one ("01:00:00;00"; empty when not). */
    struct Picture
    {
        int width = 0, height = 0;
        double frameRate = 0.0, duration = 0.0;
        torq::String timecode;
    };

    Picture probePicture (const torq::File& ffmpeg, const torq::File& video);

    /** The times, in seconds from the video's start, of the frames of its first picture stream
        where the picture changes from the frame before by more than threshold (ffmpeg's scene
        score, 0 to 1: 0.3 finds hard cuts and leaves camera moves), found by ffmpeg's scene
        detection. Returns an error message, or empty on success. */
    torq::String findSceneChanges (const torq::File& ffmpeg, const torq::File& video, double threshold, std::vector<double>& times,
                                   const std::function<bool()>& keepGoing = {});

    /** The times in what findSceneChanges has ffmpeg print, in order. */
    std::vector<double> sceneChangeTimes (const torq::String& printed);

    /** The filter graph that cuts a video's picture to follow a sound by its map, ending in [v]. */
    torq::String recutFilter (const PictureMap&, double soundSeconds, const Picture&);

    /** A preview of a video's picture that the system can play, for videos it can't (MKV, WebM; on
        Windows also MP4 and QuickTime): the first picture stream at most 1280 pixels wide, a keyframe
        every 12 frames so it seeks quickly, no sound. On macOS H.264 in MP4, encoded with libx264, or
        VideoToolbox when ffmpeg has no libx264; on Windows Windows Media Video, which DirectShow plays. */
    torq::String makePreview (const torq::File& ffmpeg, const torq::File& video, const torq::File& target,
                              const std::function<bool()>& keepGoing = {});

    /** The file extension of the previews makePreview makes. */
    inline torq::String previewExtension()
    {
       #if TORQ_WINDOWS
        return ".wmv";
       #else
        return ".mp4";
       #endif
    }
}
