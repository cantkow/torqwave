#include "tq/VideoPlayer.h"

#import <TargetConditionals.h>
#import <AVFoundation/AVFoundation.h>
#import <CoreMedia/CoreMedia.h>
#if TARGET_OS_IPHONE
 #import <UIKit/UIKit.h>
#else
 #import <Cocoa/Cocoa.h>
#endif

#include <atomic>
#include <cmath>
#include <mutex>

#if TARGET_OS_IPHONE
@interface TorqVideoHostView : UIView
@property (nonatomic, strong) AVPlayerLayer* playerLayer;
@end

@implementation TorqVideoHostView

- (instancetype) initWithFrame: (CGRect) frame
{
    self = [super initWithFrame: frame];
    if (self)
    {
        self.backgroundColor = [UIColor blackColor];
        self.userInteractionEnabled = NO;
    }
    return self;
}

- (void) layoutSubviews
{
    [super layoutSubviews];
    if (self.playerLayer != nil)
    {
        [CATransaction begin];
        [CATransaction setDisableActions: YES];
        self.playerLayer.frame = self.bounds;
        [CATransaction commit];
    }
}

@end
#else
@interface TorqVideoHostView : NSView
@property (nonatomic, strong) AVPlayerLayer* playerLayer;
@end

@implementation TorqVideoHostView

- (instancetype) initWithFrame: (NSRect) frame
{
    self = [super initWithFrame: frame];
    if (self)
    {
        self.wantsLayer = YES;
        self.layer.backgroundColor = CGColorGetConstantColor (kCGColorBlack);
    }
    return self;
}

- (void) layout
{
    [super layout];
    if (self.playerLayer != nil)
    {
        [CATransaction begin];
        [CATransaction setDisableActions: YES];
        self.playerLayer.frame = self.bounds;
        [CATransaction commit];
    }
}

@end
#endif

namespace tq
{
struct VideoPlayer::Impl
{
    struct SeekState
    {
        AVPlayer* player = nil;
        bool inFlight = false;
        bool pendingValid = false;
        double pendingSeconds = 0.0;
        uint64_t generation = 0;
        bool closed = false;
    };

    TorqVideoHostView* hostView = nil;
    AVPlayer* player = nil;
    AVPlayerItem* item = nil;
    AVPlayerLayer* layer = nil;
    std::shared_ptr<SeekState> seekState;

    std::atomic<bool> open { false };
    std::atomic<bool> playing { false };
    std::atomic<bool> frameAccurate { false };
    std::atomic<bool> muted { false };
    std::atomic<float> vol { 1.0f };
    std::atomic<float> currentRate { 0.0f };
    std::atomic<double> cachedDuration { 0.0 };
    std::atomic<double> cachedFps { 0.0 };
    std::atomic<int> cachedW { 0 };
    std::atomic<int> cachedH { 0 };
    bool errorFired = false;
    VideoPlayer* owner = nullptr;

    static void syncAudioTracksDisabled (AVPlayerItem* item, bool disableAudio)
    {
        if (item == nil)
            return;
        for (AVPlayerItemTrack* tr in item.tracks)
        {
            if (tr.assetTrack != nil && [tr.assetTrack.mediaType isEqualToString: AVMediaTypeAudio])
                tr.enabled = disableAudio ? NO : YES;
        }
    }

