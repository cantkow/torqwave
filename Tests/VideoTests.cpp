// The muted player's volume is checked to be exactly 0.
#pragma clang diagnostic ignored "-Wfloat-equal"

#include <torq/TorqHeader.h>
#include "../Source/AudioDocument.h"
#include "../Source/AudioEdits.h"
#include "../Source/AudioEngine.h"
#include "../Source/AudioFileIO.h"
#include "../Source/Ffmpeg.h"
#include "../Source/Video.h"
#include "../Source/PictureMap.h"
#include "../Source/Session.h"
#include "../Source/OfflineRender.h"
#include "TestUtils.h"
#include "VideoTests.h"

namespace
{
    using TestUtils::check;

    /** Runs a program to the end; what it wrote (stdout and stderr), or "" when it failed. */
    torq::String runTool (const torq::StringArray& command)
    {
        torq::ChildProcess p;

        if (! p.start (command))
            return {};

        const auto out = p.readAllProcessOutput();
        return p.getExitCode() == 0 ? out : torq::String();
    }

    /** The MD5 of each picture stream's packets, as copied (not decoded). */
    torq::String pictureHash (const torq::File& ffmpeg, const torq::File& video)
    {
        return runTool ({ ffmpeg.getFullPathName(), "-v", "error", "-i", video.getFullPathName(), "-map", "0:v", "-c", "copy",
                          "-f", "streamhash", "-hash", "md5", "-" }).trim();
    }

    /** Each stream's type and codec, as "video:h264 audio:aac". */
    torq::String streams (const torq::File& ffprobe, const torq::File& video)
    {
        auto lines = torq::StringArray::fromLines (runTool ({ ffprobe.getFullPathName(), "-v", "error", "-show_entries", "stream=codec_type,codec_name",
                                                              "-of", "csv=p=0", video.getFullPathName() }).trim());
        torq::StringArray out;

        for (auto& l : lines)
            if (l.contains (","))
                out.add (l.fromFirstOccurrenceOf (",", false, false) + ":" + l.upToFirstOccurrenceOf (",", false, false));

        return out.joinIntoString (" ");
    }
}

namespace
{
    /** A session's video: where its picture is at a session time, the sound it takes, and how it
        is kept in the session file and undone. */
    void testSessionVideo()
    {
        const auto before = Video::sessionPicture (1.0, 2.5), at = Video::sessionPicture (3.25, 2.5), from0 = Video::sessionPicture (0.75, 0.0);
        const auto range = Video::sessionRange (2.5, 2.0, 48000.0);
        check (before.blank && ! at.blank && std::abs (at.picture - 0.75) < 1.0e-9 && ! from0.blank && std::abs (from0.picture - 0.75) < 1.0e-9
                   && range == torq::Range<torq::int64> (120000, 216000),
               "session video: a video starting 2.5 s in shows black at 1 s and its 0.75 s at 3.25 s, and takes the session's frames "
               "120000 to 216000 for its 2 s");

        torq::AudioFormatManager formats;
        AudioFileIO::registerFormats (formats);
        torq::TemporaryFile folderTemp;
        const auto folder = folderTemp.getFile();
        const auto moved = folder.getChildFile ("Moved");
        moved.createDirectory();
        const auto video = folder.getChildFile ("Film.mp4");
        video.replaceWithText ("not read when a session is saved or opened");

        SessionState state;
        state.video = video;
        state.videoStart = 2.5;
        const auto sessionFile = folder.getChildFile ("With Video.tqsession");
        const auto saveError = SessionFile::save (state, sessionFile);
        const auto loaded = SessionFile::load (sessionFile, formats);

        // Moved with the session to another folder, the original gone: found by its relative path.
        sessionFile.copyFileTo (moved.getChildFile (sessionFile.getFileName()));
        video.copyFileTo (moved.getChildFile (video.getFileName()));
        video.deleteFile();
        const auto movedLoaded = SessionFile::load (moved.getChildFile (sessionFile.getFileName()), formats);

        const auto plainFile = folder.getChildFile ("Without.tqsession");
        SessionFile::save (SessionState(), plainFile);
        const auto plain = SessionFile::load (plainFile, formats);
        const auto xml = torq::parseXML (plainFile);

        check (saveError.isEmpty() && loaded.error.isEmpty() && loaded.state.video == video && std::abs (loaded.state.videoStart - 2.5) < 1.0e-9
                   && movedLoaded.state.video == moved.getChildFile ("Film.mp4") && plain.state.video == torq::File()
                   && xml != nullptr && xml->getChildByName ("VIDEO") == nullptr,
               "session video: kept in the session file with its start (2.5 s), found beside the session when both are moved, "
               "and a session without one has none");

        Session session;
        auto next = *session.getState();
        next.video = video;
        next.videoStart = 1.0;
        session.apply (std::move (next), "Attach Video");
        const auto attached = session.getState()->video == video;
        session.undo();
        check (attached && session.getState()->video == torq::File() && torq::exactlyEqual (session.getState()->videoStart, 0.0),
               "session video: attaching one is a step to undo");

        folder.deleteRecursively();
    }
}

