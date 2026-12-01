#include "tq/Gui.h"

#import <Cocoa/Cocoa.h>
#import <CoreGraphics/CoreGraphics.h>
#import <QuartzCore/QuartzCore.h>

namespace tq
{
struct NativeWindowState
{
    Component* root = nullptr;
    Component* hovered = nullptr;
    Component* mouseGrab = nullptr;
    Point<float> downPos;
    ImageBuffer framebuffer;
    bool headless = false;
    std::function<void()>* onClose = nullptr;
};
}

@interface TorqCanvasView : NSView
{
@public
    tq::NativeWindowState* state;
}
@end

@implementation TorqCanvasView

- (BOOL) isFlipped { return YES; }
- (BOOL) acceptsFirstResponder { return YES; }

- (void) drawRect: (NSRect) dirtyRect
{
    (void) dirtyRect;
    if (! state || ! state->root)
        return;

    const CGFloat scale = self.window ? self.window.backingScaleFactor : 1.0;
    const int w = static_cast<int> (self.bounds.size.width);
    const int h = static_cast<int> (self.bounds.size.height);
    if (w <= 0 || h <= 0)
        return;

    state->root->setBounds (0, 0, w, h);
    state->root->renderToImage (state->framebuffer, static_cast<float> (scale));

    if (! state->framebuffer.isValid())
        return;

    CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
    CGDataProviderRef prov = CGDataProviderCreateWithData (
        nullptr,
        state->framebuffer.rgba.data(),
        state->framebuffer.rgba.size(),
        nullptr);
    CGImageRef cgImg = CGImageCreate (
        static_cast<size_t> (state->framebuffer.width),
        static_cast<size_t> (state->framebuffer.height),
        8, 32,
        static_cast<size_t> (state->framebuffer.width) * 4u,
        cs,
        static_cast<CGBitmapInfo> (kCGBitmapByteOrderDefault) | static_cast<CGBitmapInfo> (kCGImageAlphaLast),
        prov, nullptr, false, kCGRenderingIntentDefault);

    if (cgImg)
    {
        CGContextRef ctx = NSGraphicsContext.currentContext.CGContext;
        CGContextSaveGState (ctx);
        // Unflip for CGContextDrawImage inside flipped NSView
        CGContextTranslateCTM (ctx, 0.0, self.bounds.size.height);
        CGContextScaleCTM (ctx, 1.0, -1.0);
        CGContextDrawImage (ctx, self.bounds, cgImg);
        CGContextRestoreGState (ctx);
        CGImageRelease (cgImg);
    }
    CGDataProviderRelease (prov);
    CGColorSpaceRelease (cs);
}

static tq::ModifierKeys convertMods (NSEventModifierFlags flags)
{
    tq::ModifierKeys m;
    if (flags & NSEventModifierFlagShift)   m.bits |= tq::ModifierKeys::shift;
    if (flags & NSEventModifierFlagControl) m.bits |= tq::ModifierKeys::ctrl;
    if (flags & NSEventModifierFlagOption)  m.bits |= tq::ModifierKeys::alt;
    if (flags & NSEventModifierFlagCommand) m.bits |= tq::ModifierKeys::command;
    return m;
}

static tq::Point<float> toComponentLocal (tq::Component* root, tq::Component* target, tq::Point<float> rootPt)
{
    tq::Point<float> p = rootPt;
    std::vector<tq::Component*> chain;
    for (tq::Component* c = target; c != nullptr && c != root; c = c->getParentComponent())
        chain.push_back (c);
    for (auto it = chain.rbegin(); it != chain.rend(); ++it)
    {
        p.x -= static_cast<float> ((*it)->getBounds().x);
        p.y -= static_cast<float> ((*it)->getBounds().y);
    }
    return p;
}

- (void) mouseDown: (NSEvent*) event
{
    if (! state || ! state->root) return;
    const NSPoint pt = [self convertPoint: event.locationInWindow fromView: nil];
    const tq::Point<float> rp { static_cast<float> (pt.x), static_cast<float> (pt.y) };
    tq::Component* hit = state->root->findComponentAt (rp);
    state->mouseGrab = hit;
    state->downPos = rp;
    if (hit)
    {
        tq::MouseEvent me;
        me.position = toComponentLocal (state->root, hit, rp);
        me.downPosition = me.position;
        me.mods = convertMods (event.modifierFlags);
        me.mods.bits |= tq::ModifierKeys::leftBtn;
        me.clickCount = static_cast<int> (event.clickCount);
        hit->mouseDown (me);
    }
}

- (void) mouseDragged: (NSEvent*) event
{
    if (! state || ! state->root || ! state->mouseGrab) return;
    const NSPoint pt = [self convertPoint: event.locationInWindow fromView: nil];
    const tq::Point<float> rp { static_cast<float> (pt.x), static_cast<float> (pt.y) };
    tq::MouseEvent me;
    me.position = toComponentLocal (state->root, state->mouseGrab, rp);
    me.downPosition = toComponentLocal (state->root, state->mouseGrab, state->downPos);
    me.mods = convertMods (event.modifierFlags);
    me.mods.bits |= tq::ModifierKeys::leftBtn;
    state->mouseGrab->mouseDrag (me);
}

