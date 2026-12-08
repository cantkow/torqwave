#pragma once

#include <torq/TorqHeader.h>
#include "SessionMixer.h"

#if TORQ_APPLE
 #include <tq/VideoPlayer.h>
#else
 #include "FramePlayer.h"
#endif

/** Video beside the audio: a file opened from a video (or given one with Attach Video) shows its
    picture in the Video panel, following the editor's playhead, and its edited sound can be put back
    into a copy of the video (Ffmpeg::replaceAudio). The audio's time 0 is the video's time 0.

    A multitrack session can have a video too, starting at a time in the session of its own: the
    panel follows the session's playhead, and the mix from that time can be put into a copy. */
namespace Video
{
   #if TORQ_APPLE
    /** Hosts TorqCore's AVFoundation VideoPlayer inside a native NSViewComponent (zero juce_video). */
    class MacVideoView final : public torq::Component
    {
    public:
        explicit MacVideoView (bool = false)
        {
            host.setView (backend.nativeViewHandle());
            addAndMakeVisible (host);
            backend.onError = [this] (const std::string& msg)
            {
                if (onErrorOccurred != nullptr)
                    onErrorOccurred (torq::String::fromUTF8 (msg.c_str()));
            };
        }

        ~MacVideoView() override
        {
            backend.close();
            host.setView (nullptr);
        }

        torq::Result load (const torq::File& f)
        {
            const auto err = backend.loadFile (f.getFullPathName().toStdString());
            return err.empty() ? torq::Result::ok() : torq::Result::fail (torq::String::fromUTF8 (err.c_str()));
        }

        void closeVideo()                              { backend.close(); }
        bool isVideoOpen() const noexcept              { return backend.isOpen(); }
        double getVideoDuration() const noexcept       { return backend.durationSeconds(); }
        double getVideoFrameRate() const noexcept      { return backend.frameRate(); }
        torq::Rectangle<int> getVideoNativeSize() const { return { backend.nativeWidth(), backend.nativeHeight() }; }
        void play()                                    { backend.play(); }
        void stop()                                    { backend.stop(); }
        bool isPlaying() const noexcept                { return backend.isPlaying(); }
        void setFrameAccurateMode (bool on) noexcept   { backend.setFrameAccurateMode (on); }
        void playSyncedAt (double seconds)             { backend.playSyncedAt (seconds); }
        void setPlaybackRate (float rate)              { backend.setPlaybackRate (rate); }
        void setExternalClock (std::function<std::optional<double>()>) {}
        void setPlayPosition (double seconds)          { backend.setPositionSeconds (seconds); }
        double getPlayPosition() const noexcept        { return backend.positionSeconds(); }
        void setAudioVolume (float v) noexcept         { backend.setVolume (v); }
        float getAudioVolume() const noexcept          { return backend.volume(); }

        void resized() override                        { host.setBounds (getLocalBounds()); }

        std::function<void (const torq::String&)> onErrorOccurred;

    private:
        tq::VideoPlayer backend;
        torq::NSViewComponent host;
    };

    using Player = MacVideoView;
   #else
    using Player = FramePlayer;
   #endif

    /** The video types opened (their sound, through ffmpeg) and shown: MP4, M4V, MOV, MKV, WebM, AVI. */
    const torq::StringArray& extensions();
    bool isVideoFile (const torq::File&);

    /** Videos whose picture the system can't show (MKV, WebM on macOS): the panel shows a preview made
        by ffmpeg. None on Linux, where ffmpeg decodes the picture itself. */
    bool needsPreview (const torq::File&);

    /** Where previews are kept, unless set (for tests): ~/Library/Caches/Torqwave/Video Previews on macOS,
        Torqwave/Video Previews in the local application data folder on Windows, and
        $XDG_CACHE_HOME (~/.cache)/Torqwave/Video Previews on Linux. */
    torq::File previewFolder();
    void setPreviewFolder (const torq::File&);

    /** A video's preview there, named for the video's path, size and time it was changed (so a changed
        video gets a new one). */
    torq::File previewFile (const torq::File& video);

    /** While both play in standard mode, how far off the picture may be before it is put right, in seconds. */
    constexpr double driftAllowed = 0.04;

    /** Frame-accurate sync tuning (enabled by default; toggleable in Settings > Playback).
        Uses host-clock anchored playback (AVPlayer setRate:1.0 time:target atHostTime:hostNow)
        at constant 1.0x speed so CoreMedia never stalls from repeated rate changes, re-anchoring
        cleanly if drift ever exceeds half a frame (12 ms) or on loop wraps / transport jumps. */
    constexpr double frameAccurateTolerance = 0.012;      // 12 ms sustained lock band (~0.3 frame at 24 fps)
    constexpr double frameAccurateHardThreshold = 0.030; // 30 ms immediate re-anchor threshold
    constexpr double frameAccurateSettleWindow = 0.500;  // 500 ms max wait for cold keyframe/ffmpeg startup

    /** User-configurable video playback sync options (Settings > Playback). */
    struct SyncOptions
    {
        bool frameAccurate = true;    // enabled by default; toggleable in Settings > Playback
        double offsetMs = 0.0;        // -250..+250 ms (+ shifts picture earlier during playback)

        bool operator== (const SyncOptions& o) const noexcept
        {
            return frameAccurate == o.frameAccurate && torq::exactlyEqual (offsetMs, o.offsetMs);
        }
        bool operator!= (const SyncOptions& o) const noexcept { return ! (*this == o); }
    };