void runVideoTests()
{
    testSessionVideo();

    // Following the playhead, against a player that starts 0.1 s after it is told to (as AVPlayer
    // was measured to, about 0.107 s), looked at 30 times a second.
    {
        struct FakePlayer
        {
            double latency = 0.1, from = 0.0, startAt = 0.0;
            bool playing = false;
            double at (double now) const      { return playing && now > startAt ? from + (now - startAt) : from; }
        };

        Video::Follower follower;
        follower.setFrameAccurate (false);
        FakePlayer fake;
        auto seeks = 0;

        // Plays the sound from `start` for `seconds`; the worst drift over its last second.
        const auto play = [&] (double& now, double start, double seconds)
        {
            auto worst = 0.0;

            for (double t = 0.0; t < seconds; t += 1.0 / 30.0, now += 1.0 / 30.0)
            {
                const auto audio = start + t;
                const auto f = follower.next (audio, true, fake.at (now), fake.playing, 10.0);

                if (f.seek)
                {
                    ++seeks;
                    fake.from = f.to;
                    fake.startAt = now + fake.latency;
                }

                if (f.play)
                {
                    fake.from = fake.at (now);
                    fake.playing = true;
                    fake.startAt = now + fake.latency;
                }

                if (t > seconds - 1.0)
                    worst = torq::jmax (worst, std::abs (fake.at (now) - audio));
            }

            return worst;
        };

        auto now = 0.0;
        const auto first = play (now, 1.0, 3.0);
        const auto firstSeeks = seeks;
        const auto learned = follower.getLead();

        const auto stopped = follower.next (4.0, false, fake.at (now), true, 10.0);
        fake.playing = false;
        fake.from = stopped.to;
        seeks = 0;
        const auto second = play (now, 2.0, 1.5);

        Video::Follower fresh;
        fresh.setFrameAccurate (false);
        const auto moved = fresh.next (2.0, false, 1.0, false, 10.0);
        const auto still = fresh.next (2.0, false, 2.0, false, 10.0);
        const auto pastEnd = fresh.next (12.0, true, 9.9, true, 10.0);

        check (first <= Video::driftAllowed && firstSeeks <= 3 && std::abs (learned - 0.1) < 0.034 && stopped.stop && stopped.seek && stopped.to == 4.0
                   && second <= Video::driftAllowed && seeks == 1 && moved.seek && moved.to == 2.0 && ! moved.play && ! still.seek && ! still.stop
                   && pastEnd.stop && pastEnd.seek && pastEnd.to == 10.0,
               "video: with a player starting 0.1 s late, the picture learns to aim " + torq::String (learned, 3) + " s ahead in "
               + torq::String (firstSeeks) + " seeks and stays within " + torq::String (first * 1000.0, 1) + " ms of the sound; played "
               "again, it is within " + torq::String (second * 1000.0, 1) + " ms with one seek; stopped, it shows the frame at the "
               "sound's place when that changes; past its end it stops on its last frame");
    }

    // Default-on frame-accurate Follower mode: host-clock anchored start, tight <= 12 ms lock
    // without rate-change stalls, automatic re-anchor on drift, and immediate loop-wrap resync.
    {
        Video::Follower f;
        const bool defaultOn = f.isFrameAccurate();

        double picPos = 0.0;
        bool picPlaying = false;
        int hostSyncs = 0;

        // Start at 1.0 s: emits host-clock anchored playSynced immediately.
        const auto startAct = f.next (1.0, true, picPos, picPlaying, 10.0);
        const bool startedWithHostSync = startAct.playSynced && ! startAct.seek && std::abs (startAct.to - 1.0) < 1.0e-9;
        picPlaying = true;
        picPos = 1.0 - 0.030; // simulate a cold decode landing 30 ms late
        ++hostSyncs;

        double worstLastSecond = 0.0;
        const double dt = 1.0 / 60.0;
        for (int i = 1; i <= 150; ++i)
        {
            const double audio = 1.0 + i * dt;
            picPos += dt;
            const auto act = f.next (audio, true, picPos, picPlaying, 10.0);
            if (act.playSynced)
            {
                ++hostSyncs;
                picPos = act.to; // warm GOP host-clock re-anchor lands dead on target
            }
            if (i >= 90)
                worstLastSecond = torq::jmax (worstLastSecond, std::abs (picPos - audio));
        }

        // Loop wrap backward (3.5 s -> 1.0 s) triggers immediate host-clock resync on the first tick.
        const auto loopAct = f.next (1.0, true, picPos, picPlaying, 10.0);
        const bool loopResynced = loopAct.playSynced && std::abs (loopAct.to - 1.0) < 1.0e-9;

        // Stopping pauses and lands exactly on the stopped audio timestamp.
        const auto stopAct = f.next (1.25, false, 1.24, true, 10.0);
        const bool stoppedCleanly = stopAct.stop && stopAct.seek && std::abs (stopAct.to - 1.25) < 1.0e-9;

        Video::Panel optPanel;
        const bool panelDefaultOn = optPanel.getSyncOptions().frameAccurate && torq::exactlyEqual (optPanel.getSyncOptions().offsetMs, 0.0);
        optPanel.setSyncOptions ({ true, 400.0 });
        const bool clampedHigh = optPanel.getSyncOptions().frameAccurate && torq::exactlyEqual (optPanel.getSyncOptions().offsetMs, 250.0);
        optPanel.setSyncOptions ({ false, -400.0 });
        const bool clampedLow = ! optPanel.getSyncOptions().frameAccurate && torq::exactlyEqual (optPanel.getSyncOptions().offsetMs, -250.0);

        check (defaultOn && startedWithHostSync && hostSyncs == 2
                   && worstLastSecond <= Video::frameAccurateTolerance && loopResynced && stoppedCleanly
                   && panelDefaultOn && clampedHigh && clampedLow,
               "video frame-accurate follower: enabled by default, host-clock start + 1 warm re-anchor holds drift to "
               + torq::String (worstLastSecond * 1000.0, 2) + " ms (syncs=" + torq::String (hostSyncs)
               + "), instant loop-wrap resync, and clamped +/-250 ms offset");
    }

    // Sub-block audio clock interpolation (DocumentPlayerProcessor::getHeardSecondsPrecise).
    {
        const double sr = 48000.0;
        const int blockN = 512; // 10.667 ms per block
        AudioDocument doc;
        torq::AudioBuffer<float> buf (2, (int) (sr * 2.0));
        buf.clear();
        doc.reset (AudioEdits::fromBuffer (std::move (buf)), sr, {}, 24);
        Session session;
        TrackEffects inserts;
        DocumentPlayerProcessor player (doc, session, inserts);
        player.setMode (DocumentPlayerProcessor::Mode::document);
        player.prepareToPlay (sr, blockN);
        player.setDeviceLatency (blockN);   // 512 samples
        player.setOutputLatency (256);      // 256 samples (total latency = 768 samples = 16.0 ms)
        player.play (0, -1);

        torq::AudioBuffer<float> io (DocumentPlayerProcessor::clickChannel + 2, blockN);
        torq::MidiBuffer midi;

        // Run 3 blocks (0..511, 512..1023, 1024..1535): anchor of block 2 is blockStartFrame=1024.
        // At dt=0 from block 2 start, heard frame = 1024 - 768 = 256 (5.333 ms).
        double beforeBlock2Ms = 0.0;
        for (int b = 0; b < 3; ++b)
        {
            if (b == 2)
                beforeBlock2Ms = torq::Time::getMillisecondCounterHiRes();
            io.clear();
            player.processBlock (io, midi);
        }
        const double afterBlock2Ms = torq::Time::getMillisecondCounterHiRes();
        const double anchorMs = 0.5 * (beforeBlock2Ms + afterBlock2Ms);

        const double t0 = player.getHeardSecondsPrecise (anchorMs);
        const double tHalf = player.getHeardSecondsPrecise (anchorMs + 5.0);
        const double tEnd = player.getHeardSecondsPrecise (anchorMs + 10.0);
        const double expectedBase = (1024.0 - 768.0) / sr;
        const double step1 = tHalf - t0;
        const double step2 = tEnd - tHalf;

        player.pause();
        const double stoppedSec = player.getHeardSecondsPrecise (anchorMs + 50.0);
        const double stoppedFrameSec = (double) player.getHeardFrame() / sr;

        check (std::abs (t0 - expectedBase) < 0.002 && std::abs (step1 - 0.005) < 0.001
                   && std::abs (step2 - 0.005) < 0.001 && std::abs (stoppedSec - stoppedFrameSec) < 1.0e-6,
               "video audio-clock interpolation: sub-block getHeardSecondsPrecise advances smoothly by "
               + torq::String (step1 * 1000.0, 2) + " ms / " + torq::String (step2 * 1000.0, 2)
               + " ms within a 512-sample block and matches exact latency (" + torq::String (t0 * 1000.0, 2) + " ms)");
    }

    // The picture following edits that change the sound's length.
    {
        const auto rate = 1000.0;   // a frame a millisecond, to read the times easily
        torq::AudioBuffer<float> b (1, 10000);

        for (int i = 0; i < b.getNumSamples(); ++i)
            b.setSample (0, i, (float) std::sin (0.01 * i));

        AudioDocument doc;
        doc.reset (AudioEdits::fromBuffer (std::move (b)), rate, {}, 24);
        const auto describe = [] (const PictureMap& m)
        {
            if (m.isIdentity())
                return torq::String ("identity");

            torq::StringArray parts;

            for (auto& p : m.getPieces())
                parts.add (torq::String (p.start, 1) + "+" + torq::String (p.length, 1) + (p.picture < 0.0 ? torq::String (" black") : "@" + torq::String (p.picture, 1)));

            return parts.joinIntoString (" ");
        };

        torq::StringArray steps;
        const auto note = [&] { steps.add (describe (doc.getPictureMap())); };

        doc.apply (AudioEdits::gain (*doc.getSnapshot(), 1000, 2000, -6.0f), "Gain");                 // in place
        note();
        doc.apply (AudioEdits::remove (*doc.getSnapshot(), 2000, 3000), "Delete");                    // 2-3 s cut
        note();
        doc.apply (AudioEdits::insertSilence (*doc.getSnapshot(), 500, 500), "Insert Silence");        // 0.5 s of nothing at 0.5
        note();
        const auto clip = AudioEdits::copy (*doc.getSnapshot(), 8000, 9000, rate);                    // the picture from 8.5 s
        doc.apply (AudioEdits::replaceWithClip (*doc.getSnapshot(), 0, 0, clip), "Paste");            // pasted at the start
        note();
        doc.apply (AudioEdits::fadeOut (*doc.getSnapshot(), 9000, 10500), "Fade Out");                 // in place again
        note();
        doc.undo();
        doc.undo();
        note();
        doc.redo();
        note();
        doc.applyNewRate (AudioEdits::remove (*doc.getSnapshot(), 0, 0), 2000.0, doc.getMarkers(), "Convert");   // the same time at another rate
        note();
        const auto saved = PictureMap::fromString (doc.getPictureMap().toString());

        const auto map = doc.getPictureMap();
        const auto at = [&] (double t) { const auto p = map.pictureAt (t); return p.has_value() ? torq::String (*p, 2) : torq::String ("black"); };

        check (steps.joinIntoString (" | ") == "identity | 0.0+2.0@0.0 2.0+7.0@3.0 | 0.0+0.5@0.0 0.5+0.5 black 1.0+1.5@0.5 2.5+7.0@3.0"
                                                " | 0.0+1.0@8.5 1.0+0.5@0.0 1.5+0.5 black 2.0+1.5@0.5 3.5+7.0@3.0"
                                                " | 0.0+1.0@8.5 1.0+0.5@0.0 1.5+0.5 black 2.0+1.5@0.5 3.5+7.0@3.0"
                                                " | 0.0+0.5@0.0 0.5+0.5 black 1.0+1.5@0.5 2.5+7.0@3.0"
                                                " | 0.0+1.0@8.5 1.0+0.5@0.0 1.5+0.5 black 2.0+1.5@0.5 3.5+7.0@3.0"
                                                " | 0.0+1.0@8.5 1.0+0.5@0.0 1.5+0.5 black 2.0+1.5@0.5 3.5+7.0@3.0"
                   && saved == map && at (0.25) == "8.75" && at (1.25) == "0.25" && at (1.75) == "black" && at (4.0) == "3.50" && at (12.0) == "11.50",
               "video: the picture follows edits that change the sound's length: a cut jumps it, inserted silence has none (black), audio "
               "pasted from elsewhere brings its picture, edits in place and a rate conversion leave it, undo and redo take it back and "
               "forth, and it is saved and read back as text (steps: " + steps.joinIntoString (" | ") + ")");
    }

    // The video a file remembers.
    {
        const auto movie = torq::File::getSpecialLocation (torq::File::tempDirectory).getChildFile ("Scene.MOV");
        const auto sound = movie.withFileExtension ("wav");
        const auto other = movie.withFileExtension ("mp4");
        auto one = AudioEdits::fromBuffer (torq::AudioBuffer<float> (2, 10));
        AudioDocument a, b;
        a.reset (one, 48000.0, movie, 24);
        b.reset (one, 48000.0, sound, 24);
        const auto fromVideo = a.getVideo() == movie && b.getVideo() == torq::File();
        b.setVideo (other);
        a.markSaved (sound, 24);
        const auto keptOnSave = a.getVideo() == movie;
        a.swapWith (b);
        const auto swapped = a.getVideo() == other && b.getVideo() == movie;
        b.reset (one, 48000.0, sound, 24);

        check (Video::isVideoFile (movie) && Video::isVideoFile (other) && ! Video::isVideoFile (sound) && ! Video::isVideoFile (movie.withFileExtension ("m4a"))
                   && fromVideo && keptOnSave && swapped && b.getVideo() == torq::File(),
               "video: a file opened from a video (MP4, M4V, MOV, MKV, WebM, AVI, any case) remembers it, through Save As and switching "
               "files; one attached is kept the same way; opening another file forgets it");
    }

    const auto ffmpeg = Ffmpeg::find();
    const auto ffprobe = ffmpeg.getSiblingFile ("ffprobe" + ffmpeg.getFileExtension());   // ffprobe.exe on Windows

    if (ffmpeg == torq::File() || ! ffprobe.existsAsFile())
    {
        std::cout << "NOTE  video tests with ffmpeg skipped: no ffmpeg and ffprobe installed" << std::endl;
        return;
    }

    torq::AudioFormatManager formats;
    AudioFileIO::registerFormats (formats);
    torq::TemporaryFile folderTemp;
    const auto folder = folderTemp.getFile();
    folder.createDirectory();

    // The new sound: 2 s at 48 kHz, a different tone on each side, made here.
    const auto rate = 48000.0;
    const int n = 96000;
    torq::AudioBuffer<float> fresh (2, n);

    for (int i = 0; i < n; ++i)
    {
        fresh.setSample (0, i, (float) (0.4 * std::sin (torq::MathConstants<double>::twoPi * 1000.0 * i / rate)));
        fresh.setSample (1, i, (float) (0.3 * std::sin (torq::MathConstants<double>::twoPi * 660.0 * i / rate)));
    }

    const auto freshWav = folder.getChildFile ("fresh.wav");
    AudioFileIO::save (*AudioEdits::fromBuffer (torq::AudioBuffer<float> (fresh)), rate, freshWav, 32, formats);

    // A test video of each type: 2 s of a moving test picture, 320 x 240 at 25 frames a second,
    // with a 440 Hz tone as its sound.
    struct Kind { torq::String extension; torq::StringArray codecs; torq::String picture, sound; };
    const std::vector<Kind> kinds { { "mp4", { "-c:v", "libx264", "-c:a", "aac" }, "h264", "aac" },
                                    { "m4v", { "-c:v", "libx264", "-c:a", "aac", "-f", "mp4" }, "h264", "aac" },
                                    { "mov", { "-c:v", "libx264", "-c:a", "aac" }, "h264", "pcm_s24le" },
                                    { "mkv", { "-c:v", "libx264", "-c:a", "aac" }, "h264", "flac" },
                                    { "webm", { "-c:v", "libvpx-vp9", "-c:a", "libopus" }, "vp9", "opus" },
                                    { "avi", { "-c:v", "mpeg4", "-c:a", "pcm_s16le" }, "mpeg4", "pcm_s24le" } };
    std::map<torq::String, torq::File> made;

    for (auto& k : kinds)
    {
        const auto video = folder.getChildFile ("Clip." + k.extension);
        torq::StringArray command { ffmpeg.getFullPathName(), "-v", "error", "-y", "-f", "lavfi", "-i", "testsrc2=size=320x240:rate=25:duration=2",
                                    "-f", "lavfi", "-i", "sine=frequency=440:sample_rate=48000:duration=2", "-ac", "2", "-pix_fmt", "yuv420p" };
        command.addArray (k.codecs);
        command.add (video.getFullPathName());
        runTool (command);

        if (! video.existsAsFile())
        {
            check (false, "video: ffmpeg made a test ." + k.extension + " video");
            continue;
        }

        made[k.extension] = video;

        // Opened: its sound. Then new sound put into a copy.
        const auto opened = AudioFileIO::load (video, formats);
        const auto target = folder.getChildFile ("Clip (new sound)." + k.extension);
        const auto error = Ffmpeg::replaceAudio (ffmpeg, video, freshWav, target);
        const auto back = AudioFileIO::load (target, formats);
        const auto expected = "video:" + k.picture + " audio:" + k.sound;
        const auto got = streams (ffprobe, target);

        // How close the sound read back is to what went in: the worst sample error, and the
        // signal-to-error ratio over the middle second (clear of the encoders' edges).
        auto worst = 0.0, signal = 0.0, noise = 0.0;
        auto frames = 0;

        if (back.snapshot != nullptr)
        {
            frames = (int) back.snapshot->getNumFrames();
            torq::AudioBuffer<float> b (back.snapshot->getNumChannels(), frames);
            back.snapshot->read (b, 0, 0, frames);

            for (int ch = 0; ch < 2 && ch < b.getNumChannels(); ++ch)
                for (int i = 0; i < torq::jmin (n, frames); ++i)
                {
                    const auto e = (double) b.getSample (ch, i) - fresh.getSample (ch, i);
                    worst = torq::jmax (worst, std::abs (e));

                    if (i >= 24000 && i < 72000)
                    {
                        signal += (double) fresh.getSample (ch, i) * fresh.getSample (ch, i);
                        noise += e * e;
                    }
                }
        }

        const auto snr = noise > 0.0 ? 10.0 * std::log10 (signal / noise) : 999.0;
        const auto lossless = Ffmpeg::audioForVideo (video).kbps == 0;
        const auto soundOk = back.snapshot != nullptr && back.snapshot->getNumChannels() == 2 && std::abs (back.sampleRate - rate) < 0.5
                             && (lossless ? frames == n && worst <= 1.0 / 8388608.0 : std::abs (frames - n) <= 2048 && snr > 20.0);

        check (opened.snapshot != nullptr && std::abs (opened.snapshot->getNumFrames() - n) <= 2048 && error.isEmpty() && got == expected
                   && pictureHash (ffmpeg, target).isNotEmpty() && pictureHash (ffmpeg, target) == pictureHash (ffmpeg, video) && soundOk,
               "video ." + k.extension + ": its sound opens, and the new sound goes into a copy with the picture's packets unchanged "
               "(same MD5) and one sound track, " + got + ", " + (lossless ? "within 1 step of 24 bits (worst " + torq::String (worst * 8388608.0, 2) + " steps)"
                                                                           : torq::String (snr, 1) + " dB signal to error over its middle second")
               + ", " + torq::String (frames) + " frames back of " + torq::String (n) + (error.isNotEmpty() ? " (" + error + ")" : torq::String()));
    }

    // Cut to follow edits: a 4 s, 25 frame-a-second video whose frame N is a flat grey of 30 + 2N (up to 228, inside video's 16-235),
    // so each frame written can be told by its brightness (black is 16), to within a third of a step.
    {
        const auto video = folder.getChildFile ("Counted.mp4");
        runTool ({ ffmpeg.getFullPathName(), "-v", "error", "-y", "-f", "lavfi", "-i", "color=c=black:s=16x16:r=25:d=4",
                   "-f", "lavfi", "-i", "sine=frequency=440:sample_rate=48000:duration=4", "-ac", "2",
                   "-vf", "geq=lum='30+2*N':cb=128:cr=128", "-c:v", "libx264", "-qp", "0", "-pix_fmt", "yuv420p", "-c:a", "aac", video.getFullPathName() });

        AudioDocument doc;
        auto opened = AudioFileIO::load (video, formats);
        const auto soundRate = opened.sampleRate;
        doc.reset (opened.snapshot, soundRate, video, 32);
        const auto f = [&] (double s) { return (torq::int64) std::llround (s * soundRate); };
        doc.apply (AudioEdits::remove (*doc.getSnapshot(), f (1.0), f (2.0)), "Delete");          // 1-2 s cut
        doc.apply (AudioEdits::insertSilence (*doc.getSnapshot(), f (0.5), f (0.4)), "Silence");  // 0.4 s of black at 0.5 s
        const auto map = doc.getPictureMap();
        const auto seconds = (double) doc.getNumFrames() / soundRate;

        const auto wav = folder.getChildFile ("counted.wav");
        AudioFileIO::save (*doc.getSnapshot(), soundRate, wav, 32, formats);
        const auto target = folder.getChildFile ("Counted (new sound).mp4");
        const auto error = Ffmpeg::replaceAudio (ffmpeg, video, wav, target, {}, map, seconds);

        // Each frame written, as its mean brightness, against what the map says it should show.
        torq::ChildProcess decode;
        torq::MemoryOutputStream raw;

        if (decode.start (torq::StringArray { ffmpeg.getFullPathName(), "-v", "error", "-i", target.getFullPathName(), "-map", "0:v",
                                              "-f", "rawvideo", "-pix_fmt", "gray", "-" }, torq::ChildProcess::wantStdOut))
        {
            char buffer[8192];

            for (int got; (got = decode.readProcessOutput (buffer, sizeof (buffer))) > 0;)
                raw.write (buffer, (size_t) got);
        }

        const auto frames = (int) (raw.getDataSize() / 256);
        auto wrong = 0;
        torq::StringArray firstWrong;

        for (int k = 0; k < frames; ++k)
        {
            const auto* px = static_cast<const torq::uint8*> (raw.getData()) + k * 256;
            auto sum = 0;

            for (int i = 0; i < 256; ++i)
                sum += px[i];

            const auto mean = sum / 256.0;
            // The piece this frame is in (each starts at the frame nearest its time), and the source frame
            // it should show: the one nearest the piece's picture time, counted on from there.
            const auto frameOf = [] (double s) { return (int) std::llround (s * 25.0); };
            const PictureMap::Piece* piece = nullptr;

            for (auto& p : map.getPieces())
                if (frameOf (p.start) <= k)
                    piece = &p;

            const auto source = piece == nullptr ? k : (piece->picture < 0.0 ? -1 : frameOf (piece->picture) + k - frameOf (piece->start));

            // Video brightness 16-235 read back as full-range grey: (Y - 16) * 255 / 219, 2.33 a frame.
            const auto luma = source >= 0 ? 30.0 + 2.0 * source : 16.0;
            const auto expected = (luma - 16.0) * 255.0 / 219.0;

            if (std::abs (mean - expected) > 1.0)
            {
                ++wrong;

                if (firstWrong.size() < 4)
                    firstWrong.add (torq::String (k) + ":" + torq::String (mean, 1) + "/" + torq::String (expected, 1));
            }
        }

        check (error.isEmpty() && frames == 85 && wrong == 0 && streams (ffprobe, target) == "video:h264 audio:aac",
               "video: with 1 s of sound cut and 0.4 s of silence inserted, the picture is cut to follow on whole frames: " + torq::String (frames)
               + " frames for 3.4 s, each one the source frame the map gives, or black (" + torq::String (wrong) + " wrong, read by brightness), "
               "encoded again as H.264 with the sound" + (firstWrong.isEmpty() ? torq::String() : " (" + firstWrong.joinIntoString (" ") + ")")
               + (error.isNotEmpty() ? " (" + error + ")" : torq::String()));
    }

    // Writing over the video itself is refused, and the video is left as it was.
    if (made.count ("mp4") > 0)
    {
        const auto video = made["mp4"];
        const auto before = video.getSize();
        const auto error = Ffmpeg::replaceAudio (ffmpeg, video, freshWav, video);
        check (error.isNotEmpty() && video.getSize() == before, "video: putting new sound into the video itself, in place, is refused");
    }

    // The Video panel: shows a video and follows the playhead. Previews go to a folder of the test's own.
    Video::setPreviewFolder (folder.getChildFile ("Previews"));

    {
        Video::Panel panel;
        panel.setSize (400, 320);

        auto audio = 1.0;
        auto playing = false;
        panel.readPlayhead = [&] { return std::optional<Video::Panel::Playhead> ({ audio, playing, false }); };

       #if TORQ_MAC
        const torq::StringArray previewed { "mkv", "webm" };
        const torq::String expectedShown ("mp4,m4v,mov,mkv (preview),webm (preview),avi");
       #else
        // FramePlayer decodes every type with ffmpeg on Windows and Linux: no previews.
        const torq::StringArray previewed;
        const torq::String expectedShown ("mp4,m4v,mov,mkv,webm,avi");
       #endif
        torq::StringArray shown, refused;
        auto refusalSaid = true, previewsOk = true;
        torq::String previewSeen;   // a preview that wasn't right: its length and size
        torq::Array<torq::int64> previewTimes;
        auto reopenMs = 0.0;

        for (auto& k : kinds)
        {
            if (made.count (k.extension) == 0)
                continue;

            panel.setFile (made[k.extension]);
            TestUtils::runUntil ([&] { panel.update(); return panel.isReady() || panel.getMessage().contains ("can't be shown"); }, 30000);
            (panel.isReady() ? shown : refused).add (k.extension + (panel.isShowingPreview() ? " (preview)" : ""));
            refusalSaid = refusalSaid && (panel.isReady() || panel.getMessage().contains ("can't be shown"));

            if (panel.isShowingPreview() && panel.isReady())
            {
                // The player can still be reading the preview's length and size when the panel is
                // ready (seen on a busy machine): given a few seconds to have them.
                auto* pp = panel.getPlayer();
                const auto previewRight = [pp] { return std::abs (pp->getVideoDuration() - 2.0) < 0.05 && pp->getVideoNativeSize() == torq::Rectangle<int> (320, 240); };
                TestUtils::runUntil (previewRight, 5000);
                previewsOk = previewsOk && previewRight() && Video::previewFile (made[k.extension]).existsAsFile();

                if (! previewRight())
                    previewSeen << k.extension << ": " << torq::String (pp->getVideoDuration(), 3) << " s, " << pp->getVideoNativeSize().toString() << "; ";
                previewTimes.add (Video::previewFile (made[k.extension]).getLastModificationTime().toMilliseconds());
            }
        }

        // Shown again: the preview kept is used, not made again.
        torq::Array<torq::int64> timesAgain;

        for (auto e : previewed)
            if (made.count (e) > 0)
            {
                panel.setFile ({});
                const auto start = torq::Time::getMillisecondCounterHiRes();
                panel.setFile (made[e]);
                TestUtils::runUntil ([&] { panel.update(); return panel.isReady(); }, 8000);
                reopenMs = torq::jmax (reopenMs, torq::Time::getMillisecondCounterHiRes() - start);
                timesAgain.add (Video::previewFile (made[e]).getLastModificationTime().toMilliseconds());
            }

        panel.setFile (made.count ("mp4") > 0 ? made["mp4"] : torq::File());
        TestUtils::runUntil ([&] { panel.update(); return panel.isReady(); }, 8000);
        auto* p = panel.getPlayer();
        TestUtils::runUntil ([p] { return p == nullptr || (std::abs (p->getVideoDuration() - 2.0) < 0.05 && ! p->getVideoNativeSize().isEmpty()); }, 5000);
        const auto opened = p != nullptr && panel.isReady() && std::abs (p->getVideoDuration() - 2.0) < 0.05
                            && p->getVideoNativeSize() == torq::Rectangle<int> (320, 240)
                            && (p->getAudioVolume() == 0.0f || panel.isShowingPreview());   // a preview has no sound to turn down
        const auto openedSeen = p == nullptr ? torq::String ("opened (no player)")
                                             : "opened (" + torq::String (p->getVideoDuration(), 3) + " s, " + p->getVideoNativeSize().toString()
                                                   + ", volume " + torq::String (p->getAudioVolume(), 2) + ")";

        audio = 1.24;
        panel.update();
        TestUtils::runUntil ([&] { return p == nullptr || std::abs (p->getPlayPosition() - 1.24) < 0.001; }, 8000);
        const auto stoppedAt = p != nullptr ? p->getPlayPosition() : -1.0;

        // Playing: the picture plays along; how far off it is after 1.5 s (having learned how late
        // the player starts).
        playing = true;
        audio = 0.2;
        const auto start = torq::Time::getMillisecondCounterHiRes();
        panel.update();
        TestUtils::runUntil ([&]
        {
            audio = 0.2 + (torq::Time::getMillisecondCounterHiRes() - start) / 1000.0;
            panel.update();
            return torq::Time::getMillisecondCounterHiRes() - start > 1500.0;
        }, 3000);
        const auto drift = p != nullptr ? std::abs (p->getPlayPosition() - audio) : 99.0;
        const auto wasPlaying = p != nullptr && p->isPlaying();

        playing = false;
        audio = 0.2;
        panel.update();
        TestUtils::runUntil ([&] { return p == nullptr || (! p->isPlaying() && std::abs (p->getPlayPosition() - 0.2) < 0.001); }, 8000);
        const auto stoppedAgain = p != nullptr && ! p->isPlaying() && std::abs (p->getPlayPosition() - 0.2) < 0.001;

        panel.setFile ({});
        const auto none = panel.getPlayer() == nullptr && panel.getMessage().isNotEmpty();

        // Named when they fail, so a failure on a busy machine says which part.
        torq::StringArray failed;

        for (auto [ok, part] : std::initializer_list<std::pair<bool, torq::String>> { { shown.joinIntoString (",") == expectedShown && refused.isEmpty(), "shown" },
                                 { refusalSaid, "refusal" }, { previewsOk, previewSeen.isEmpty() ? torq::String ("previews") : "previews (" + previewSeen.trimEnd() + ")" },
                                 { previewTimes == timesAgain && previewTimes.size() == previewed.size(), "previews kept" }, { opened, openedSeen },
                                 { std::abs (stoppedAt - 1.24) < 0.001, "stopped" }, { wasPlaying, "playing" },
                                 { drift <= Video::driftAllowed, "drift" }, { stoppedAgain, "stopped again" }, { none, "none" } })
            if (! ok)
                failed.add (part);

        check (failed.isEmpty(),
               "video panel: shows MP4, M4V, MOV and an MPEG-4 AVI itself, and MKV and WebM through a preview ffmpeg makes (2 s long, "
               "320 x 240), kept and used again without being made again (shown again within " + torq::String (torq::roundToInt (reopenMs)) + " ms) (shown: "
               + shown.joinIntoString (", ") + "; not: " + refused.joinIntoString (", ") + "); "
               "320 x 240 and 2 s long, silent; stopped, it shows the frame at the playhead (" + torq::String (stoppedAt, 3) + " s for 1.24); "
               "playing, it plays along, " + torq::String (drift * 1000.0, 1) + " ms from the sound after 1.5 s; stopped again, back to "
               "the playhead; with no video, a message" + (failed.isEmpty() ? torq::String() : " (failed: " + failed.joinIntoString (", ") + ")"));
    }

    // A session's mix into its video: from the video's start for its length. A stereo tone from
    // 1 s in, the video starting at 0.5 s, so the tone comes in half a second into the new video.
    if (made.count ("mov") > 0)
    {
        SessionState state;
        state.sampleRate = rate;
        torq::AudioBuffer<float> tone (2, 3 * 48000);

        for (int i = 0; i < tone.getNumSamples(); ++i)
        {
            tone.setSample (0, i, (float) (0.4 * std::sin (torq::MathConstants<double>::twoPi * 440.0 * i / rate)));
            tone.setSample (1, i, (float) (0.3 * std::sin (torq::MathConstants<double>::twoPi * 550.0 * i / rate)));
        }

        SessionClip clip;
        clip.id = state.nextId++;
        clip.name = "tone";
        clip.audio = AudioEdits::fromBuffer (std::move (tone));
        clip.position = 48000;
        clip.length = clip.audio->getNumFrames();
        state.addTrack().clips.push_back (clip);
        state.video = made["mov"];
        state.videoStart = 0.5;

        const auto target = folder.getChildFile ("Clip (mix).mov");
        const auto error = Video::saveMixInto (state, nullptr, ffmpeg, target, formats);
        const auto back = AudioFileIO::load (target, formats);
        torq::AudioBuffer<float> expected;
        OfflineRender::mixSession (state, { 24000, 24000 + n }, expected, nullptr, {});

        auto worst = 1.0;
        auto firstSound = -1;

        if (back.snapshot != nullptr && back.snapshot->getNumFrames() == n && expected.getNumSamples() == n)
        {
            worst = 0.0;
            torq::AudioBuffer<float> b (2, n);
            back.snapshot->read (b, 0, 0, n);

            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < n; ++i)
                {
                    worst = torq::jmax (worst, std::abs ((double) b.getSample (ch, i) - expected.getSample (ch, i)));

                    if (firstSound < 0 && std::abs (b.getSample (ch, i)) > 1.0e-4f)
                        firstSound = i;
                }
        }

        check (error.isEmpty() && worst <= 1.0 / 8388608.0 && firstSound >= 24000 && firstSound < 24000 + 48
                   && pictureHash (ffmpeg, target).isNotEmpty() && pictureHash (ffmpeg, target) == pictureHash (ffmpeg, made["mov"]),
               "session video: the mix from the video's start (0.5 s) for its 2 s goes into a copy with the picture's packets unchanged "
               "(same MD5), the session's own mix of that time within 1 step of 24 bits (worst " + torq::String (worst * 8388608.0, 2)
                   + " steps), the tone coming in at frame " + torq::String (firstSound) + " (24000 is 0.5 s)"
                   + (error.isNotEmpty() ? " (" + error + ")" : torq::String()));

        const auto stoppedTarget = folder.getChildFile ("Clip (stopped).mov");
        const auto stopped = Video::saveMixInto (state, nullptr, ffmpeg, stoppedTarget, formats, [] (float) { return false; });
        auto missing = state;
        missing.video = folder.getChildFile ("Gone.mov");
        const auto sameName = Video::saveMixInto (state, nullptr, ffmpeg, made["mov"], formats);
        check (stopped == "Stopped." && ! stoppedTarget.exists() && Video::saveMixInto (missing, nullptr, ffmpeg, target, formats).isNotEmpty()
                   && sameName.isNotEmpty() && pictureHash (ffmpeg, made["mov"]).isNotEmpty(),
               "session video: stopping writes nothing, and a missing video or writing over the video itself is refused");
    }

    //==========================================================================
    // Real-world diverse video matrix (macOS AVFoundation + ffmpeg): HEVC/H.265, Apple ProRes 422,
    // 1080p 23.976/29.97/60fps, 4K UHD, portrait 9:16 rotated phone video, silent picture-only,
    // 5.1 surround audio, unsupported-codec auto-preview fallback, scene change detection,
    // corrupt file handling, and live Cocoa DocumentWindow Video::Panel playback + EOF auto-pause.
   #if TORQ_MAC
    {
        torq::ComponentPeer::setDesktopGuiEnabledForTesting (true);

        struct RealCase
        {
            torq::String label, filename;
            torq::StringArray args;
            int expectW = 0, expectH = 0;
            int expectAudioCh = 2;
            bool expectPreview = false;
            bool expectOpenFail = false;
        };

        const std::vector<RealCase> cases = {
            { "1080p 23.976fps H.264 MP4", "cinema_1080p23976.mp4",
              { "-f", "lavfi", "-i", "testsrc2=size=1920x1080:rate=24000/1001:duration=1.5",
                "-f", "lavfi", "-i", "sine=frequency=440:sample_rate=48000:duration=1.5",
                "-ac", "2", "-pix_fmt", "yuv420p", "-c:v", "libx264", "-preset", "ultrafast", "-c:a", "aac" },
              1920, 1080, 2, false, false },

            { "1080p 29.97fps HEVC/H.265 MOV", "broadcast_1080p2997_hevc.mov",
              { "-f", "lavfi", "-i", "testsrc2=size=1920x1080:rate=30000/1001:duration=1.5",
                "-f", "lavfi", "-i", "sine=frequency=523:sample_rate=48000:duration=1.5",
                "-ac", "2", "-pix_fmt", "yuv420p", "-c:v", "libx265", "-preset", "ultrafast", "-tag:v", "hvc1", "-c:a", "aac" },
              1920, 1080, 2, false, false },

            { "1080p 24fps Apple ProRes 422 MOV", "post_1080p24_prores.mov",
              { "-f", "lavfi", "-i", "testsrc2=size=1920x1080:rate=24:duration=1.2",
                "-f", "lavfi", "-i", "sine=frequency=330:sample_rate=48000:duration=1.2",
                "-ac", "2", "-c:v", "prores_ks", "-profile:v", "2", "-pix_fmt", "yuv422p10le", "-c:a", "pcm_s24le" },
              1920, 1080, 2, false, false },

            { "4K UHD 30fps H.264 MP4", "uhd_4k30.mp4",
              { "-f", "lavfi", "-i", "testsrc2=size=3840x2160:rate=30:duration=1.2",
                "-f", "lavfi", "-i", "sine=frequency=660:sample_rate=48000:duration=1.2",
                "-ac", "2", "-pix_fmt", "yuv420p", "-c:v", "libx264", "-preset", "ultrafast", "-c:a", "aac" },
              3840, 2160, 2, false, false },

            { "1080p 60fps H.264 MP4", "game_1080p60.mp4",
              { "-f", "lavfi", "-i", "testsrc2=size=1920x1080:rate=60:duration=1.2",
                "-f", "lavfi", "-i", "sine=frequency=880:sample_rate=48000:duration=1.2",
                "-ac", "2", "-pix_fmt", "yuv420p", "-c:v", "libx264", "-preset", "ultrafast", "-c:a", "aac" },
              1920, 1080, 2, false, false },

            { "Portrait 9:16 Rotated Phone MOV (display_rotation=90)", "phone_rotated90.mov",
              { "-f", "lavfi", "-i", "testsrc2=size=1280x720:rate=30:duration=1.2",
                "-f", "lavfi", "-i", "sine=frequency=440:sample_rate=48000:duration=1.2",
                "-ac", "2", "-pix_fmt", "yuv420p", "-c:v", "libx264", "-preset", "ultrafast", "-c:a", "aac" },
              720, 1280, 2, false, false },

            { "Silent Picture-Only MP4 (no audio stream)", "silent_picture_only.mp4",
              { "-f", "lavfi", "-i", "testsrc2=size=1280x720:rate=24:duration=1.5",
                "-an", "-pix_fmt", "yuv420p", "-c:v", "libx264", "-preset", "ultrafast" },
              1280, 720, 0, false, false },

            { "5.1 Surround Audio MOV (6ch PCM)", "surround_51.mov",
              { "-f", "lavfi", "-i", "testsrc2=size=640x360:rate=24:duration=1.2",
                "-f", "lavfi", "-i", "sine=frequency=440:sample_rate=48000:duration=1.2",
                "-filter_complex", "[1:a]pan=5.1|FL=c0|FR=0.8*c0|FC=0.6*c0|LFE=0.4*c0|BL=0.5*c0|BR=0.3*c0[a]",
                "-map", "0:v", "-map", "[a]", "-pix_fmt", "yuv420p", "-c:v", "libx264", "-preset", "ultrafast", "-c:a", "pcm_s24le" },
              640, 360, 6, false, false },

            { "MKV HEVC + Opus (auto-preview fallback)", "exotic_hevc_opus.mkv",
              { "-f", "lavfi", "-i", "testsrc2=size=1280x720:rate=24:duration=1.2",
                "-f", "lavfi", "-i", "sine=frequency=440:sample_rate=48000:duration=1.2",
                "-ac", "2", "-pix_fmt", "yuv420p", "-c:v", "libx265", "-preset", "ultrafast", "-c:a", "libopus" },
              1280, 720, 2, true, false }
        };

        struct VideoHostWin final : torq::DocumentWindow
        {
            VideoHostWin() : DocumentWindow ("Video Probe", torq::Colour (0xff12141a), 0)
            {
                setUsingNativeTitleBar (true);
            }
        };

        Video::Panel livePanel;
        livePanel.setSize (640, 380);
        VideoHostWin liveWin;
        liveWin.setContentNonOwned (&livePanel, true);
        liveWin.setTopLeftPosition (-4000, -4000);
        liveWin.setVisible (true);
        torq::ComponentPeer::pumpNativeEventLoop (100);

        double liveAudio = 0.0;
        bool livePlaying = false;
        livePanel.readPlayhead = [&] { return std::optional<Video::Panel::Playhead> ({ liveAudio, livePlaying, false }); };

        for (const auto& c : cases)
        {
            const auto vfile = folder.getChildFile (c.filename);
            if (c.filename == "phone_rotated90.mov")
            {
                const auto rawRot = folder.getChildFile ("phone_rotated90_raw.mov");
                torq::StringArray cmd1 { ffmpeg.getFullPathName(), "-v", "error", "-y" };
                cmd1.addArray (c.args);
                cmd1.add (rawRot.getFullPathName());
                runTool (cmd1);
                runTool ({ ffmpeg.getFullPathName(), "-v", "error", "-y", "-display_rotation", "90",
                           "-i", rawRot.getFullPathName(), "-c", "copy", vfile.getFullPathName() });
                rawRot.deleteFile();
            }
            else
            {
                torq::StringArray cmd { ffmpeg.getFullPathName(), "-v", "error", "-y" };
                cmd.addArray (c.args);
                cmd.add (vfile.getFullPathName());
                runTool (cmd);
            }

            if (! vfile.existsAsFile())
            {
                check (false, "video real-world (" + c.label + "): ffmpeg generated fixture");
                continue;
            }

            // 1. Audio extraction check
            const auto loadedAudio = AudioFileIO::load (vfile, formats);
            bool audioOk = false;
            if (c.expectAudioCh == 0)
                audioOk = (loadedAudio.snapshot == nullptr); // picture-only has no audio stream
            else
                audioOk = (loadedAudio.snapshot != nullptr && loadedAudio.snapshot->getNumChannels() == c.expectAudioCh
                           && loadedAudio.snapshot->getNumFrames() > 24000);

            // 2. Live Video::Panel playback inside a real Cocoa DocumentWindow
            livePlaying = false;
            liveAudio = 0.4;
            livePanel.setFile (vfile);
            const auto deadline = torq::Time::getMillisecondCounterHiRes() + 30000.0;
            while (torq::Time::getMillisecondCounterHiRes() < deadline)
            {
                torq::ComponentPeer::pumpNativeEventLoop (30);
                livePanel.update();
                if (livePanel.isReady() || livePanel.getMessage().contains ("can't be shown"))
                    break;
            }

            auto* p = livePanel.getPlayer();
            if (livePanel.isReady() && p != nullptr)
            {
                const auto metaDeadline = torq::Time::getMillisecondCounterHiRes() + 5000.0;
                while (torq::Time::getMillisecondCounterHiRes() < metaDeadline)
                {
                    torq::ComponentPeer::pumpNativeEventLoop (25);
                    if (p->getVideoDuration() > 0.5 && ! p->getVideoNativeSize().isEmpty())
                        break;
                }
            }

            const auto nativeSz = p != nullptr ? p->getVideoNativeSize() : torq::Rectangle<int>();
            const double dur = p != nullptr ? p->getVideoDuration() : 0.0;
            const bool sizeOk = (nativeSz.getWidth() == c.expectW && nativeSz.getHeight() == c.expectH);
            const bool previewOk = (livePanel.isShowingPreview() == c.expectPreview);

            // Seek check
            liveAudio = 0.6;
            livePanel.update();
            const auto seekDeadline = torq::Time::getMillisecondCounterHiRes() + 4000.0;
            while (p != nullptr && torq::Time::getMillisecondCounterHiRes() < seekDeadline)
            {
                torq::ComponentPeer::pumpNativeEventLoop (25);
                if (std::abs (p->getPlayPosition() - 0.6) < 0.05)
                    break;
            }
            const double seekedPos = p != nullptr ? p->getPlayPosition() : -1.0;
            const bool seekOk = std::abs (seekedPos - 0.6) < 0.05;

            // Stream-copy replaceAudio (including onto silent video!)
            const auto outVideo = folder.getChildFile ("out_" + c.filename);
            const auto repErr = Ffmpeg::replaceAudio (ffmpeg, vfile, freshWav, outVideo);
            const bool hashOk = repErr.isEmpty() && outVideo.existsAsFile()
                                && pictureHash (ffmpeg, outVideo).isNotEmpty()
                                && pictureHash (ffmpeg, outVideo) == pictureHash (ffmpeg, vfile);

            check (audioOk && livePanel.isReady() && dur > 0.8 && sizeOk && previewOk && seekOk && hashOk,
                   "video real-world (" + c.label + "): audioCh=" + torq::String (loadedAudio.snapshot != nullptr ? loadedAudio.snapshot->getNumChannels() : 0)
                   + "/" + torq::String (c.expectAudioCh) + ", size=" + torq::String (nativeSz.getWidth()) + "x" + torq::String (nativeSz.getHeight())
                   + " (expect " + torq::String (c.expectW) + "x" + torq::String (c.expectH) + "), dur=" + torq::String (dur, 2)
                   + "s, preview=" + torq::String (livePanel.isShowingPreview() ? "yes" : "no")
                   + ", seek=" + torq::String (seekedPos, 3) + "s, replaceAudioMD5=" + torq::String (hashOk ? "ok" : "FAIL:" + repErr));
        }

        // Corrupt / truncated .mp4 file must fail gracefully without hanging or crashing
        {
            const auto corrupt = folder.getChildFile ("corrupt_garbage.mp4");
            corrupt.replaceWithData ("not a real mp4 file header 0000111122223333", 41);
            livePanel.setFile (corrupt);
            const auto deadline = torq::Time::getMillisecondCounterHiRes() + 10000.0;
            while (torq::Time::getMillisecondCounterHiRes() < deadline)
            {
                torq::ComponentPeer::pumpNativeEventLoop (30);
                livePanel.update();
                if (livePanel.getMessage().contains ("can't be shown"))
                    break;
            }
            check (! livePanel.isReady() && livePanel.getMessage().contains ("can't be shown"),
                   "video real-world (corrupt .mp4): fails cleanly with message (" + livePanel.getMessage().upToFirstOccurrenceOf ("\n", false, false) + ")");
        }

        // Scene change detection on hard color cuts at 1.0s and 2.0s
        {
            const auto cutsFile = folder.getChildFile ("scene_cuts.mp4");
            runTool ({ ffmpeg.getFullPathName(), "-v", "error", "-y",
                       "-f", "lavfi", "-i", "color=c=red:s=320x240:r=25:d=1",
                       "-f", "lavfi", "-i", "color=c=blue:s=320x240:r=25:d=1",
                       "-f", "lavfi", "-i", "color=c=green:s=320x240:r=25:d=1",
                       "-filter_complex", "[0:v][1:v][2:v]concat=n=3:v=1:a=0[v]",
                       "-map", "[v]", "-pix_fmt", "yuv420p", "-c:v", "libx264", "-preset", "ultrafast",
                       cutsFile.getFullPathName() });
            std::vector<double> scenes;
            const auto scErr = Ffmpeg::findSceneChanges (ffmpeg, cutsFile, 0.3, scenes, {});
            const bool cutsOk = scErr.isEmpty() && scenes.size() == 2
                                && std::abs (scenes[0] - 1.0) < 0.08 && std::abs (scenes[1] - 2.0) < 0.08;
            check (cutsOk,
                   "video real-world (scene detection): found " + torq::String ((int) scenes.size()) + " cuts"
                   + (scenes.size() >= 2 ? " at " + torq::String (scenes[0], 2) + "s, " + torq::String (scenes[1], 2) + "s" : torq::String()));
        }

        // End-of-video auto-pause check on VideoPlayerMac
        {
            const auto shortClip = folder.getChildFile ("short_eof.mp4");
            runTool ({ ffmpeg.getFullPathName(), "-v", "error", "-y",
                       "-f", "lavfi", "-i", "testsrc2=size=320x240:rate=30:duration=0.4",
                       "-f", "lavfi", "-i", "sine=frequency=440:sample_rate=48000:duration=0.4",
                       "-ac", "2", "-pix_fmt", "yuv420p", "-c:v", "libx264", "-preset", "ultrafast", "-c:a", "aac",
                       shortClip.getFullPathName() });
            livePanel.readPlayhead = nullptr;
            livePanel.setFile (shortClip);
            const auto readyDead = torq::Time::getMillisecondCounterHiRes() + 8000.0;
            while (torq::Time::getMillisecondCounterHiRes() < readyDead)
            {
                torq::ComponentPeer::pumpNativeEventLoop (25);
                livePanel.update();
                if (livePanel.isReady()) break;
            }
            auto* p = livePanel.getPlayer();
            bool eofStopped = false;
            if (p != nullptr)
            {
                p->setPlayPosition (0.0);
                p->play();
                const auto playDead = torq::Time::getMillisecondCounterHiRes() + 2500.0;
                while (torq::Time::getMillisecondCounterHiRes() < playDead)
                {
                    torq::ComponentPeer::pumpNativeEventLoop (40);
                    if (p->getPlayPosition() >= 0.35 && ! p->isPlaying())
                    {
                        eofStopped = true;
                        break;
                    }
                }
            }
            check (eofStopped,
                   "video real-world (EOF auto-pause): player reports isPlaying()=false once clip finishes"
                   + (p != nullptr ? " (pos=" + torq::String (p->getPlayPosition(), 3) + "s, isPlaying=" + torq::String (p->isPlaying() ? "true" : "false") + ")" : torq::String()));
        }

        // Frame-accurate mode on live AVPlayer: frame rate detection, host-clock synced play,
        // micro-rate locking, and coalesced rapid scrubbing.
        {
            const auto syncClip = folder.getChildFile ("sync_30fps.mp4");
            runTool ({ ffmpeg.getFullPathName(), "-v", "error", "-y",
                       "-f", "lavfi", "-i", "testsrc2=size=320x240:rate=30:duration=2.0",
                       "-f", "lavfi", "-i", "sine=frequency=440:sample_rate=48000:duration=2.0",
                       "-ac", "2", "-pix_fmt", "yuv420p", "-g", "15", "-c:v", "libx264", "-preset", "ultrafast", "-c:a", "aac",
                       syncClip.getFullPathName() });

            livePanel.setSyncOptions ({ true, 0.0 });
            livePanel.readPlayhead = nullptr;
            livePanel.setFile (syncClip);
            const auto readyDead = torq::Time::getMillisecondCounterHiRes() + 8000.0;
            while (torq::Time::getMillisecondCounterHiRes() < readyDead)
            {
                torq::ComponentPeer::pumpNativeEventLoop (25);
                livePanel.update();
                if (livePanel.isReady()) break;
            }

            auto* p = livePanel.getPlayer();
            const double fps = p != nullptr ? p->getVideoFrameRate() : 0.0;
            bool fpsOk = std::abs (fps - 30.0) < 0.5;

            // Drive live playback for 1.0 s starting at 0.25 s and measure drift over final 0.5 s.
            const double wallStart = torq::Time::getMillisecondCounterHiRes();
            livePanel.readPlayhead = [wallStart] () -> std::optional<Video::Panel::Playhead>
            {
                const double elapsed = (torq::Time::getMillisecondCounterHiRes() - wallStart) * 0.001;
                return Video::Panel::Playhead { 0.25 + elapsed, true, false };
            };

            double worstDrift = 0.0;
            while (true)
            {
                const double elapsed = (torq::Time::getMillisecondCounterHiRes() - wallStart) * 0.001;
                if (elapsed >= 1.0)
                    break;
                torq::ComponentPeer::pumpNativeEventLoop (16);
                livePanel.update();
                if (elapsed >= 0.45 && p != nullptr)
                {
                    const double nowTarget = 0.25 + (torq::Time::getMillisecondCounterHiRes() - wallStart) * 0.001;
                    worstDrift = torq::jmax (worstDrift, std::abs (p->getPlayPosition() - nowTarget));
                }
            }

            // Coalesced rapid scrub while stopped: spam 15 positions and confirm final frame lands accurately.
            livePanel.readPlayhead = nullptr;
            if (p != nullptr)
            {
                p->stop();
                for (int i = 0; i < 15; ++i)
                    p->setPlayPosition (0.1 + 0.08 * i); // final = 1.22 s
                const auto scrubDead = torq::Time::getMillisecondCounterHiRes() + 3000.0;
                while (torq::Time::getMillisecondCounterHiRes() < scrubDead)
                {
                    torq::ComponentPeer::pumpNativeEventLoop (20);
                    if (std::abs (p->getPlayPosition() - 1.22) < 0.04)
                        break;
                }
            }
            const double scrubPos = p != nullptr ? p->getPlayPosition() : -1.0;
            const bool scrubOk = std::abs (scrubPos - 1.22) < 0.04;
            const bool syncOk = livePanel.isReady() && fpsOk && worstDrift < 0.035 && scrubOk;

            check (syncOk,
                   "video real-world (frame-accurate AVPlayer): fps=" + torq::String (fps, 2)
                   + ", maxDrift=" + torq::String (worstDrift * 1000.0, 1) + " ms, coalescedScrub="
                   + torq::String (scrubPos, 3) + "s (target 1.220s)");

            livePanel.setSyncOptions ({ false, 0.0 });
        }

        livePanel.setFile ({});
        liveWin.clearContentComponent();
        liveWin.setVisible (false);
        torq::ComponentPeer::pumpNativeEventLoop (60);
        torq::ComponentPeer::setDesktopGuiEnabledForTesting (false);
    }
   #endif

    Video::setPreviewFolder ({});
    folder.deleteRecursively();
}