- (void) mouseUp: (NSEvent*) event
{
    if (! state || ! state->root || ! state->mouseGrab) return;
    const NSPoint pt = [self convertPoint: event.locationInWindow fromView: nil];
    const tq::Point<float> rp { static_cast<float> (pt.x), static_cast<float> (pt.y) };
    tq::Component* target = state->mouseGrab;
    state->mouseGrab = nullptr;
    tq::MouseEvent me;
    me.position = toComponentLocal (state->root, target, rp);
    me.downPosition = toComponentLocal (state->root, target, state->downPos);
    me.mods = convertMods (event.modifierFlags);
    target->mouseUp (me);
}

- (void) scrollWheel: (NSEvent*) event
{
    if (! state || ! state->root) return;
    const NSPoint pt = [self convertPoint: event.locationInWindow fromView: nil];
    const tq::Point<float> rp { static_cast<float> (pt.x), static_cast<float> (pt.y) };
    if (tq::Component* hit = state->root->findComponentAt (rp))
    {
        tq::MouseWheelEvent we;
        we.position = toComponentLocal (state->root, hit, rp);
        we.deltaX = static_cast<float> (event.scrollingDeltaX);
        we.deltaY = static_cast<float> (event.scrollingDeltaY);
        we.mods = convertMods (event.modifierFlags);
        hit->mouseWheelMove (we);
    }
}

- (void) keyDown: (NSEvent*) event
{
    if (! state || ! state->root) return;
    tq::KeyEvent ke;
    ke.keyCode = static_cast<int> (event.keyCode);
    ke.mods = convertMods (event.modifierFlags);
    NSString* chars = event.characters;
    if (chars.length > 0)
        ke.unicodeChar = [chars characterAtIndex: 0];
    state->root->keyPressed (ke);
}

@end

@interface TorqWindowDelegate : NSObject <NSWindowDelegate>
{
@public
    tq::NativeWindowState* state;
}
@end

@implementation TorqWindowDelegate

- (BOOL) windowShouldClose: (NSWindow*) sender
{
    (void) sender;
    if (state && state->onClose && *state->onClose)
    {
        (*state->onClose)();
        return NO;
    }
    return YES;
}

@end

namespace tq
{
struct NativeWindow::Impl
{
    NativeWindowState state;
    NSWindow* window = nil;
    TorqCanvasView* view = nil;
    TorqWindowDelegate* delegate = nil;
    int width = 800;
    int height = 600;
};

NativeWindow::NativeWindow (std::string title, int width, int height, bool headless)
    : impl (std::make_unique<Impl>())
{
    impl->state.headless = headless;
    impl->state.onClose = &onCloseRequested;
    impl->width = max (1, width);
    impl->height = max (1, height);

    if (headless)
        return;

    @autoreleasepool
    {
        NSRect rect = NSMakeRect (100, 100, impl->width, impl->height);
        NSWindowStyleMask style = NSWindowStyleMaskTitled | NSWindowStyleMaskClosable
                                | NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable;
        impl->window = [[NSWindow alloc] initWithContentRect: rect
                                                   styleMask: style
                                                     backing: NSBackingStoreBuffered
                                                       defer: YES];
        impl->window.releasedWhenClosed = NO;
        impl->window.title = [NSString stringWithUTF8String: title.c_str()];

        impl->view = [[TorqCanvasView alloc] initWithFrame: NSMakeRect (0, 0, impl->width, impl->height)];
        impl->view->state = &impl->state;
        impl->window.contentView = impl->view;

        impl->delegate = [[TorqWindowDelegate alloc] init];
        impl->delegate->state = &impl->state;
        impl->window.delegate = impl->delegate;
    }
}

NativeWindow::~NativeWindow()
{
    if (impl->state.root)
        impl->state.root->onNeedsHostRepaint = nullptr;

    @autoreleasepool
    {
        if (impl->view)     impl->view->state = nullptr;
        if (impl->delegate) impl->delegate->state = nullptr;
        if (impl->window)
        {
            impl->window.delegate = nil;
            [impl->window close];
            impl->window = nil;
        }
        impl->view = nil;
        impl->delegate = nil;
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
        root->setVisible (true);
        root->onNeedsHostRepaint = [this] { presentNow(); };
    }
    presentNow();
}

void NativeWindow::setVisible (bool visible)
{
    if (impl->state.headless || ! impl->window)
        return;

    @autoreleasepool
    {
        if (visible)
            [impl->window makeKeyAndOrderFront: nil];
        else
            [impl->window orderOut: nil];
    }
}

void NativeWindow::setTitle (std::string_view title)
{
    if (impl->state.headless || ! impl->window)
        return;

    @autoreleasepool
    {
        NSString* s = [[NSString alloc] initWithBytes: title.data() length: title.size() encoding: NSUTF8StringEncoding];
        if (s) impl->window.title = s;
    }
}

void NativeWindow::presentNow()
{
    if (! impl->state.root)
        return;

    if (impl->state.headless)
    {
        impl->state.root->renderToImage (impl->state.framebuffer, 1.0f);
        return;
    }

    @autoreleasepool
    {
        if (impl->view)
            [impl->view setNeedsDisplay: YES];
    }
}

void* NativeWindow::nativeViewHandle() const noexcept
{
    return impl->view ? (__bridge void*) impl->view : nullptr;
}

void NativeWindow::attachNativeChildView (void* childHandle, Rect<int> bounds)
{
    if (impl->state.headless || ! impl->view || ! childHandle)
        return;

    @autoreleasepool
    {
        NSView* child = (__bridge NSView*) childHandle;
        child.frame = NSMakeRect (bounds.x, bounds.y, bounds.w, bounds.h);
        if (child.superview != impl->view)
            [impl->view addSubview: child];
    }
}
}