    /** What the picture does next. */
    struct Follow
    {
        bool seek = false;
        double to = 0.0;
        bool play = false, stop = false;
        bool playSynced = false;     // frame-accurate: host-clock anchored start/jump to `to`
        bool setRate = false;        // frame-accurate: smooth micro-rate pull
        float rate = 1.0f;
    };

    /** Keeps the picture with the sound. Stopped, the picture shows the frame at the sound's place
        each time that changes. Playing in standard mode, it plays at normal speed and re-seeks if
        drift passes driftAllowed (40 ms), learning startup `lead`. In opt-in frame-accurate mode,
        starts/jumps anchor to the host clock via playSynced and small drift (3..80 ms) is pulled
        smoothly with micro-rate adjustments without seek stutters. */
    class Follower
    {
    public:
        Follow next (double audio, bool audioPlaying, double picture, bool picturePlaying, double duration);

        void setFrameAccurate (bool enabled) noexcept
        {
            if (frameAccurate == enabled)
                return;
            frameAccurate = enabled;
            restart();
        }
        bool isFrameAccurate() const noexcept     { return frameAccurate; }

        /** How far ahead a seek while playing aims (seconds, standard mode). */
        double getLead() const noexcept           { return lead; }
        double getLastDrift() const noexcept      { return lastDrift; }

        /** A new video: everything forgotten but the lead and mode. */
        void restart()                            { lastAudio = -1.0; seekedTo = -1.0; settling = false; lastDrift = 0.0; driftTicks = 0; }

    private:
        bool frameAccurate = true;
        double lead = 0.0, lastAudio = -1.0, seekedTo = -1.0, settleStart = 0.0, lastDrift = 0.0;
        int driftTicks = 0;
        bool settling = false;
    };

    /** Where in a session's video the session's time is: its time less the video's start, or
        blank (the first frame, shown black) before the video starts. */
    struct SessionPicture
    {
        double picture = 0.0;
        bool blank = false;
    };

    SessionPicture sessionPicture (double sessionSeconds, double videoStart);

    /** The session frames a video's length covers from its start: the sound put into it. */
    torq::Range<torq::int64> sessionRange (double videoStart, double videoSeconds, double sampleRate);

    /** Writes target: a copy of the session's video with the session's mix in place of its sound,
        from the video's start for the video's length, so its picture streams are copied as they
        are (Ffmpeg::replaceAudio). inserts: the tracks' effects, or null for none. progress gets
        0..1 and returns false to stop (then "Stopped."). Returns an error message, or empty. */
    torq::String saveMixInto (const SessionState&, SessionMixer::Inserts* inserts, const torq::File& ffmpeg, const torq::File& target,
                              torq::AudioFormatManager&, const std::function<bool (float)>& progress = {});

    /** The Video panel: the picture, kept in step with the playhead each 30th of a second, without
        its own sound. */
    class Panel final : public torq::Component,
                        private torq::Timer
    {
    public:
        Panel();
        ~Panel() override;

        /** Where in the video the playhead is (the sound's place through its PictureMap), whether it
            plays, and whether the sound there has no picture (shown black). */
        struct Playhead
        {
            double picture = 0.0;
            bool playing = false, blank = false;
        };

        /** The playhead now (the editor's, or the session's while it is shown); nothing while the picture shouldn't follow. */
        std::function<std::optional<Playhead>()> readPlayhead;

        /** Whether the panel is black because the sound there has no picture. */
        bool isBlank() const noexcept                  { return blank; }

        /** The video to show, asked as it follows (nothing: none). */
        std::function<torq::File()> readVideo;

        /** Shows this video (nothing: none). The same file again leaves it as it is. */
        void setFile (const torq::File&);
        torq::File getFile() const                     { return file; }

        /** The picture's player, while a video is open (for tests). */
        Player* getPlayer() const                      { return player.get(); }

        /** Whether the video is ready to show (macOS has read it), and follows the playhead. */
        bool isReady() const;

        /** Whether the picture shown is a preview made by ffmpeg, not the video itself. */
        bool isShowingPreview() const noexcept         { return usingPreview; }

        /** What the panel says instead of a picture, or empty when it shows one. */
        torq::String getMessage() const                { return message; }

        /** Opt-in frame-accurate sync and display-latency offset (Settings > Playback). */
        void setSyncOptions (SyncOptions);
        SyncOptions getSyncOptions() const noexcept    { return syncOptions; }

        /** Follows the playhead once, as the timer does. */
        void update();

        void paint (torq::Graphics&) override;
        void resized() override;

    private:
        void timerCallback() override                  { update(); }
        void failed (const torq::String& why);
        void load (const torq::File& played);
        void startPreview();
        void previewMade (const torq::File& video, const torq::File& preview, const torq::String& error);
        void refreshCaption();

        struct AtomicClock
        {
            std::atomic<double> audioSec { 0.0 };
            std::atomic<double> stampMs { -1.0 };
            std::atomic<bool> playing { false };
        };

        class PreviewMaker;
        std::unique_ptr<PreviewMaker> maker;
        std::shared_ptr<AtomicClock> liveClock;
        SyncOptions syncOptions;
        bool usingPreview = false, blank = false;

        torq::File file;
        torq::File waitingForWindow;   // Windows: loaded once the panel is on the screen (DirectShow draws in a window of its own)
        std::unique_ptr<Player> player;
        torq::String message, caption;
        Follower follower;
        int ticksWaiting = 0;

        TORQ_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Panel)
    };
}
