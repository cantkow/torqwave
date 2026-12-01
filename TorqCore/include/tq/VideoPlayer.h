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

        void play();
        void stop();
        [[nodiscard]] bool isPlaying() const noexcept;

        void setPositionSeconds (double seconds);
        [[nodiscard]] double positionSeconds() const noexcept;

        void setVolume (float v) noexcept;
        [[nodiscard]] float volume() const noexcept;

        std::function<void (const std::string&)> onError;

    private:
        struct Impl;
        std::unique_ptr<Impl> impl;
    };
}