    static void dispatchCoalescedSeek (const std::shared_ptr<SeekState>& st, double seconds)
    {
        if (! st || st->closed || st->player == nil)
            return;

        st->inFlight = true;
        const uint64_t gen = ++st->generation;
        const CMTime t = CMTimeMakeWithSeconds (seconds < 0.0 ? 0.0 : seconds, 60000);
        std::weak_ptr<SeekState> weak (st);

        [st->player seekToTime: t
               toleranceBefore: kCMTimeZero
                toleranceAfter: kCMTimeZero
             completionHandler: ^(BOOL)
             {
                 dispatch_async (dispatch_get_main_queue(), ^
                 {
                     if (auto locked = weak.lock())
                     {
                         if (locked->closed || locked->generation != gen)
                             return;
                         locked->inFlight = false;
                         if (locked->pendingValid && locked->player != nil)
                         {
                             const double nextSec = locked->pendingSeconds;
                             locked->pendingValid = false;
                             dispatchCoalescedSeek (locked, nextSec);
                         }
                     }
                 });
             }];
    }
};

VideoPlayer::VideoPlayer()
    : impl (std::make_unique<Impl>())
{
    impl->owner = this;
    @autoreleasepool
    {
       #if TARGET_OS_IPHONE
        impl->hostView = [[TorqVideoHostView alloc] initWithFrame: CGRectMake (0, 0, 320, 180)];
       #else
        impl->hostView = [[TorqVideoHostView alloc] initWithFrame: NSMakeRect (0, 0, 320, 180)];
       #endif
    }
}

VideoPlayer::~VideoPlayer()
{
    close();
    @autoreleasepool
    {
        impl->hostView = nil;
    }
}

void* VideoPlayer::nativeViewHandle() const noexcept
{
    return (__bridge void*) impl->hostView;
}

std::string VideoPlayer::loadFile (std::string_view filePath)
{
    close();

    @autoreleasepool
    {
        NSString* path = [[NSString alloc] initWithBytes: filePath.data()
                                                  length: filePath.size()
                                                encoding: NSUTF8StringEncoding];
        if (path == nil || ! [[NSFileManager defaultManager] fileExistsAtPath: path])
            return "Video file does not exist.";

        NSURL* url = [NSURL fileURLWithPath: path];
        AVURLAsset* asset = [AVURLAsset URLAssetWithURL: url options: nil];
        AVPlayerItem* item = [AVPlayerItem playerItemWithAsset: asset];
        AVPlayer* player = [AVPlayer playerWithPlayerItem: item];
        player.volume = impl->vol.load();
        const bool shouldMute = impl->muted.load() || (impl->frameAccurate.load() && impl->vol.load() <= 0.0f);
        player.muted = shouldMute ? YES : NO;
        player.automaticallyWaitsToMinimizeStalling = impl->frameAccurate.load() ? NO : YES;
        player.actionAtItemEnd = AVPlayerActionAtItemEndPause;

        // When frame-accurate sync is active and audio is muted, lock AVPlayer directly to the
        // host clock so CoreMedia never derives video timing from a silent AAC CoreAudio buffer.
        if (impl->frameAccurate.load())
        {
            if (@available (macOS 12.0, iOS 15.0, *))
                player.sourceClock = CMClockGetHostTimeClock();
            else
            {
               #pragma clang diagnostic push
               #pragma clang diagnostic ignored "-Wdeprecated-declarations"
                player.masterClock = CMClockGetHostTimeClock();
               #pragma clang diagnostic pop
            }
        }

        AVPlayerLayer* layer = [AVPlayerLayer playerLayerWithPlayer: player];
        layer.videoGravity = AVLayerVideoGravityResizeAspect;
        layer.frame = impl->hostView.bounds;

        [CATransaction begin];
        [CATransaction setDisableActions: YES];
        [impl->hostView.layer addSublayer: layer];
        impl->hostView.playerLayer = layer;
        [CATransaction commit];

        impl->item = item;
        impl->player = player;
        impl->layer = layer;
        impl->seekState = std::make_shared<Impl::SeekState>();
        impl->seekState->player = player;
        impl->open.store (true);
        impl->playing.store (false);
        impl->currentRate.store (0.0f);
        impl->errorFired = false;
        impl->cachedDuration.store (0.0);
        impl->cachedFps.store (0.0);
        impl->cachedW.store (0);
        impl->cachedH.store (0);

        // Read synchronous metadata if immediately available; otherwise poll lazily on queries
        const CMTime dur = item.duration;
        if (CMTIME_IS_NUMERIC (dur))
        {
            const double d = CMTimeGetSeconds (dur);
            if (std::isfinite (d) && d > 0.0)
                impl->cachedDuration.store (d);
        }
    }

    return {};
}

void VideoPlayer::close()
{
    @autoreleasepool
    {
        if (impl->seekState)
        {
            impl->seekState->closed = true;
            impl->seekState->player = nil;
            impl->seekState.reset();
        }
        if (impl->player != nil)
        {
            [impl->player pause];
            [impl->player replaceCurrentItemWithPlayerItem: nil];
        }
        if (impl->layer != nil)
        {
            [impl->layer removeFromSuperlayer];
            impl->layer.player = nil;
        }
        if (impl->hostView != nil)
            impl->hostView.playerLayer = nil;

        impl->layer = nil;
        impl->player = nil;
        impl->item = nil;
        impl->open.store (false);
        impl->playing.store (false);
        impl->currentRate.store (0.0f);
        impl->cachedDuration.store (0.0);
        impl->cachedFps.store (0.0);
        impl->cachedW.store (0);
        impl->cachedH.store (0);
    }
}

bool VideoPlayer::isOpen() const noexcept
{
    return impl->open.load();
}

double VideoPlayer::durationSeconds() const noexcept
{
    if (! impl->open.load() || impl->item == nil)
        return 0.0;

    @autoreleasepool
    {
        if (impl->item.status == AVPlayerItemStatusFailed)
        {
            if (! impl->errorFired && onError)
            {
                impl->errorFired = true;
                const char* msg = impl->item.error.localizedDescription.UTF8String;
                onError (msg ? std::string (msg) : std::string ("Video failed to load."));
            }
            return 0.0;
        }

        if (impl->item.status == AVPlayerItemStatusReadyToPlay)
        {
            const bool disableAudio = impl->frameAccurate.load() && (impl->muted.load() || impl->vol.load() <= 0.0f);
            Impl::syncAudioTracksDisabled (impl->item, disableAudio);
            const CMTime dur = impl->item.duration;
            if (CMTIME_IS_NUMERIC (dur))
            {
                const double d = CMTimeGetSeconds (dur);
                if (std::isfinite (d) && d > 0.0)
                    impl->cachedDuration.store (d);
            }

            CGSize sz = impl->item.presentationSize;
            const bool needFps = impl->cachedFps.load() <= 0.0;
            if (sz.width <= 0 || sz.height <= 0 || needFps)
            {
               #pragma clang diagnostic push
               #pragma clang diagnostic ignored "-Wdeprecated-declarations"
                NSArray<AVAssetTrack*>* vtracks = [impl->item.asset tracksWithMediaType: AVMediaTypeVideo];
               #pragma clang diagnostic pop
                if (vtracks.count > 0)
                {
                    AVAssetTrack* vt = vtracks[0];
                    if (sz.width <= 0 || sz.height <= 0)
                    {
                        const CGSize tsz = CGSizeApplyAffineTransform (vt.naturalSize, vt.preferredTransform);
                        sz = CGSizeMake (std::fabs (tsz.width), std::fabs (tsz.height));
                    }
                    if (needFps)
                    {
                        const float fps = vt.nominalFrameRate;
                        if (std::isfinite (fps) && fps > 0.0f && fps <= 240.0f)
                            impl->cachedFps.store (static_cast<double> (fps));
                    }
                }
            }
            if (sz.width > 0 && sz.height > 0)
            {
                impl->cachedW.store (static_cast<int> (std::lround (sz.width)));
                impl->cachedH.store (static_cast<int> (std::lround (sz.height)));
            }
        }
    }

    return impl->cachedDuration.load();
}

int VideoPlayer::nativeWidth() const noexcept
{
    (void) durationSeconds();
    return impl->cachedW.load();
}

int VideoPlayer::nativeHeight() const noexcept
{
    (void) durationSeconds();
    return impl->cachedH.load();
}

double VideoPlayer::frameRate() const noexcept
{
    (void) durationSeconds();
    return impl->cachedFps.load();
}

void VideoPlayer::setFrameAccurateMode (bool enabled) noexcept
{
    impl->frameAccurate.store (enabled);
    @autoreleasepool
    {
        if (impl->player != nil)
        {
            impl->player.automaticallyWaitsToMinimizeStalling = enabled ? NO : YES;
            const bool disableAudio = enabled && (impl->muted.load() || impl->vol.load() <= 0.0f);
            impl->player.muted = (impl->muted.load() || disableAudio) ? YES : NO;
            Impl::syncAudioTracksDisabled (impl->item, disableAudio);
            if (@available (macOS 12.0, iOS 15.0, *))
                impl->player.sourceClock = enabled ? CMClockGetHostTimeClock() : nullptr;
            else
            {
               #pragma clang diagnostic push
               #pragma clang diagnostic ignored "-Wdeprecated-declarations"
                impl->player.masterClock = enabled ? CMClockGetHostTimeClock() : nullptr;
               #pragma clang diagnostic pop
            }
        }
    }
}

bool VideoPlayer::isFrameAccurateMode() const noexcept
{
    return impl->frameAccurate.load();
}

void VideoPlayer::play()
{
    if (! impl->open.load() || impl->player == nil)
        return;

    @autoreleasepool
    {
        [impl->player play];
        impl->currentRate.store (1.0f);
        impl->playing.store (true);
    }
}

void VideoPlayer::playSyncedAt (double seconds)
{
    if (! impl->open.load() || impl->player == nil)
        return;

    @autoreleasepool
    {
        if (impl->seekState)
        {
            ++impl->seekState->generation;
            impl->seekState->inFlight = false;
            impl->seekState->pendingValid = false;
        }

        if (impl->item != nil)
        {
            [impl->item cancelPendingSeeks];
            const bool disableAudio = impl->frameAccurate.load() && (impl->muted.load() || impl->vol.load() <= 0.0f);
            Impl::syncAudioTracksDisabled (impl->item, disableAudio);
        }

        const double clamped = seconds < 0.0 ? 0.0 : seconds;
        const CMTime target = CMTimeMakeWithSeconds (clamped, 60000);
        const CMTime hostNow = CMClockGetTime (CMClockGetHostTimeClock());
        impl->player.automaticallyWaitsToMinimizeStalling = NO;

        bool synced = false;
        if (impl->player.status != AVPlayerStatusFailed
            && impl->item != nil && impl->item.status == AVPlayerItemStatusReadyToPlay)
        {
            @try
            {
                [impl->player setRate: 1.0f time: target atHostTime: hostNow];
                synced = true;
            }
            @catch (NSException*)
            {
                synced = false;
            }
        }

        if (! synced)
        {
            [impl->player seekToTime: target toleranceBefore: kCMTimeZero toleranceAfter: kCMTimeZero];
            [impl->player play];
        }

        impl->currentRate.store (1.0f);
        impl->playing.store (true);
    }
}

void VideoPlayer::setPlaybackRate (float rate)
{
    if (! impl->open.load() || impl->player == nil)
        return;

    @autoreleasepool
    {
        const float clamped = rate <= 0.0f ? 0.0f : (rate < 0.5f ? 0.5f : (rate > 2.0f ? 2.0f : rate));
        if (std::fabs (impl->player.rate - clamped) > 0.0005f)
            impl->player.rate = clamped;
        impl->currentRate.store (clamped);
        impl->playing.store (clamped > 0.0f);
    }
}

float VideoPlayer::playbackRate() const noexcept
{
    return impl->currentRate.load();
}

void VideoPlayer::stop()
{
    if (impl->player == nil)
        return;

    @autoreleasepool
    {
        [impl->player pause];
        impl->currentRate.store (0.0f);
        impl->playing.store (false);
    }
}

bool VideoPlayer::isPlaying() const noexcept
{
    if (! impl->open.load() || impl->player == nil)
        return false;

    @autoreleasepool
    {
        const bool active = impl->player.rate > 0.0f;
        impl->playing.store (active);
        return active;
    }
}

void VideoPlayer::setPositionSeconds (double seconds)
{
    if (! impl->open.load() || impl->player == nil)
        return;

    @autoreleasepool
    {
        const double clamped = seconds < 0.0 ? 0.0 : seconds;
        if (impl->frameAccurate.load() && impl->seekState)
        {
            if (impl->seekState->inFlight)
            {
                impl->seekState->pendingSeconds = clamped;
                impl->seekState->pendingValid = true;
                if (impl->item != nil)
                    [impl->item cancelPendingSeeks];
                return;
            }
            Impl::dispatchCoalescedSeek (impl->seekState, clamped);
            return;
        }

        const CMTime t = CMTimeMakeWithSeconds (clamped, 60000);
        [impl->player seekToTime: t toleranceBefore: kCMTimeZero toleranceAfter: kCMTimeZero];
    }
}

double VideoPlayer::positionSeconds() const noexcept
{
    if (! impl->open.load() || impl->player == nil)
        return 0.0;

    @autoreleasepool
    {
        const CMTime t = [impl->player currentTime];
        if (CMTIME_IS_NUMERIC (t))
        {
            const double s = CMTimeGetSeconds (t);
            if (std::isfinite (s) && s >= 0.0)
                return s;
        }
    }
    return 0.0;
}

void VideoPlayer::setVolume (float v) noexcept
{
    const float clamped = v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
    impl->vol.store (clamped);
    @autoreleasepool
    {
        if (impl->player != nil)
        {
            impl->player.volume = clamped;
            const bool disableAudio = impl->frameAccurate.load() && (impl->muted.load() || clamped <= 0.0f);
            if (disableAudio)
                impl->player.muted = YES;
            Impl::syncAudioTracksDisabled (impl->item, disableAudio);
        }
    }
}

float VideoPlayer::volume() const noexcept
{
    return impl->vol.load();
}

void VideoPlayer::setMuted (bool m) noexcept
{
    impl->muted.store (m);
    @autoreleasepool
    {
        if (impl->player != nil)
            impl->player.muted = m ? YES : NO;
    }
}
}
