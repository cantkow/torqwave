#include "Video.h"
#include "Platform.h"
#include "Theme.h"
#include "Ffmpeg.h"
#include "OfflineRender.h"
#include "AudioFileIO.h"
#include "AudioEdits.h"

namespace Video
{
const torq::StringArray& extensions()
{
    static const torq::StringArray list { "mp4", "m4v", "mov", "mkv", "webm", "avi" };
    return list;
}

bool isVideoFile (const torq::File& f)
{
    return extensions().contains (f.getFileExtension().substring (1).toLowerCase());
}

SessionPicture sessionPicture (double sessionSeconds, double videoStart)
{
    const auto at = sessionSeconds - videoStart;
    return at < 0.0 ? SessionPicture { 0.0, true } : SessionPicture { at, false };
}

torq::Range<torq::int64> sessionRange (double videoStart, double videoSeconds, double sampleRate)
{
    const auto start = (torq::int64) std::llround (torq::jmax (0.0, videoStart) * sampleRate);
    return { start, start + (torq::int64) std::llround (torq::jmax (0.0, videoSeconds) * sampleRate) };
}

torq::String saveMixInto (const SessionState& state, SessionMixer::Inserts* inserts, const torq::File& ffmpeg, const torq::File& target,
                          torq::AudioFormatManager& formats, const std::function<bool (float)>& progress)
{
    const auto keepGoing = [&progress] (float p) { return progress == nullptr || progress (p); };

    if (! state.video.existsAsFile())
        return "The session's video " + state.video.getFullPathName() + " was not found.";

    if (target == state.video)
        return "The new video needs a name of its own: the original is read while it is written.";

    const auto picture = Ffmpeg::probePicture (ffmpeg, state.video);

    if (picture.duration <= 0.0)
        return "The length of " + state.video.getFileName() + " could not be read.";

    torq::AudioBuffer<float> mix;

    if (! OfflineRender::mixSession (state, sessionRange (state.videoStart, picture.duration, state.sampleRate), mix, inserts,
                                     [&keepGoing] (float p) { return keepGoing (p * 0.6f); }))
        return "Stopped.";

    torq::TemporaryFile wav (".wav");

    if (auto error = AudioFileIO::save (*AudioEdits::fromBuffer (std::move (mix)), state.sampleRate, wav.getFile(), 32, formats); error.isNotEmpty())
        return error;

    if (! keepGoing (0.6f))
        return "Stopped.";

    return Ffmpeg::replaceAudio (ffmpeg, state.video, wav.getFile(), target, [&keepGoing] { return keepGoing (0.6f); });
}

bool needsPreview (const torq::File& f)
{
   #if TORQ_MAC
    return f.hasFileExtension ("mkv;webm");
   #else
    torq::ignoreUnused (f);
    return false;   // FramePlayer decodes every type with ffmpeg
   #endif
}

namespace
{
    torq::File& previewFolderSetting()
    {
        static torq::File folder;
        return folder;
    }
}

torq::File previewFolder()
{
    if (previewFolderSetting() != torq::File())
        return previewFolderSetting();

   #if TORQ_WINDOWS
    // The local application data folder: a cache, not roamed with the user's settings.
    if (const auto local = torq::SystemStats::getEnvironmentVariable ("LOCALAPPDATA", {}); torq::File::isAbsolutePath (local))
        return torq::File (local).getChildFile ("Torqwave/Video Previews");

    return torq::File::getSpecialLocation (torq::File::userApplicationDataDirectory).getChildFile ("Torqwave/Video Previews");
   #elif TORQ_LINUX
    // The XDG cache folder.
    if (const auto cache = torq::SystemStats::getEnvironmentVariable ("XDG_CACHE_HOME", {}); torq::File::isAbsolutePath (cache))
        return torq::File (cache).getChildFile ("Torqwave/Video Previews");

    return torq::File::getSpecialLocation (torq::File::userHomeDirectory).getChildFile (".cache/Torqwave/Video Previews");
   #else
    return torq::File::getSpecialLocation (torq::File::userHomeDirectory).getChildFile ("Library/Caches/Torqwave/Video Previews");
   #endif
}

void setPreviewFolder (const torq::File& folder)
{
    previewFolderSetting() = folder;
}

torq::File previewFile (const torq::File& video)
{
    const auto key = video.getFullPathName() + "|" + torq::String (video.getSize()) + "|" + torq::String (video.getLastModificationTime().toMilliseconds());
    return previewFolder().getChildFile (video.getFileNameWithoutExtension() + " " + torq::String::toHexString (key.hashCode64())
                                         + Ffmpeg::previewExtension());
}

Follow Follower::next (double audio, bool audioPlaying, double picture, bool picturePlaying, double duration)
{
    const auto end = torq::jmax (0.0, duration);
    const auto target = torq::jlimit (0.0, end, audio);
    const auto prevAudio = lastAudio;
    const auto changed = ! torq::exactlyEqual (audio, lastAudio);
    lastAudio = audio;
    Follow f;

    if (frameAccurate)
    {
        if (audioPlaying && audio < end)
        {
            const auto startSynced = [&]
            {
                seekedTo = target;
                settling = true;
                settleStart = audio;
                lastDrift = 0.0;
                driftTicks = 0;
                Follow syncFollow;
                syncFollow.playSynced = true;
                syncFollow.to = target;
                return syncFollow;
            };

            const bool audioJumped = prevAudio >= 0.0 && (audio < prevAudio - 0.005 || audio - prevAudio > 0.25);
            if (! picturePlaying || audioJumped)
                return startSynced();

            if (settling)
            {
                // Wait until the decoder leaves its old pre-seek position and starts moving from
                // near seekedTo (or until the settle window expires).
                const bool landed = picture >= seekedTo - 0.05 && picture <= target + 0.15
                                 && std::abs (picture - seekedTo) > 0.001;
                if (landed || (audio - settleStart) >= frameAccurateSettleWindow)
                    settling = false;
                else
                    return f;
            }

            const auto drift = picture - target;
            lastDrift = drift;

            if (std::abs (drift) > frameAccurateHardThreshold)
                return startSynced();

            if (std::abs (drift) > frameAccurateTolerance)
            {
                if (++driftTicks >= 3)
                    return startSynced();
            }
            else
            {
                driftTicks = 0;
            }

            return f;
        }

        settling = false;
        lastDrift = 0.0;
        driftTicks = 0;
        f.stop = picturePlaying;

        if (changed || f.stop)
        {
            f.seek = true;
            f.to = target;
        }

        return f;
    }

    if (audioPlaying && audio < end)
    {
        const auto aim = [&]
        {
            seekedTo = torq::jmin (end, target + lead);
            settling = true;
            settleStart = audio;
            return seekedTo;
        };

        if (! picturePlaying)
            return { true, aim(), true, false };

        // Just told where to go: judged once it moves on from there (a seek takes a moment, so it
        // may still be where it was). If it doesn't within half a second, told again.
        if (settling)
        {
            const auto moved = picture > seekedTo + 0.001 && picture < seekedTo + 0.5;

            if (! moved)
                return audio - settleStart < 0.5 ? f : Follow { true, aim(), false, false };
        }

        settling = false;
        const auto drift = picture - target;
        lastDrift = drift;

        if (std::abs (drift) > driftAllowed)
        {
            lead = torq::jlimit (0.0, 0.5, lead - drift);
            return { true, aim(), false, false };
        }

        return f;
    }

    settling = false;
    lastDrift = 0.0;
    f.stop = picturePlaying;

    if (changed || f.stop)
    {
        f.seek = true;
        f.to = target;
    }

    return f;
}

//==============================================================================
/** Makes a video's preview with ffmpeg on a thread of its own, then hands it to the panel. */
class Panel::PreviewMaker final : public torq::Thread
{
public:
    PreviewMaker (Panel& p, torq::File ff, torq::File v, torq::File t)
        : torq::Thread ("Video preview"), panel (&p), ffmpeg (std::move (ff)), video (std::move (v)), target (std::move (t))
    {
        startThread();
    }

