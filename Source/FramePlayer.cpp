#include "FramePlayer.h"
#include "Ffmpeg.h"

namespace
{
    double now()   { return torq::Time::getMillisecondCounterHiRes(); }

    /** Reads exactly size bytes, or fewer at the end of the stream. */
    int readFully (torq::ChildProcess& process, void* dest, int size)
    {
        auto* bytes = static_cast<char*> (dest);
        int got = 0;

        while (got < size)
        {
            const auto n = process.readProcessOutput (bytes + got, size - got);

            if (n <= 0)
                break;

            got += n;
        }

        return got;
    }
}

FramePlayer::FramePlayer (bool) : torq::Thread ("Video frames")
{
    setOpaque (true);
}

FramePlayer::~FramePlayer()
{
    closeVideo();
}

torq::Result FramePlayer::load (const torq::File& f)
{
    closeVideo();
    ffmpeg = Ffmpeg::find();

    if (ffmpeg == torq::File())
        return torq::Result::fail ("showing it needs ffmpeg, which isn't installed");

    const auto picture = Ffmpeg::probePicture (ffmpeg, f);

    if (picture.width <= 0 || picture.height <= 0 || picture.duration <= 0.0)
        return torq::Result::fail ("ffmpeg found no picture in it");

    file = f;
    nativeWidth = picture.width;
    nativeHeight = picture.height;
    duration = picture.duration;
    frameRate = picture.frameRate > 0.0 && picture.frameRate <= 240.0 ? picture.frameRate : 25.0;

    // Decoded at most 1280 wide, in even sizes (as ffmpeg's scaler wants for most picture formats).
    const auto scale = torq::jmin (1.0, 1280.0 / nativeWidth);
    width = torq::jmax (2, (int) std::lround (nativeWidth * scale / 2.0) * 2);
    height = torq::jmax (2, (int) std::lround (nativeHeight * scale / 2.0) * 2);

    playing = false;
    {
        const std::scoped_lock lock (clockLock);
        clockPosition = 0.0;
        clockStart = -1.0;
    }
    requestedPosition = 0.0;
    ++request;
    open = true;
    startThread();
    wake.signal();
    return torq::Result::ok();
}

void FramePlayer::closeVideo()
{
    signalThreadShouldExit();
    wake.signal();
    stopThread (5000);
    cancelPendingUpdate();
    open = false;
    playing = false;

    const std::scoped_lock lock (frameLock);
    frame = {};
    shown = {};
    error.clear();
}

void FramePlayer::play()
{
    if (! open || playing)
        return;

    double pos = 0.0;
    {
        const std::scoped_lock lock (clockLock);
        pos = clockPosition;
        clockStart = -1.0;
    }

    requestedPosition = pos;
    playing = true;
    ++request;
    wake.signal();
}

void FramePlayer::stop()
{
    if (! playing)
        return;

    const auto pos = getPlayPosition();
    {
        const std::scoped_lock lock (clockLock);
        clockPosition = pos;
        clockStart = -1.0;
    }

    playing = false;
    requestedPosition = pos;
    ++request;
    wake.signal();
}

void FramePlayer::playSyncedAt (double seconds)
{
    if (! open)
        return;

    seconds = torq::jlimit (0.0, duration, seconds);
    {
        const std::scoped_lock lock (clockLock);
        clockPosition = seconds;
        clockStart = -1.0;
    }

    requestedPosition = seconds;
    playing = true;
    ++request;
    wake.signal();
}

void FramePlayer::setExternalClock (std::function<std::optional<double>()> clockFn)
{
    const std::scoped_lock lock (clockFnLock);
    externalClock = std::move (clockFn);
}

void FramePlayer::setPlayPosition (double seconds)
{
    if (! open)
        return;

    seconds = torq::jlimit (0.0, duration, seconds);
    {
        const std::scoped_lock lock (clockLock);
        clockPosition = seconds;
        clockStart = -1.0;   // playing, the clock starts again with the first frame from here
    }

    requestedPosition = seconds;
    ++request;
    wake.signal();
}

double FramePlayer::getPlayPosition() const
{
    double pos = 0.0;
    double start = -1.0;
    {
        const std::scoped_lock lock (clockLock);
        pos = clockPosition;
        start = clockStart;
    }

    if (! playing || start < 0.0)
        return pos;

    return torq::jmin (duration, pos + (now() - start) / 1000.0 * playbackRate.load());
}

torq::StringArray FramePlayer::command (double from, bool oneFrame) const
{
    torq::StringArray args { ffmpeg.getFullPathName(), "-hide_banner", "-nostdin", "-loglevel", "error",
                             "-ss", torq::String (from, frameAccurate.load() ? 6 : 3), "-i", file.getFullPathName(), "-map", "0:v:0", "-an", "-sn", "-dn" };

    auto filter = "scale=" + torq::String (width) + ":" + torq::String (height);

    if (oneFrame)
        args.addArray ({ "-frames:v", "1" });
    else
        filter << ",fps=" << torq::String (frameRate, 6);   // a frame every 1/frameRate seconds, whatever the file's timing

    args.addArray ({ "-vf", filter, "-pix_fmt", "rgba", "-f", "rawvideo", "pipe:1" });
    return args;
}

