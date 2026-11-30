#include "tq/VideoPlayer.h"

#import <AVFoundation/AVFoundation.h>
#import <Cocoa/Cocoa.h>
#import <CoreMedia/CoreMedia.h>

#include <atomic>
#include <cmath>
#include <mutex>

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

namespace tq
{
struct VideoPlayer::Impl
{
    TorqVideoHostView* hostView = nil;
    AVPlayer* player = nil;
    AVPlayerItem* item = nil;
    AVPlayerLayer* layer = nil;

    std::atomic<bool> open { false };
    std::atomic<bool> playing { false };
    std::atomic<float> vol { 1.0f };
    std::atomic<double> cachedDuration { 0.0 };
    std::atomic<int> cachedW { 0 };
    std::atomic<int> cachedH { 0 };
    bool errorFired = false;
    VideoPlayer* owner = nullptr;
};

VideoPlayer::VideoPlayer()
    : impl (std::make_unique<Impl>())
{
    impl->owner = this;
    @autoreleasepool
    {
        impl->hostView = [[TorqVideoHostView alloc] initWithFrame: NSMakeRect (0, 0, 320, 180)];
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
        player.actionAtItemEnd = AVPlayerActionAtItemEndPause;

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
        impl->open.store (true);
        impl->playing.store (false);
        impl->errorFired = false;
        impl->cachedDuration.store (0.0);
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
        impl->cachedDuration.store (0.0);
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
            const CMTime dur = impl->item.duration;
            if (CMTIME_IS_NUMERIC (dur))
            {
                const double d = CMTimeGetSeconds (dur);
                if (std::isfinite (d) && d > 0.0)
                    impl->cachedDuration.store (d);
            }

            CGSize sz = impl->item.presentationSize;
            if (sz.width <= 0 || sz.height <= 0)
            {
               #pragma clang diagnostic push
               #pragma clang diagnostic ignored "-Wdeprecated-declarations"
                NSArray<AVAssetTrack*>* vtracks = [impl->item.asset tracksWithMediaType: AVMediaTypeVideo];
               #pragma clang diagnostic pop
                if (vtracks.count > 0)
                {
                    AVAssetTrack* vt = vtracks[0];
                    const CGSize tsz = CGSizeApplyAffineTransform (vt.naturalSize, vt.preferredTransform);
                    sz = CGSizeMake (std::fabs (tsz.width), std::fabs (tsz.height));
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

void VideoPlayer::play()
{
    if (! impl->open.load() || impl->player == nil)
        return;

    @autoreleasepool
    {
        [impl->player play];
        impl->playing.store (true);
    }
}

void VideoPlayer::stop()
{
    if (impl->player == nil)
        return;

    @autoreleasepool
    {
        [impl->player pause];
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
            impl->player.volume = clamped;
    }
}

float VideoPlayer::volume() const noexcept
{
    return impl->vol.load();
}
}
