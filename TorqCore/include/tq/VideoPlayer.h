#pragma once

#include <functional>
#include <memory>
#include <string>
#include <string_view>

namespace tq
{
    /** Clean-room OS-native video player backend (AVFoundation / AVPlayerLayer on macOS).
        Zero JUCE dependencies; returns an opaque native view handle (NSView* on macOS)
        so any host windowing layer can embed it. */
    class VideoPlayer
    {
    public:
        VideoPlayer();
        ~VideoPlayer();

        VideoPlayer (const VideoPlayer&) = delete;
        VideoPlayer& operator= (const VideoPlayer&) = delete;

        /** Opaque platform view handle (NSView* on macOS, nullptr if unsupported). */
        [[nodiscard]] void* nativeViewHandle() const noexcept;

        /** Loads a local media file. Returns empty string on success, or an error message. */
        std::string loadFile (std::string_view filePath);
        void close();

        [[nodiscard]] bool isOpen() const noexcept;
        [[nodiscard]] double durationSeconds() const noexcept;
        [[nodiscard]] int nativeWidth() const noexcept;
        [[nodiscard]] int nativeHeight() const noexcept;
        [[nodiscard]] double frameRate() const noexcept;

        void play();
        void stop();
        [[nodiscard]] bool isPlaying() const noexcept;

        /** Enables frame-accurate sync features: disables AVPlayer stall waiting, mutes
            AVPlayer's own audio pipeline when volume is 0, and coalesces exact seeks. */
        void setFrameAccurateMode (bool enabled) noexcept;
        [[nodiscard]] bool isFrameAccurateMode() const noexcept;

        /** Anchors playback to the host clock at the requested media time (AVPlayer
            setRate:1.0 time:target atHostTime:hostNow) to eliminate startup seek lag. */
        void playSyncedAt (double seconds);

        /** Smoothly adjusts playback rate (e.g. 0.94..1.06) for glitch-free drift locking. */
        void setPlaybackRate (float rate);
        [[nodiscard]] float playbackRate() const noexcept;

        void setPositionSeconds (double seconds);
        [[nodiscard]] double positionSeconds() const noexcept;

        void setVolume (float v) noexcept;
        [[nodiscard]] float volume() const noexcept;
        void setMuted (bool muted) noexcept;

        std::function<void (const std::string&)> onError;

    private:
        struct Impl;
        std::unique_ptr<Impl> impl;
    };
}