void FramePlayer::decode (double from, bool oneFrame)
{
    const auto asked = request.load();
    const auto changed = [this, asked] { return threadShouldExit() || request.load() != asked; };
    const auto frameBytes = width * height * 4;
    torq::HeapBlock<char> buffer ((size_t) frameBytes);

    // One frame past the last has nothing there: the last second's frames are read and the last kept.
    for (auto attempt = 0; attempt < 2; ++attempt)
    {
        torq::ChildProcess process;

        if (! process.start (command (from, oneFrame && attempt == 0), torq::ChildProcess::wantStdOut))
        {
            const std::scoped_lock lock (frameLock);
            error = "ffmpeg could not be started";
            triggerAsyncUpdate();
            return;
        }

        int frames = 0;
        double localClockStart = -1.0;
        torq::Image last;

        while (! changed())
        {
            if (readFully (process, buffer, frameBytes) < frameBytes)
                break;

            if (oneFrame)
            {
                torq::Image image (torq::Image::ARGB, width, height, false);
                {
                    const torq::Image::BitmapData data (image, torq::Image::BitmapData::writeOnly);

                    for (int y = 0; y < height; ++y)
                        std::memcpy (data.getLinePointer (y), buffer + (size_t) y * (size_t) width * 4, (size_t) width * 4);
                }

                last = image;
                ++frames;
                continue;
            }

            // Playing: in frame-accurate mode with an external audio clock, pace presentation directly
            // to the audio clock (waiting if ahead, dropping stale decoded frames before image copy if behind).
            std::function<std::optional<double>()> extClock;
            if (frameAccurate.load())
            {
                const std::scoped_lock lock (clockFnLock);
                extClock = externalClock;
            }

            if (extClock != nullptr)
            {
                const double frameTime = from + (double) frames / frameRate;
                const double staleLimit = torq::jmin (0.010, 0.5 / frameRate);
                bool dropStale = false;

                while (! changed())
                {
                    const auto audioOpt = extClock();
                    if (! audioOpt.has_value())
                    {
                        wake.wait (4);
                        continue;
                    }

                    const double delta = frameTime - *audioOpt;
                    if (delta > 0.002)
                    {
                        wake.wait (torq::jlimit (1, 16, (int) std::floor (delta * 1000.0)));
                        continue;
                    }

                    if (-delta > staleLimit)
                        dropStale = true;
                    break;
                }

                if (changed())
                    break;

                if (dropStale)
                {
                    ++frames;
                    continue;
                }

                {
                    const std::scoped_lock lock (clockLock);
                    clockPosition = torq::jmin (duration, frameTime);
                    clockStart = now();
                }
            }
            else if (frames == 0)
            {
                localClockStart = now();
                const std::scoped_lock lock (clockLock);
                clockPosition = from;
                clockStart = localClockStart;
            }
            else
            {
                const auto rate = torq::jlimit (0.5, 2.0, playbackRate.load());
                const auto due = localClockStart + frames * 1000.0 / (frameRate * rate);

                while (! changed() && now() < due)
                    wake.wait (torq::jmax (1, (int) (due - now())));

                if (changed())
                    break;
            }

            torq::Image image (torq::Image::ARGB, width, height, false);
            {
                const torq::Image::BitmapData data (image, torq::Image::BitmapData::writeOnly);

                for (int y = 0; y < height; ++y)
                    std::memcpy (data.getLinePointer (y), buffer + (size_t) y * (size_t) width * 4, (size_t) width * 4);
            }

            {
                const std::scoped_lock lock (frameLock);
                frame = image;
            }

            triggerAsyncUpdate();
            ++frames;
        }

        process.kill();

        if (changed())
            return;

        if (oneFrame)
        {
            if (last.isValid())
            {
                {
                    const std::scoped_lock lock (frameLock);
                    frame = last;
                }

                triggerAsyncUpdate();
                return;
            }

            from = torq::jmax (0.0, duration - 1.0);   // nothing at `from`: the end's frames instead
            continue;
        }

        // Played to the end: it stops on its last frame, as the other systems' players do.
        if (! changed())
        {
            {
                const std::scoped_lock lock (clockLock);
                clockPosition = frames > 0 ? torq::jmin (duration, from + frames / frameRate) : from;
                clockStart = -1.0;
            }
            playing = false;
        }

        return;
    }
}

void FramePlayer::run()
{
    auto done = -1;

    while (! threadShouldExit())
    {
        const auto asked = request.load();

        if (asked == done)
        {
            wake.wait (200);
            continue;
        }

        done = asked;
        decode (requestedPosition.load(), ! playing.load());
    }
}

void FramePlayer::handleAsyncUpdate()
{
    torq::String failure;
    {
        const std::scoped_lock lock (frameLock);

        if (frame.isValid())
            shown = std::exchange (frame, {});

        failure = std::exchange (error, {});
    }

    if (failure.isNotEmpty() && onErrorOccurred != nullptr)
        onErrorOccurred (failure);

    repaint();
}

void FramePlayer::paint (torq::Graphics& g)
{
    g.fillAll (torq::Colours::black);

    if (shown.isValid())
    {
        // The picture's own shape (the decoded size can round it), fitted in the middle.
        const auto area = torq::Rectangle<float> (0.0f, 0.0f, (float) nativeWidth, (float) nativeHeight)
                              .transformedBy (torq::RectanglePlacement (torq::RectanglePlacement::centred)
                                                  .getTransformToFit ({ 0.0f, 0.0f, (float) nativeWidth, (float) nativeHeight },
                                                                      getLocalBounds().toFloat()));
        g.setImageResamplingQuality (torq::Graphics::mediumResamplingQuality);
        g.drawImage (shown, area);
    }
}
