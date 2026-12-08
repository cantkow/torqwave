#include "Ffmpeg.h"

namespace Ffmpeg
{
#if ! TORQ_IOS
namespace
{
    /** Runs ffmpeg to the end; its last error line on failure, "Stopped." if keepGoing said so.
        What it printed goes in `printed`, when given. */
    torq::String run (const torq::File& ffmpeg, const torq::StringArray& arguments, const std::function<bool()>& keepGoing,
                      torq::String* printed = nullptr)
    {
        torq::StringArray command { ffmpeg.getFullPathName(), "-nostdin", "-hide_banner", "-v", "error", "-y" };
        command.addArray (arguments);
        torq::ChildProcess process;

        if (! process.start (command, torq::ChildProcess::wantStdErr | torq::ChildProcess::wantStdOut))
            return "ffmpeg could not be started: " + ffmpeg.getFullPathName();

        torq::MemoryOutputStream output;
        char buffer[4096];

        // Read as it goes, so a chatty ffmpeg never blocks on a full pipe.
        for (;;)
        {
            if (keepGoing != nullptr && ! keepGoing())
            {
                process.kill();
                return "Stopped.";
            }

            const auto n = process.readProcessOutput (buffer, sizeof (buffer));

            if (n > 0)
            {
                output.write (buffer, (size_t) n);
                continue;
            }

            if (! process.isRunning())
                break;

            torq::Thread::sleep (50);
        }

        if (printed != nullptr)
            *printed = output.toString();

        if (process.getExitCode() == 0)
            return {};

        auto lines = torq::StringArray::fromLines (output.toString().trim());
        lines.removeEmptyStrings();
        return "ffmpeg failed" + (lines.isEmpty() ? torq::String (".") : ": " + lines[lines.size() - 1]);
    }
}

torq::File find()
{
   #if TORQ_WINDOWS
    const auto env = [] (const char* name) { return torq::SystemStats::getEnvironmentVariable (name, {}); };
    torq::StringArray folders;
    folders.addTokens (env ("PATH"), ";", "\"");
    folders.add (env ("LOCALAPPDATA") + "/Microsoft/WinGet/Links");
    folders.add (env ("USERPROFILE") + "/scoop/shims");
    folders.add (env ("ProgramData") + "/chocolatey/bin");
    const torq::String program ("ffmpeg.exe");
   #else
    torq::StringArray folders { "/opt/homebrew/bin", "/usr/local/bin", "/opt/local/bin" };
    folders.addTokens (torq::SystemStats::getEnvironmentVariable ("PATH", {}), ":", {});
    const torq::String program ("ffmpeg");
   #endif

    for (auto folder : folders)
    {
        folder = folder.trim().unquoted();

        if (! torq::File::isAbsolutePath (folder))
            continue;

        if (const auto f = torq::File (folder).getChildFile (program); f.existsAsFile())
            return f;
    }

    return {};
}

const torq::StringArray& importExtensions()
{
    static const torq::StringArray extensions { "opus", "wma", "aac", "ac3", "eac3", "wv", "ape", "tta", "mka", "mp2", "amr", "dts",
                                                "mp4", "m4v", "m4b", "mov", "mkv", "webm", "avi",
                                               #if TORQ_WINDOWS
                                                "aifc", "caf",          // Core Audio reads these on the Mac
                                               #elif ! TORQ_MAC
                                                "aifc", "m4a", "caf",
                                               #endif
                                              };
    return extensions;
}

torq::String decode (const torq::File& ffmpeg, const torq::File& source, const torq::File& wav, const std::function<bool()>& keepGoing)
{
    // The tags go into the WAV's INFO chunk. Ogg files (Opus among them) keep them on the audio stream
    // rather than on the file.
    const auto tagsFrom = source.hasFileExtension ("opus;ogg;oga;spx") ? "0:s:a:0" : "0";
    torq::StringArray arguments { "-i", source.getFullPathName(), "-map", "0:a:0", "-map_metadata", tagsFrom, "-vn" };

    // AC-3 starts 256 frames late, which ffmpeg does not strip on its own (keeping whole 1,536-frame
    // blocks): trim and pad here so a file reads alike on every system.
    if (source.hasFileExtension ("ac3;eac3"))
        arguments.addArray ({ "-af", "atrim=start_sample=256,apad=pad_len=256" });

    arguments.addArray ({ "-c:a", "pcm_f32le", "-rf64", "auto", "-f", "wav", wav.getFullPathName() });
    return run (ffmpeg, arguments, keepGoing);
}

const std::vector<Target>& targets()
{
    static const std::vector<Target> list {
        { "Opus", "opus", "libopus", true, { 256, 192, 160, 128, 96, 64 }, 128 },
        { "Apple Lossless", "m4a", "alac", false, {}, 0 },
        { "WavPack", "wv", "wavpack", false, {}, 0 },
        { "AC-3", "ac3", "ac3", true, { 640, 448, 384, 320, 256, 192 }, 384 },
    };
    return list;
}

torq::String encode (const torq::File& ffmpeg, const torq::File& wav, const torq::File& target, const Target& t, int kbps,
                     const std::function<bool()>& keepGoing, const FileInfo& info)
{
    torq::TemporaryFile temp (target);
    torq::StringArray arguments { "-i", wav.getFullPathName(), "-c:a", t.codec };

    if (t.hasBitRate)
        arguments.addArray ({ "-b:a", torq::String (kbps) + "k" });

    arguments.addArray (FileInfoIO::ffmpegArguments (info));

    // Name the container rather than leave ffmpeg to guess it from the file name.
    arguments.addArray ({ "-f", t.extension == "m4a" ? "ipod" : t.extension, temp.getFile().getFullPathName() });

    if (const auto error = run (ffmpeg, arguments, keepGoing); error.isNotEmpty())
        return error;

    if (! temp.overwriteTargetFileWithTemporary())
        return "Could not replace " + target.getFullPathName();

    return {};
}

torq::String makePreview (const torq::File& ffmpeg, const torq::File& video, const torq::File& target, const std::function<bool()>& keepGoing)
{
    if (! target.getParentDirectory().createDirectory())
        return "Could not make the folder " + target.getParentDirectory().getFullPathName();

    torq::TemporaryFile temp (target);
    torq::String error;

   #if TORQ_WINDOWS
    // Windows Media Video, which DirectShow plays without anything installed (it can't play H.264 in MP4).
    // A key frame every 12 frames, for following the playhead.
    error = run (ffmpeg, { "-i", video.getFullPathName(), "-map", "0:v:0", "-an", "-sn", "-dn",
                           "-vf", "scale='min(1280,iw)':-2", "-pix_fmt", "yuv420p", "-g", "12", "-c:v", "wmv2", "-b:v", "6M",
                           "-f", "asf", temp.getFile().getFullPathName() }, keepGoing);
   #else
    for (const auto* encoder : { "libx264", "h264_videotoolbox" })
    {
        torq::StringArray arguments { "-i", video.getFullPathName(), "-map", "0:v:0", "-an", "-sn", "-dn",
                                      "-vf", "scale='min(1280,iw)':-2", "-pix_fmt", "yuv420p", "-g", "12", "-c:v", encoder };

        if (torq::String (encoder) == "libx264")
            arguments.addArray ({ "-preset", "veryfast", "-crf", "23" });
        else
            arguments.addArray ({ "-b:v", "6M" });

        arguments.addArray ({ "-movflags", "+faststart", "-f", "mp4", temp.getFile().getFullPathName() });
        error = run (ffmpeg, arguments, keepGoing);

        if (error.isEmpty() || error == "Stopped.")
            break;
    }
   #endif

    if (error.isNotEmpty())
        return error;

    if (! temp.overwriteTargetFileWithTemporary())
        return "Could not write " + target.getFullPathName();

    return {};
}
#endif   // ! TORQ_IOS

VideoAudio audioForVideo (const torq::File& video)
{
    if (video.hasFileExtension ("mov;avi"))  return { "pcm_s24le", "24-bit PCM", 0 };
    if (video.hasFileExtension ("mkv"))      return { "flac", "24-bit FLAC", 0 };
    if (video.hasFileExtension ("webm"))     return { "libopus", "Opus", 256 };
    return { "aac", "AAC", 320 };
}

#if ! TORQ_IOS
Picture probePicture (const torq::File& ffmpeg, const torq::File& video)
{
    // ffmpeg -i with no output describes the file on stderr (and exits with an error).
    torq::ChildProcess process;
    Picture p;

    if (! process.start (torq::StringArray { ffmpeg.getFullPathName(), "-hide_banner", "-nostdin", "-i", video.getFullPathName() }))
        return p;

    const auto text = process.readAllProcessOutput();

    for (auto line : torq::StringArray::fromLines (text))
    {
        line = line.trim();

        if (line.startsWith ("timecode") && line.contains (":") && p.timecode.isEmpty())
            p.timecode = line.fromFirstOccurrenceOf (":", false, false).trim();

        if (line.startsWith ("Duration:") && p.duration <= 0.0)
        {
            const auto t = torq::StringArray::fromTokens (line.fromFirstOccurrenceOf ("Duration:", false, false).upToFirstOccurrenceOf (",", false, false).trim(), ":", {});

            if (t.size() == 3)
                p.duration = t[0].getDoubleValue() * 3600.0 + t[1].getDoubleValue() * 60.0 + t[2].getDoubleValue();
        }

        if (line.startsWith ("Stream #") && line.contains ("Video:") && p.width == 0)
        {
            for (auto token : torq::StringArray::fromTokens (line.fromFirstOccurrenceOf ("Video:", false, false), ", ", {}))
            {
                if (p.width == 0 && token.containsOnly ("0123456789x") && token.contains ("x") && ! token.startsWith ("0x"))
                {
                    p.width = token.upToFirstOccurrenceOf ("x", false, false).getIntValue();
                    p.height = token.fromFirstOccurrenceOf ("x", false, false).getIntValue();
                }
            }

            const auto beforeFps = line.upToFirstOccurrenceOf (" fps", false, false);

            if (beforeFps != line)
                p.frameRate = beforeFps.fromLastOccurrenceOf (",", false, false).trim().getDoubleValue();
        }
    }

    return p;
}
#endif   // ! TORQ_IOS

std::vector<double> sceneChangeTimes (const torq::String& printed)
{
    // metadata=print writes "frame:3 pts:120 pts_time:4.8", then the frame's scene score.
    std::vector<double> times;

    for (auto line : torq::StringArray::fromLines (printed))
        if (line = line.trim(); line.startsWith ("frame:") && line.contains ("pts_time:"))
        {
            const auto time = line.fromFirstOccurrenceOf ("pts_time:", false, false).upToFirstOccurrenceOf (" ", false, false).trim();

            if (time.containsOnly ("0123456789.") && time.isNotEmpty())
                times.push_back (time.getDoubleValue());
        }

    std::sort (times.begin(), times.end());
    return times;
}

#if ! TORQ_IOS
torq::String findSceneChanges (const torq::File& ffmpeg, const torq::File& video, double threshold, std::vector<double>& times,
                               const std::function<bool()>& keepGoing)
{
    times.clear();
    torq::String printed;
    const auto filter = "select='gt(scene," + torq::String (torq::jlimit (0.01, 0.99, threshold), 3) + ")',metadata=print:file=-";
    const auto error = run (ffmpeg, { "-i", video.getFullPathName(), "-map", "0:v:0", "-an", "-sn", "-dn", "-vf", filter, "-f", "null", "-" },
                            keepGoing, &printed);

    if (error.isEmpty())
        times = sceneChangeTimes (printed);

    return error;
}
#endif   // ! TORQ_IOS

torq::String recutFilter (const PictureMap& map, double soundSeconds, const Picture& picture)
{
    // Cut on whole frames: each piece starts at the frame nearest its time, and takes the source's
    // frames from the one nearest its picture's time, so no rounding builds up from piece to piece.
    const auto rate = picture.frameRate;
    const auto rateText = torq::String (rate, 6);
    const auto frameOf = [rate] (double seconds) { return (torq::int64) std::llround (seconds * rate); };
    const auto sourceFrames = (torq::int64) std::floor (picture.duration * rate + 1.0e-6);
    torq::StringArray chains, labels;

    const auto addPicture = [&] (torq::int64 from, torq::int64 count)
    {
        const auto label = "[p" + torq::String (labels.size()) + "]";
        chains.add ("[0:v]fps=" + rateText + ",trim=start_frame=" + torq::String (from) + ":end_frame=" + torq::String (from + count)
                    + ",setpts=PTS-STARTPTS,scale=" + torq::String (picture.width) + ":" + torq::String (picture.height) + ",setsar=1,format=yuv420p" + label);
        labels.add (label);
    };

    const auto addBlack = [&] (torq::int64 count)
    {
        const auto label = "[p" + torq::String (labels.size()) + "]";
        chains.add ("color=c=black:s=" + torq::String (picture.width) + "x" + torq::String (picture.height) + ":r=" + rateText
                    + ",trim=end_frame=" + torq::String (count) + ",setsar=1,format=yuv420p" + label);
        labels.add (label);
    };

    auto pieces = map.getPieces();

    if (pieces.empty())
        pieces.push_back ({ 0.0, soundSeconds, 0.0 });

    for (size_t i = 0; i < pieces.size(); ++i)
    {
        const auto& p = pieces[i];
        const auto end = torq::jmin (soundSeconds, i + 1 < pieces.size() ? pieces[i + 1].start : soundSeconds);   // the last runs to the sound's end
        const auto count = frameOf (end) - frameOf (p.start);

        if (count <= 0)
            continue;

        // The picture there, then black for what runs past the video's end.
        const auto from = p.picture < 0.0 ? sourceFrames : frameOf (p.picture);
        const auto shown = torq::jlimit ((torq::int64) 0, count, sourceFrames - from);

        if (shown > 0)
            addPicture (from, shown);

        if (count > shown)
            addBlack (count - shown);
    }

    chains.add (labels.joinIntoString ("") + "concat=n=" + torq::String (labels.size()) + ":v=1:a=0[v]");
    return chains.joinIntoString (";");
}

#if ! TORQ_IOS
torq::String replaceAudio (const torq::File& ffmpeg, const torq::File& video, const torq::File& wav, const torq::File& target,
                           const std::function<bool()>& keepGoing, const PictureMap& map, double soundSeconds)
{
    if (target == video)
        return "The new video needs a name of its own: the original is read while it is written.";

    const auto audio = audioForVideo (video);
    const auto extension = video.getFileExtension().substring (1).toLowerCase();
    torq::TemporaryFile temp (target);
    torq::StringArray arguments { "-i", video.getFullPathName(), "-i", wav.getFullPathName() };

    if (map.isIdentity())
    {
        arguments.addArray ({ "-map", "0:v", "-map", "1:a:0", "-map_metadata", "0", "-map_chapters", "0", "-c:v", "copy" });
    }
    else
    {
        const auto picture = probePicture (ffmpeg, video);

        if (picture.width <= 0 || picture.height <= 0 || picture.frameRate <= 0.0 || picture.duration <= 0.0)
            return "The picture of " + video.getFileName() + " could not be read.";

        arguments.addArray ({ "-filter_complex", recutFilter (map, soundSeconds, picture), "-map", "[v]", "-map", "1:a:0",
                              "-map_metadata", "0", "-map_chapters", "-1" });

        if (extension == "webm")
            arguments.addArray ({ "-c:v", "libvpx-vp9", "-crf", "30", "-b:v", "0" });
        else if (extension == "avi")
            arguments.addArray ({ "-c:v", "mpeg4", "-q:v", "2" });
        else
            arguments.addArray ({ "-c:v", "libx264", "-crf", "18", "-preset", "medium", "-pix_fmt", "yuv420p" });
    }

    arguments.addArray ({ "-c:a", audio.codec });

    if (audio.kbps > 0)
        arguments.addArray ({ "-b:a", torq::String (audio.kbps) + "k" });

    if (audio.codec == "flac")
        arguments.addArray ({ "-sample_fmt", "s32", "-bits_per_raw_sample", "24" });

    arguments.addArray ({ "-f", extension == "mkv" ? "matroska" : extension == "m4v" ? "mp4" : extension, temp.getFile().getFullPathName() });

    if (const auto error = run (ffmpeg, arguments, keepGoing); error.isNotEmpty())
        return error;

    if (! temp.overwriteTargetFileWithTemporary())
        return "Could not write " + target.getFullPathName();

    return {};
}
#endif   // ! TORQ_IOS
}