    ~PreviewMaker() override   { stopThread (10000); }

    void run() override
    {
        const auto error = Ffmpeg::makePreview (ffmpeg, video, target, [this] { return ! threadShouldExit(); });

        if (! threadShouldExit())
            torq::MessageManager::callAsync ([safe = panel, v = video, t = target, error]
            {
                if (safe != nullptr)
                    safe->previewMade (v, t, error);
            });
    }

private:
    torq::Component::SafePointer<Panel> panel;
    torq::File ffmpeg, video, target;
};

//==============================================================================
Panel::Panel()
    : liveClock (std::make_shared<AtomicClock>())
{
    message = "No video. Open a video file, or attach one to this file with File > Attach Video...";
    follower.setFrameAccurate (syncOptions.frameAccurate);
    startTimerHz (syncOptions.frameAccurate ? 60 : 30);
}

Panel::~Panel()
{
    stopTimer();
    if (liveClock != nullptr)
        liveClock->playing.store (false, std::memory_order_release);
    maker.reset();
}

void Panel::setSyncOptions (SyncOptions opts)
{
    opts.offsetMs = torq::jlimit (-250.0, 250.0, opts.offsetMs);
    if (syncOptions == opts)
        return;

    const bool modeChanged = syncOptions.frameAccurate != opts.frameAccurate;
    syncOptions = opts;

    if (modeChanged)
    {
        follower.setFrameAccurate (syncOptions.frameAccurate);
        startTimerHz (syncOptions.frameAccurate ? 60 : 30);
        if (player != nullptr)
            player->setFrameAccurateMode (syncOptions.frameAccurate);
    }

    if (isReady())
        refreshCaption();
}

void Panel::refreshCaption()
{
    if (player == nullptr || ! isReady())
        return;

    const auto size = player->getVideoNativeSize();
    const auto fps = player->getVideoFrameRate();
    caption = file.getFileName() + "   " + (usingPreview ? "preview " : "")
            + torq::String (size.getWidth()) + " x " + torq::String (size.getHeight());
    if (fps > 0.0)
        caption << "   " << torq::String (fps, std::abs (fps - std::round (fps)) < 0.05 ? 0 : 3) << " fps";
    if (syncOptions.frameAccurate)
        caption << "   frame-locked";
    if (std::abs (syncOptions.offsetMs) >= 0.5)
    {
        const int ms = (int) std::llround (syncOptions.offsetMs);
        caption << "   offset " << (ms > 0 ? "+" : "") << torq::String (ms) << " ms";
    }
    repaint();
}

void Panel::setFile (const torq::File& f)
{
    if (f == file)
        return;

    file = f;
    waitingForWindow = torq::File();
    caption.clear();
    follower.restart();
    ticksWaiting = 0;
    usingPreview = false;
    maker.reset();

    if (player != nullptr)
    {
        removeChildComponent (player.get());
        player.reset();
    }

    if (file == torq::File())
    {
        message = "No video. Open a video file, or attach one to this file with File > Attach Video...";
        repaint();
        return;
    }

    if (! file.existsAsFile())
    {
        message = file.getFileName() + " isn't there any more.";
        repaint();
        return;
    }

    if (needsPreview (file))
        startPreview();
    else
        load (file);
}

void Panel::load (const torq::File& played)
{
    waitingForWindow = torq::File();

    ticksWaiting = 0;
    follower.restart();
    player = std::make_unique<Player> (false);
    addAndMakeVisible (*player);
    resized();
    // Not from inside the player's own call: failing deletes it.
    player->onErrorOccurred = [safe = torq::Component::SafePointer<Panel> (this)] (const torq::String& error)
    {
        torq::MessageManager::callAsync ([safe, error] { if (safe != nullptr) safe->failed (error); });
    };

    if (const auto result = player->load (played); result.failed())
    {
        failed (result.getErrorMessage());
        return;
    }

    player->setFrameAccurateMode (syncOptions.frameAccurate);
    player->setAudioVolume (0.0f);
    std::weak_ptr<AtomicClock> weakClock = liveClock;
    player->setExternalClock ([weakClock] () -> std::optional<double>
    {
        if (auto c = weakClock.lock())
        {
            if (! c->playing.load (std::memory_order_acquire))
                return std::nullopt;
            const double stamp = c->stampMs.load (std::memory_order_acquire);
            const double base = c->audioSec.load (std::memory_order_acquire);
            if (stamp < 0.0)
                return base;
            const double dt = torq::jlimit (0.0, 0.1, (torq::Time::getMillisecondCounterHiRes() - stamp) * 0.001);
            return base + dt;
        }
        return std::nullopt;
    });
    message = "Opening " + file.getFileName() + "...";
    repaint();
}

void Panel::startPreview()
{
    usingPreview = true;

    if (const auto preview = previewFile (file); preview.existsAsFile())
    {
        load (preview);
        return;
    }

    const auto ffmpeg = Ffmpeg::find();

    if (ffmpeg == torq::File())
    {
        failed ("showing it needs ffmpeg, which isn't installed");
        return;
    }

    message = "Making a preview of " + file.getFileName() + "'s picture, which " + Platform::systemName() + " can't show itself...";
    repaint();
    maker = std::make_unique<PreviewMaker> (*this, ffmpeg, file, previewFile (file));
}

void Panel::previewMade (const torq::File& video, const torq::File& preview, const torq::String& error)
{
    if (video != file)
        return;   // another video since

    maker.reset();

    if (error.isNotEmpty())
        failed ("its preview could not be made: " + error);
    else
        load (preview);
}

void Panel::failed (const torq::String& why)
{
    if (player != nullptr)
    {
        removeChildComponent (player.get());
        player.reset();
    }

    // The system couldn't play it: a preview made by ffmpeg, if one hasn't been tried.
    if (! usingPreview && file.existsAsFile() && Ffmpeg::find() != torq::File())
    {
        startPreview();
        return;
    }

    message = "The picture of " + file.getFileName() + " can't be shown" + (why.isNotEmpty() ? ": " + why : torq::String (".")) + "\n\n"
              "Its sound can still be edited and put back into it.";
    caption.clear();
    repaint();
}

bool Panel::isReady() const
{
    if (player == nullptr || ! player->isVideoOpen())
        return false;

    const auto duration = player->getVideoDuration();
    return std::isfinite (duration) && duration > 0.0;
}

void Panel::update()
{
    if (readVideo != nullptr)
        setFile (readVideo());

    if (waitingForWindow != torq::File() && getPeer() != nullptr)
        load (waitingForWindow);

    if (player == nullptr || ! player->isVideoOpen())
        return;

    // Until macOS has read the video, nothing to follow; one it can't read never gets ready.
    if (! isReady())
    {
        if (++ticksWaiting > 150)
            failed ({});

        return;
    }

    if (message.isNotEmpty())
    {
        message.clear();
        refreshCaption();
        resized();
        repaint();
    }

    if (readPlayhead == nullptr)
        return;

    const auto playhead = readPlayhead();

    if (! playhead.has_value())
    {
        if (liveClock != nullptr)
            liveClock->playing.store (false, std::memory_order_release);
        if (player->isPlaying())
            player->stop();

        return;
    }

    // Sound with no picture: black, the picture stopped until there is one again.
    if (playhead->blank != blank)
    {
        blank = playhead->blank;
        player->setVisible (! blank);
        follower.restart();
        repaint();
    }

    if (blank)
    {
        if (liveClock != nullptr)
            liveClock->playing.store (false, std::memory_order_release);
        if (player->isPlaying())
            player->stop();

        return;
    }

    const auto duration = player->getVideoDuration();
    const auto playing = playhead->playing;
    const auto offsetSec = playing ? (syncOptions.offsetMs * 0.001) : 0.0;
    const auto audio = torq::jlimit (0.0, torq::jmax (0.0, duration), playhead->picture + offsetSec);

    if (liveClock != nullptr)
    {
        liveClock->audioSec.store (audio, std::memory_order_relaxed);
        liveClock->stampMs.store (torq::Time::getMillisecondCounterHiRes(), std::memory_order_relaxed);
        liveClock->playing.store (playing, std::memory_order_release);
    }

    const auto f = follower.next (audio, playing, player->getPlayPosition(), player->isPlaying(), duration);

    if (f.stop)
        player->stop();

    if (f.playSynced)
    {
        player->playSyncedAt (f.to);
    }
    else
    {
        if (f.seek)
            player->setPlayPosition (f.to);

        if (f.play)
            player->play();
    }

    if (f.setRate)
        player->setPlaybackRate (f.rate);

}

void Panel::paint (torq::Graphics& g)
{
    g.fillAll (Theme::canvas);

    if (blank && player != nullptr)
    {
        g.setColour (torq::Colours::black);
        g.fillRect (player->getBounds());
    }

    if (message.isNotEmpty())
    {
        g.setColour (Theme::dimText);
        g.setFont (torq::FontOptions (13.0f));
        g.drawFittedText (message, getLocalBounds().reduced (16), torq::Justification::centred, 6);
    }
    else if (caption.isNotEmpty())
    {
        g.setColour (Theme::dimText);
        g.setFont (torq::FontOptions (11.0f));
        g.drawText (caption, getLocalBounds().removeFromBottom (20).reduced (8, 0), torq::Justification::centredLeft, true);
    }
}

void Panel::resized()
{
    if (player != nullptr)
        player->setBounds (getLocalBounds().withTrimmedBottom (20));
}
}
