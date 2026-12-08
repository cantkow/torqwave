#include "tq/Gui.h"

#import <Accelerate/Accelerate.h>
#import <CoreGraphics/CoreGraphics.h>
#import <Metal/Metal.h>
#import <QuartzCore/QuartzCore.h>
#import <UIKit/UIKit.h>

#include <cmath>
#include <cstring>
#include <vector>

namespace tq
{
struct NativeWindowState
{
    Component* root = nullptr;
    Component* mouseGrab = nullptr;
    Point<float> downPos;
    ImageBuffer framebuffer;
    std::vector<uint8_t> bgraScratch;
    bool headless = false;
    bool needsRender = true;
    std::function<void()>* onClose = nullptr;
};
}

@interface TorqUiKitCanvasView : UIView
{
@public
    tq::NativeWindowState* state;
}
@property (nonatomic, strong) id<MTLDevice> metalDevice;
@property (nonatomic, strong) id<MTLCommandQueue> commandQueue;
- (void) presentNow;
@end

@implementation TorqUiKitCanvasView

+ (Class) layerClass { return [CAMetalLayer class]; }

- (instancetype) initWithFrame:(CGRect)frame
{
    self = [super initWithFrame:frame];
    if (self)
    {
        self.opaque = YES;
        self.multipleTouchEnabled = YES;
        self.metalDevice = MTLCreateSystemDefaultDevice();
        if (self.metalDevice)
        {
            self.commandQueue = [self.metalDevice newCommandQueue];
            CAMetalLayer* ml = (CAMetalLayer*) self.layer;
            ml.device = self.metalDevice;
            ml.pixelFormat = MTLPixelFormatBGRA8Unorm;
            ml.framebufferOnly = NO;
            ml.maximumDrawableCount = 3;
        }
    }
    return self;
}

- (BOOL) canBecomeFirstResponder { return YES; }

- (void) layoutSubviews
{
    [super layoutSubviews];
    if (state) state->needsRender = true;
    [self presentNow];
}

- (void) presentNow
{
    if (! state || ! state->root || ! state->needsRender)
        return;

    const CGFloat scale = self.window && self.window.screen ? self.window.screen.scale : UIScreen.mainScreen.scale;
    const int w = std::max (1, static_cast<int> (std::lround (self.bounds.size.width)));
    const int h = std::max (1, static_cast<int> (std::lround (self.bounds.size.height)));
    state->root->setBounds (0, 0, w, h);
    state->root->renderToImage (state->framebuffer, static_cast<float> (scale));
    state->needsRender = false;

    if (! state->framebuffer.isValid())
        return;

    const int pw = state->framebuffer.width;
    const int ph = state->framebuffer.height;
    const size_t totalBytes = static_cast<size_t> (pw) * static_cast<size_t> (ph) * 4u;
    if (state->bgraScratch.size() != totalBytes)
        state->bgraScratch.resize (totalBytes);

    vImage_Buffer src { state->framebuffer.rgba.data(), static_cast<vImagePixelCount> (ph),
                        static_cast<vImagePixelCount> (pw), static_cast<size_t> (pw) * 4u };
    vImage_Buffer dst { state->bgraScratch.data(), static_cast<vImagePixelCount> (ph),
                        static_cast<vImagePixelCount> (pw), static_cast<size_t> (pw) * 4u };
    const uint8_t permuteMap[4] = { 2, 1, 0, 3 };
    vImagePermuteChannels_ARGB8888 (&src, &dst, permuteMap, kvImageNoFlags);

    if (self.metalDevice && self.commandQueue)
    {
        CAMetalLayer* ml = (CAMetalLayer*) self.layer;
        ml.contentsScale = scale;
        ml.drawableSize = CGSizeMake (pw, ph);
        id<CAMetalDrawable> drawable = [ml nextDrawable];
        if (! drawable) return;
        MTLRegion region = MTLRegionMake2D (0, 0, static_cast<NSUInteger> (pw), static_cast<NSUInteger> (ph));
        [drawable.texture replaceRegion:region mipmapLevel:0 withBytes:state->bgraScratch.data() bytesPerRow:static_cast<NSUInteger> (pw) * 4u];
        id<MTLCommandBuffer> cb = [self.commandQueue commandBuffer];
        [cb presentDrawable:drawable];
        [cb commit];
    }
}

@end

namespace tq
{
struct NativeWindow::Impl
{
    NativeWindowState state;
    TorqUiKitCanvasView* view = nil;
    int width = 1024;
    int height = 768;
};

NativeWindow::NativeWindow (std::string /*title*/, int width, int height, bool headless)
    : impl (std::make_unique<Impl>())
{
    impl->state.headless = headless;
    impl->state.onClose = &onCloseRequested;
    impl->width = max (1, width);
    impl->height = max (1, height);

    if (! headless)
    {
        @autoreleasepool
        {
            impl->view = [[TorqUiKitCanvasView alloc] initWithFrame:CGRectMake (0, 0, impl->width, impl->height)];
            impl->view->state = &impl->state;
        }
    }
}

NativeWindow::~NativeWindow()
{
    if (impl->state.root)
        impl->state.root->onNeedsHostRepaint = nullptr;
    @autoreleasepool
    {
        if (impl->view)
        {
            impl->view->state = nullptr;
            [impl->view removeFromSuperview];
            impl->view = nil;
        }
    }
}

void NativeWindow::setContentComponent (Component* root)
{
    if (impl->state.root)
        impl->state.root->onNeedsHostRepaint = nullptr;

    impl->state.root = root;
    if (root)
    {
        root->setBounds (0, 0, impl->width, impl->height);
        root->onNeedsHostRepaint = [this] { presentNow(); };
    }
    presentNow();
}

void NativeWindow::setVisible (bool visible)
{
    if (impl->view)
        impl->view.hidden = ! visible;
    if (visible)
        presentNow();
}

void NativeWindow::setTitle (std::string_view)
{
}

void NativeWindow::presentNow()
{
    impl->state.needsRender = true;
    if (! impl->state.headless && impl->view)
    {
        TorqUiKitCanvasView* v = impl->view;
        if ([NSThread isMainThread])
            [v presentNow];
        else
            dispatch_async (dispatch_get_main_queue(), ^{ [v presentNow]; });
    }
}

void* NativeWindow::nativeViewHandle() const noexcept
{
    return impl->view ? (__bridge void*) impl->view : nullptr;
}

void NativeWindow::attachNativeChildView (void* childHandle, Rect<int> bounds)
{
    if (! impl->view || ! childHandle)
        return;
    @autoreleasepool
    {
        UIView* child = (__bridge UIView*) childHandle;
        if (child.superview != impl->view)
            [impl->view addSubview:child];
        child.frame = CGRectMake (bounds.x, bounds.y, max (1, bounds.w), max (1, bounds.h));
        child.hidden = NO;
    }
}
}
