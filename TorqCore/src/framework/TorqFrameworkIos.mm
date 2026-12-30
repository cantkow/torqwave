#include "torq/TorqHeader.h"

#import <Accelerate/Accelerate.h>
#import <CoreGraphics/CoreGraphics.h>
#import <CoreText/CoreText.h>
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <QuartzCore/QuartzCore.h>
#import <UIKit/UIKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <memory>
#include <mutex>
#include <sys/sysctl.h>
#include <unistd.h>
#include <vector>

namespace torq
{
namespace
{
    bool& iosGuiActive() noexcept
    {
        static bool active = false;
        return active;
    }

    // Track security-scoped URLs granted by UIDocumentPickerViewController so open audio/session
    // files on iCloud Drive and external USB-C drives stay readable throughout the session.
    NSMutableArray<NSURL*>* activeSecurityScopedUrls()
    {
        static NSMutableArray<NSURL*>* list = nil;
        if (! list) list = [NSMutableArray array];
        return list;
    }

    NSString* toNS (const String& s)
    {
        NSString* ns = [NSString stringWithUTF8String:s.toRawUTF8()];
        return ns ? ns : @"";
    }

    String fromNS (NSString* s)
    {
        return s ? String::fromUTF8 ([s UTF8String]) : String();
    }

    UIWindow* activeMainWindow()
    {
        for (UIScene* scene in [UIApplication sharedApplication].connectedScenes)
        {
            if ([scene isKindOfClass:[UIWindowScene class]])
            {
                UIWindowScene* ws = (UIWindowScene*) scene;
                for (UIWindow* w in ws.windows)
                    if (w.isKeyWindow) return w;
                if (ws.windows.count > 0) return ws.windows.firstObject;
            }
        }
        return nil;
    }

    UIViewController* topViewController()
    {
        UIWindow* w = activeMainWindow();
        UIViewController* vc = w.rootViewController;
        while (vc.presentedViewController != nil)
            vc = vc.presentedViewController;
        return vc;
    }

    //==========================================================================
    // CoreText system font lookup for iPadOS / iOS Simulator
    bool tryResolveCTFont (CTFontRef font, std::string& pathOut, int& faceIndexOut)
    {
        if (! font) return false;
        CTFontDescriptorRef desc = CTFontCopyFontDescriptor (font);
        if (! desc) return false;

        bool ok = false;
        CFURLRef url = (CFURLRef) CTFontDescriptorCopyAttribute (desc, kCTFontURLAttribute);
        if (url && CFGetTypeID (url) == CFURLGetTypeID())
        {
            char buf[2048] {};
            if (CFURLGetFileSystemRepresentation (url, true, reinterpret_cast<UInt8*> (buf), sizeof (buf) - 1))
            {
                pathOut = buf;
                faceIndexOut = 0;
                ok = ! pathOut.empty();
            }
        }
        if (url) CFRelease (url);
        CFRelease (desc);
        return ok;
    }

    ModifierKeys iosModsFromFlags (UIKeyModifierFlags flags, bool left = false, bool right = false, bool middle = false) noexcept
    {
        int raw = 0;
        if (flags & UIKeyModifierShift)     raw |= ModifierKeys::shiftModifier;
        if (flags & UIKeyModifierControl)   raw |= ModifierKeys::ctrlModifier;
        if (flags & UIKeyModifierAlternate) raw |= ModifierKeys::altModifier;
        if (flags & UIKeyModifierCommand)   raw |= ModifierKeys::commandModifier;
        if (left)                           raw |= ModifierKeys::leftButtonModifier;
        if (right)                          raw |= ModifierKeys::rightButtonModifier;
        if (middle)                         raw |= ModifierKeys::middleButtonModifier;
        return ModifierKeys (raw);
    }

    int iosKeyToTorq (UIKey* key, torq_wchar& chOut) noexcept
    {
        chOut = 0;
        if (! key) return 0;

        switch (key.keyCode)
        {
            case UIKeyboardHIDUsageKeyboardReturnOrEnter:
            case UIKeyboardHIDUsageKeypadEnter:       return KeyPress::returnKey;
            case UIKeyboardHIDUsageKeyboardEscape:    return KeyPress::escapeKey;
            case UIKeyboardHIDUsageKeyboardTab:       return KeyPress::tabKey;
            case UIKeyboardHIDUsageKeyboardSpacebar:  chOut = ' '; return KeyPress::spaceKey;
            case UIKeyboardHIDUsageKeyboardDeleteOrBackspace: return KeyPress::backspaceKey;
            case UIKeyboardHIDUsageKeyboardDeleteForward:     return KeyPress::deleteKey;
            case UIKeyboardHIDUsageKeyboardLeftArrow:  return KeyPress::leftKey;
            case UIKeyboardHIDUsageKeyboardRightArrow: return KeyPress::rightKey;
            case UIKeyboardHIDUsageKeyboardUpArrow:    return KeyPress::upKey;
            case UIKeyboardHIDUsageKeyboardDownArrow:  return KeyPress::downKey;
            case UIKeyboardHIDUsageKeyboardHome:       return KeyPress::homeKey;
            case UIKeyboardHIDUsageKeyboardEnd:        return KeyPress::endKey;
            case UIKeyboardHIDUsageKeyboardPageUp:     return KeyPress::pageUpKey;
            case UIKeyboardHIDUsageKeyboardPageDown:   return KeyPress::pageDownKey;
            case UIKeyboardHIDUsageKeyboardF1:         return KeyPress::F1Key;
            case UIKeyboardHIDUsageKeyboardF2:         return KeyPress::F2Key;
            case UIKeyboardHIDUsageKeyboardF3:         return KeyPress::F3Key;
            case UIKeyboardHIDUsageKeyboardF4:         return KeyPress::F4Key;
            case UIKeyboardHIDUsageKeyboardF5:         return KeyPress::F5Key;
            case UIKeyboardHIDUsageKeyboardF6:         return KeyPress::F6Key;
            case UIKeyboardHIDUsageKeyboardF7:         return KeyPress::F7Key;
            case UIKeyboardHIDUsageKeyboardF8:         return KeyPress::F8Key;
            case UIKeyboardHIDUsageKeyboardF9:         return KeyPress::F9Key;
            case UIKeyboardHIDUsageKeyboardF10:        return KeyPress::F10Key;
            case UIKeyboardHIDUsageKeyboardF11:        return KeyPress::F11Key;
            case UIKeyboardHIDUsageKeyboardF12:        return KeyPress::F12Key;
            default: break;
        }

        NSString* chars = key.characters;
        NSString* ign = key.charactersIgnoringModifiers;
        if (chars.length > 0)
        {
            const unichar c = [chars characterAtIndex:0];
            if (c >= 32 && c != 127)
                chOut = static_cast<torq_wchar> (c);
        }
        if (ign.length > 0)
        {
            unichar base = [ign characterAtIndex:0];
            if (base >= 'a' && base <= 'z')
                return static_cast<int> (base - 'a' + 'A');
            if (base >= 32 && base < 127)
                return static_cast<int> (base);
        }
        if (chOut >= 'a' && chOut <= 'z')
            return static_cast<int> (chOut - 'a' + 'A');
        return static_cast<int> (chOut);
    }

    MouseCursor effectiveCursorFor (Component* c) noexcept
    {
        if (c == nullptr)
            return MouseCursor::NormalCursor;
        if (dynamic_cast<Slider*> (c) != nullptr || dynamic_cast<Button*> (c) != nullptr
            || dynamic_cast<ComboBox*> (c) != nullptr || dynamic_cast<TextEditor*> (c) != nullptr
            || dynamic_cast<ScrollBar*> (c) != nullptr)
        {
            return c->getMouseCursor();
        }
        for (auto* p = c; p != nullptr; p = p->getParentComponent())
        {
            const auto cur = p->getMouseCursor();
            if (cur.custom || cur.type != MouseCursor::NormalCursor)
                return cur;
        }
        return MouseCursor::NormalCursor;
    }

    struct IosPeerState
    {
        Component* root = nullptr;
        ComponentPeer* ownerPeer = nullptr;
        Component::SafePointer<Component> mouseGrab;
        Component::SafePointer<Component> hovered;
        Point<float> downRootPos;
        Time downTime;
        bool dragged = false;
        bool isTemporary = false;
        bool isPrimaryWindow = false;
        bool allowTransparency = false;
        bool needsRender = true;
        bool inNativeResize = false;
        int styleFlags = 0;
        Image framebuffer;
        std::vector<uint8_t> bgraScratch;
    };

    std::vector<IosPeerState*>& activeIosPeerStates() noexcept
    {
        static std::vector<IosPeerState*> list;
        return list;
    }

    void clearAllIosMouseGrabs() noexcept
    {
        if (auto* prev = Component::pressedComponent())
            prev->repaint();
        Component::pressedComponent() = nullptr;
        for (auto* st : activeIosPeerStates())
        {
            if (st)
            {
                if (auto* grabbed = st->mouseGrab.getComponent())
                    grabbed->repaint();
                st->mouseGrab = nullptr;
                st->dragged = false;
            }
        }
    }

    void dismissTemporaryPeersExcept (IosPeerState* keep) noexcept;

    // Global menu bar state for UIMenuBuilder on iPadOS
    MenuBarModel* gIosMenuModel = nullptr;
    PopupMenu gIosExtraAppMenu;
}

// Called from TorqFramework.cpp FontFaceCache on TORQ_IOS
namespace
{
    // Forwarded below via non-anonymous helper
}
} // namespace torq

namespace torq
{
namespace
{
    // Ensure internal linkage helper is not duplicated; real definition below inside torq::
}
}

// Non-anonymous definition matching TorqFramework.cpp declaration
namespace torq
{
    std::string resolveIosSystemFontPath (int role, int& faceIndexOut)
    {
        faceIndexOut = 0;
        @autoreleasepool
        {
            std::string path;
            CTFontRef f = nullptr;
            switch (role)
            {
                case 0: // Regular UI sans
                    f = CTFontCreateWithName (CFSTR ("HelveticaNeue"), 14.0, nullptr);
                    if (! f) f = CTFontCreateUIFontForLanguage (kCTFontUIFontSystem, 14.0, nullptr);
                    break;
                case 1: // Bold UI sans
                    f = CTFontCreateWithName (CFSTR ("HelveticaNeue-Bold"), 14.0, nullptr);
                    if (! f) f = CTFontCreateUIFontForLanguage (kCTFontUIFontEmphasizedSystem, 14.0, nullptr);
                    break;
                case 2: // Italic UI sans
                    f = CTFontCreateWithName (CFSTR ("HelveticaNeue-Italic"), 14.0, nullptr);
                    break;
                case 3: // Bold Italic UI sans
                    f = CTFontCreateWithName (CFSTR ("HelveticaNeue-BoldItalic"), 14.0, nullptr);
                    break;
                case 4: // Mono
                    f = CTFontCreateWithName (CFSTR ("Menlo-Regular"), 13.0, nullptr);
                    if (! f) f = CTFontCreateWithName (CFSTR ("Courier"), 13.0, nullptr);
                    break;
                case 5: // Mono Bold
                    f = CTFontCreateWithName (CFSTR ("Menlo-Bold"), 13.0, nullptr);
                    if (! f) f = CTFontCreateWithName (CFSTR ("Courier-Bold"), 13.0, nullptr);
                    break;
                case 6: // Symbols
                    f = CTFontCreateWithName (CFSTR ("AppleSymbols"), 14.0, nullptr);
                    break;
                case 7: // System UI fallback (SF)
                    f = CTFontCreateUIFontForLanguage (kCTFontUIFontSystem, 14.0, nullptr);
                    break;
                case 8: // Dingbats
                    f = CTFontCreateWithName (CFSTR ("ZapfDingbatsITC"), 14.0, nullptr);
                    break;
                default:
                    break;
            }
            if (f)
            {
                tryResolveCTFont (f, path, faceIndexOut);
                CFRelease (f);
            }
            return path;
        }
    }
}

//==============================================================================
// 120 Hz ProMotion Metal Canvas View + Full Mouse / Trackpad / Keyboard / Touch
@class TorqIosFloatingChrome;

@interface TorqIosMetalView : UIView <UIPointerInteractionDelegate, UIKeyInput, UIGestureRecognizerDelegate>
{
@public
    torq::IosPeerState* peerState;
}
@property (nonatomic, strong) id<MTLDevice> metalDevice;
@property (nonatomic, strong) id<MTLCommandQueue> commandQueue;
@property (nonatomic, assign) UIKeyModifierFlags lastModFlags;
@property (nonatomic, assign) CGPoint lastPointerPt;
@property (nonatomic, assign) CGPoint lastScrollTrans;
@property (nonatomic, assign) CGPoint lastTouchPanTrans;
@property (nonatomic, strong) UIPanGestureRecognizer* touchPanGR;
@property (nonatomic, strong) UIPinchGestureRecognizer* pinchGR;
@property (nonatomic, strong) UILongPressGestureRecognizer* longPressGR;
@property (nonatomic, assign) torq::MouseCursor::StandardCursorType currentCursorType;
@property (nonatomic, weak) TorqIosFloatingChrome* floatingChrome;
@property (nonatomic, assign) CGFloat logicalFitScale;
@property (nonatomic, assign) BOOL wantSoftwareKeyboard;
@property (nonatomic, strong) UIView* silentInputView;
- (CGPoint) toLogicalPoint:(CGPoint)pt;
- (void) presentIfNeeded;
- (void) markDirty;
- (void) syncSoftwareKeyboard;
@end

// Floating draggable/resizable Hardware Console window frame for secondary DocumentWindows on iPadOS
@interface TorqIosFloatingChrome : UIView
{
@public
    torq::IosPeerState* peerState;
}
@property (nonatomic, strong) UIView* titleBar;
@property (nonatomic, strong) UIView* accentBar;
@property (nonatomic, strong) UILabel* titleLabel;
@property (nonatomic, strong) UIButton* closeButton;
@property (nonatomic, strong) UIView* resizeHandle;
@property (nonatomic, strong) TorqIosMetalView* contentView;
@property (nonatomic, assign) BOOL hasTitleBar;
@property (nonatomic, assign) BOOL isResizable;
@property (nonatomic, assign) BOOL appliedLightChrome;
@property (nonatomic, assign) BOOL hasAppliedChromeTheme;
@property (nonatomic, assign) CGPoint dragStartOrigin;
@property (nonatomic, assign) CGSize resizeStartSize;
- (void) syncThemeWithComponent:(torq::Component*)root;
@end

@implementation TorqIosFloatingChrome

- (instancetype) initWithFrame:(CGRect)frame hasTitleBar:(BOOL)hasBar resizable:(BOOL)canResize
{
    self = [super initWithFrame:frame];
    if (self)
    {
        self.hasTitleBar = hasBar;
        self.isResizable = canResize;
        self.backgroundColor = [UIColor colorWithRed:0.09 green:0.11 blue:0.14 alpha:1.0];
        self.layer.cornerRadius = 10.0;
        self.layer.borderWidth = 1.0;
        self.layer.borderColor = [UIColor colorWithRed:0.24 green:0.28 blue:0.35 alpha:0.95].CGColor;
        self.layer.shadowColor = [UIColor blackColor].CGColor;
        self.layer.shadowOpacity = 0.55f;
        self.layer.shadowRadius = 18.0;
        self.layer.shadowOffset = CGSizeMake (0.0, 8.0);
        self.clipsToBounds = NO;

        const CGFloat barH = hasBar ? 30.0 : 0.0;
        self.contentView = [[TorqIosMetalView alloc] initWithFrame:CGRectMake (0, barH, frame.size.width, std::max<CGFloat> (1.0, frame.size.height - barH))];
        self.contentView.floatingChrome = self;
        self.contentView.layer.cornerRadius = hasBar ? 0.0 : 10.0;
        self.contentView.layer.masksToBounds = YES;
        [self addSubview:self.contentView];

        if (hasBar)
        {
            self.titleBar = [[UIView alloc] initWithFrame:CGRectMake (0, 0, frame.size.width, barH)];
            self.titleBar.backgroundColor = [UIColor colorWithRed:0.12 green:0.14 blue:0.18 alpha:1.0];
            self.titleBar.layer.cornerRadius = 10.0;
            self.titleBar.layer.maskedCorners = kCALayerMinXMinYCorner | kCALayerMaxXMinYCorner;
            [self addSubview:self.titleBar];

            self.accentBar = [[UIView alloc] initWithFrame:CGRectMake (10, 8, 3, 14)];
            self.accentBar.backgroundColor = [UIColor colorWithRed:1.0 green:0.36 blue:0.12 alpha:1.0];
            self.accentBar.layer.cornerRadius = 1.5;
            [self.titleBar addSubview:self.accentBar];

            self.titleLabel = [[UILabel alloc] initWithFrame:CGRectMake (20, 0, frame.size.width - 62, barH)];
            self.titleLabel.font = [UIFont systemFontOfSize:12.5 weight:UIFontWeightSemibold];
            self.titleLabel.textColor = [UIColor colorWithWhite:0.92 alpha:1.0];
            self.titleLabel.text = @"Torqwave";
            [self.titleBar addSubview:self.titleLabel];

            self.closeButton = [UIButton buttonWithType:UIButtonTypeSystem];
            self.closeButton.frame = CGRectMake (frame.size.width - 38, 0, 36, barH);
            [self.closeButton setTitle:@"×" forState:UIControlStateNormal];
            self.closeButton.titleLabel.font = [UIFont systemFontOfSize:19 weight:UIFontWeightMedium];
            [self.closeButton setTitleColor:[UIColor colorWithWhite:0.75 alpha:1.0] forState:UIControlStateNormal];
            [self.closeButton addTarget:self action:@selector (onCloseTapped) forControlEvents:UIControlEventTouchUpInside];
            [self.titleBar addSubview:self.closeButton];

            UIPanGestureRecognizer* dragPan = [[UIPanGestureRecognizer alloc] initWithTarget:self action:@selector (onTitleDrag:)];
            [self.titleBar addGestureRecognizer:dragPan];
        }

        if (canResize)
        {
            self.resizeHandle = [[UIView alloc] initWithFrame:CGRectMake (frame.size.width - 18, frame.size.height - 18, 18, 18)];
            self.resizeHandle.backgroundColor = [UIColor clearColor];
            [self addSubview:self.resizeHandle];
            UIPanGestureRecognizer* resPan = [[UIPanGestureRecognizer alloc] initWithTarget:self action:@selector (onResizeDrag:)];
            [self.resizeHandle addGestureRecognizer:resPan];
        }
    }
    return self;
}

- (void) layoutSubviews
{
    [super layoutSubviews];
    const CGFloat w = self.bounds.size.width;
    const CGFloat h = self.bounds.size.height;
    const CGFloat barH = self.hasTitleBar ? 30.0 : 0.0;
    if (self.titleBar)
    {
        self.titleBar.frame = CGRectMake (0, 0, w, barH);
        self.titleLabel.frame = CGRectMake (20, 0, std::max<CGFloat> (10.0, w - 62.0), barH);
        self.closeButton.frame = CGRectMake (w - 38.0, 0.0, 36.0, barH);
    }
    self.contentView.frame = CGRectMake (0, barH, w, std::max<CGFloat> (1.0, h - barH));
    if (self.resizeHandle)
    {
        self.resizeHandle.frame = CGRectMake (w - 18.0, h - 18.0, 18.0, 18.0);
        [self bringSubviewToFront:self.resizeHandle];
    }
}

- (void) onCloseTapped
{
    if (peerState && peerState->root)
    {
        if (auto* dw = dynamic_cast<torq::DocumentWindow*> (peerState->root))
            dw->closeButtonPressed();
        else
            peerState->root->setVisible (false);
    }
}

- (void) onTitleDrag:(UIPanGestureRecognizer*)pan
{
    if (! self.superview) return;
    [self.superview bringSubviewToFront:self];
    if (pan.state == UIGestureRecognizerStateBegan)
        self.dragStartOrigin = self.frame.origin;
    const CGPoint tr = [pan translationInView:self.superview];
    const CGRect sup = self.superview.bounds;
    const CGFloat nx = std::clamp<CGFloat> (self.dragStartOrigin.x + tr.x, 0.0, std::max<CGFloat> (0.0, sup.size.width - 80.0));
    const CGFloat ny = std::clamp<CGFloat> (self.dragStartOrigin.y + tr.y, 0.0, std::max<CGFloat> (0.0, sup.size.height - 40.0));
    self.frame = CGRectMake (nx, ny, self.frame.size.width, self.frame.size.height);
}

- (void) onResizeDrag:(UIPanGestureRecognizer*)pan
{
    if (! self.superview) return;
    [self.superview bringSubviewToFront:self];
    if (pan.state == UIGestureRecognizerStateBegan)
        self.resizeStartSize = self.frame.size;
    const CGPoint tr = [pan translationInView:self.superview];
    const CGFloat nw = std::max<CGFloat> (240.0, self.resizeStartSize.width + tr.x);
    const CGFloat nh = std::max<CGFloat> (160.0, self.resizeStartSize.height + tr.y);
    self.frame = CGRectMake (self.frame.origin.x, self.frame.origin.y, nw, nh);
    [self layoutSubviews];
    if (peerState && peerState->root)
    {
        const int cw = std::max (1, static_cast<int> (std::lround (self.contentView.bounds.size.width)));
        const int ch = std::max (1, static_cast<int> (std::lround (self.contentView.bounds.size.height)));
        peerState->inNativeResize = true;
        peerState->root->setBounds (static_cast<int> (std::lround (self.frame.origin.x)),
                                    static_cast<int> (std::lround (self.frame.origin.y)), cw, ch);
        peerState->inNativeResize = false;
        [self.contentView markDirty];
    }
}

- (void) syncThemeWithComponent:(torq::Component*)root
{
    if (! root) return;
    const auto bgCol = root->getLookAndFeel().findColour (torq::ResizableWindow::backgroundColourId);
    const float luma = (0.299f * bgCol.getRed() + 0.587f * bgCol.getGreen() + 0.114f * bgCol.getBlue()) / 255.0f;
    const BOOL isLight = (bgCol.getAlpha() > 10 && luma > 0.55f);
    if (self.hasAppliedChromeTheme && self.appliedLightChrome == isLight)
        return;
    self.hasAppliedChromeTheme = YES;
    self.appliedLightChrome = isLight;

    if (isLight)
    {
        self.backgroundColor = [UIColor colorWithRed:0.93 green:0.94 blue:0.96 alpha:1.0];
        self.layer.borderColor = [UIColor colorWithRed:0.74 green:0.77 blue:0.82 alpha:0.95].CGColor;
        if (self.titleBar)
            self.titleBar.backgroundColor = [UIColor colorWithRed:0.89 green:0.91 blue:0.94 alpha:1.0];
        if (self.accentBar)
            self.accentBar.backgroundColor = [UIColor colorWithRed:0.85 green:0.28 blue:0.06 alpha:1.0];
        if (self.titleLabel)
            self.titleLabel.textColor = [UIColor colorWithRed:0.10 green:0.12 blue:0.16 alpha:1.0];
        if (self.closeButton)
            [self.closeButton setTitleColor:[UIColor colorWithRed:0.32 green:0.36 blue:0.42 alpha:1.0] forState:UIControlStateNormal];
    }
    else
    {
        self.backgroundColor = [UIColor colorWithRed:0.09 green:0.11 blue:0.14 alpha:1.0];
        self.layer.borderColor = [UIColor colorWithRed:0.24 green:0.28 blue:0.35 alpha:0.95].CGColor;
        if (self.titleBar)
            self.titleBar.backgroundColor = [UIColor colorWithRed:0.12 green:0.14 blue:0.18 alpha:1.0];
        if (self.accentBar)
            self.accentBar.backgroundColor = [UIColor colorWithRed:1.0 green:0.36 blue:0.12 alpha:1.0];
        if (self.titleLabel)
            self.titleLabel.textColor = [UIColor colorWithWhite:0.92 alpha:1.0];
        if (self.closeButton)
            [self.closeButton setTitleColor:[UIColor colorWithWhite:0.75 alpha:1.0] forState:UIControlStateNormal];
    }
}

@end

@implementation TorqIosMetalView

+ (Class) layerClass { return [CAMetalLayer class]; }

- (instancetype) initWithFrame:(CGRect)frame
{
    self = [super initWithFrame:frame];
    if (self)
    {
        self.opaque = YES;
        self.multipleTouchEnabled = YES;
        self.userInteractionEnabled = YES;
        self.logicalFitScale = 1.0;
        self.currentCursorType = torq::MouseCursor::NormalCursor;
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

        // Hover tracking for hardware mouse / Magic Keyboard trackpad
        UIHoverGestureRecognizer* hover = [[UIHoverGestureRecognizer alloc] initWithTarget:self action:@selector (onHover:)];
        [self addGestureRecognizer:hover];

        // Mouse wheel & 2-finger trackpad scroll (allowedTouchTypes empty so direct touch drags pass to touchesBegan)
        UIPanGestureRecognizer* scroll = [[UIPanGestureRecognizer alloc] initWithTarget:self action:@selector (onScroll:)];
        scroll.allowedScrollTypesMask = UIScrollTypeMaskAll;
        scroll.allowedTouchTypes = @[];
        scroll.minimumNumberOfTouches = 0;
        scroll.maximumNumberOfTouches = 0;
        [self addGestureRecognizer:scroll];

        // Direct 2-finger touch pan scrolling for timelines, mixer strips, lists, and viewports
        UIPanGestureRecognizer* touchPan = [[UIPanGestureRecognizer alloc] initWithTarget:self action:@selector (onTouchPan:)];
        touchPan.allowedScrollTypesMask = static_cast<UIScrollTypeMask> (0);
        touchPan.allowedTouchTypes = @[@(UITouchTypeDirect)];
        touchPan.minimumNumberOfTouches = 2;
        touchPan.maximumNumberOfTouches = 2;
        touchPan.cancelsTouchesInView = YES;
        touchPan.delegate = self;
        self.touchPanGR = touchPan;
        [self addGestureRecognizer:touchPan];

        // Pinch magnification (trackpad or 2-finger touch), allowed simultaneously with 2-finger touch pan
        UIPinchGestureRecognizer* pinch = [[UIPinchGestureRecognizer alloc] initWithTarget:self action:@selector (onPinch:)];
        pinch.cancelsTouchesInView = YES;
        pinch.delegate = self;
        self.pinchGR = pinch;
        [self addGestureRecognizer:pinch];

        // Direct 1-finger long-press (450 ms) for right-click context menus with haptic feedback
        UILongPressGestureRecognizer* longPress = [[UILongPressGestureRecognizer alloc] initWithTarget:self action:@selector (onLongPress:)];
        longPress.minimumPressDuration = 0.45;
        longPress.allowableMovement = 12.0;
        longPress.allowedTouchTypes = @[@(UITouchTypeDirect)];
        longPress.cancelsTouchesInView = YES;
        longPress.delegate = self;
        self.longPressGR = longPress;
        [self addGestureRecognizer:longPress];

        // Native iPadOS pointer cursor shape matching
        UIPointerInteraction* ptrInteraction = [[UIPointerInteraction alloc] initWithDelegate:self];
        [self addInteraction:ptrInteraction];

        // Suppress software keyboard & shortcut bar until a TextEditor is actually focused
        self.wantSoftwareKeyboard = NO;
        self.silentInputView = [[UIView alloc] initWithFrame:CGRectZero];
        self.inputAssistantItem.leadingBarButtonGroups = @[];
        self.inputAssistantItem.trailingBarButtonGroups = @[];
    }
    return self;
}

- (BOOL) canBecomeFirstResponder { return YES; }

- (UIView*) inputView
{
    return self.wantSoftwareKeyboard ? nil : self.silentInputView;
}

- (void) syncSoftwareKeyboard
{
    auto* focused = torq::Component::getCurrentlyFocusedComponent();
    const BOOL needKb = (dynamic_cast<torq::TextEditor*> (focused) != nullptr);
    if (needKb != self.wantSoftwareKeyboard)
    {
        self.wantSoftwareKeyboard = needKb;
        [self reloadInputViews];
    }
}

// UIKeyInput conformance (enables software keyboard automatically only when a TextEditor is focused and no HW keyboard)
- (BOOL) hasText { return YES; }
- (void) insertText:(NSString*)text
{
    if (! peerState || ! peerState->root || text.length == 0) return;
    for (NSUInteger i = 0; i < text.length; ++i)
    {
        const unichar c = [text characterAtIndex:i];
        int code = static_cast<int> (c);
        if (c == '\n' || c == '\r') code = torq::KeyPress::returnKey;
        else if (c == '\t') code = torq::KeyPress::tabKey;
        const torq::KeyPress kp (code, torq::ModifierKeys(), static_cast<torq::torq_wchar> (c));
        torq::Component::dispatchKeyPressedToTree (peerState->root, kp);
    }
    [self markDirty];
}
- (void) deleteBackward
{
    if (! peerState || ! peerState->root) return;
    const torq::KeyPress kp (torq::KeyPress::backspaceKey, torq::ModifierKeys(), 0);
    torq::Component::dispatchKeyPressedToTree (peerState->root, kp);
    [self markDirty];
}

- (UIPointerStyle*) pointerInteraction:(UIPointerInteraction*)interaction styleForRegion:(UIPointerRegion*)region
{
    (void) interaction; (void) region;
    switch (self.currentCursorType)
    {
        case torq::MouseCursor::IBeamCursor:
            return [UIPointerStyle styleWithShape:[UIPointerShape beamWithPreferredLength:18.0 axis:UIAxisVertical]
                                  constrainedAxes:UIAxisNeither];
        default:
            return nil; // default crisp iPadOS pointer
    }
}

- (void) markDirty
{
    if (peerState) peerState->needsRender = true;
}

- (void) layoutSubviews
{
    [super layoutSubviews];
    if (peerState && peerState->root && peerState->isPrimaryWindow && ! peerState->inNativeResize)
    {
        const int w = std::max (1, static_cast<int> (std::lround (self.bounds.size.width)));
        const int h = std::max (1, static_cast<int> (std::lround (self.bounds.size.height)));
        if (peerState->root->getWidth() != w || peerState->root->getHeight() != h)
        {
            peerState->inNativeResize = true;
            peerState->root->setBounds (0, 0, w, h);
            peerState->inNativeResize = false;
        }
    }
    [self markDirty];
}

- (CGPoint) toLogicalPoint:(CGPoint)pt
{
    const CGFloat s = (self.logicalFitScale > 0.01) ? self.logicalFitScale : 1.0;
    return CGPointMake (pt.x / s, pt.y / s);
}

- (void) presentIfNeeded
{
    if (! peerState || ! peerState->root || ! peerState->needsRender || self.hidden)
        return;

    if (self.floatingChrome)
        [self.floatingChrome syncThemeWithComponent:peerState->root];

    const CGFloat scale = (self.window && self.window.screen) ? self.window.screen.scale : UIScreen.mainScreen.scale;
    const CGFloat fit = (self.logicalFitScale > 0.01) ? self.logicalFitScale : 1.0;
    const int w = std::max (1, static_cast<int> (std::lround (self.bounds.size.width)));
    const int h = std::max (1, static_cast<int> (std::lround (self.bounds.size.height)));
    const int pw = std::max (1, static_cast<int> (std::lround (static_cast<double> (w) * scale)));
    const int ph = std::max (1, static_cast<int> (std::lround (static_cast<double> (h) * scale)));

    if (! peerState->framebuffer.isValid()
        || peerState->framebuffer.getWidth() != pw
        || peerState->framebuffer.getHeight() != ph)
    {
        peerState->framebuffer = torq::Image (torq::Image::ARGB, pw, ph, true);
    }

    if (peerState->allowTransparency)
    {
        if (auto* clearBuf = peerState->framebuffer.rawBuffer(); clearBuf && clearBuf->isValid())
            std::fill (clearBuf->rgba.begin(), clearBuf->rgba.end(), static_cast<uint8_t> (0));
    }

    {
        torq::Graphics g (peerState->framebuffer);
        const double totalScale = static_cast<double> (scale) * static_cast<double> (fit);
        if (std::abs (totalScale - 1.0) > 1.0e-5)
            g.addTransform (torq::AffineTransform::scale (static_cast<float> (totalScale)));
        peerState->root->paintEntireComponent (g, true);
    }

    for (auto* nvc : torq::NSViewComponent::activeList())
        if (nvc && nvc->getTopLevelComponent() == peerState->root)
            nvc->syncPlatformView();

    peerState->needsRender = false;

    auto* buf = peerState->framebuffer.rawBuffer();
    if (! buf || ! buf->isValid())
        return;

    const size_t totalBytes = static_cast<size_t> (pw) * static_cast<size_t> (ph) * 4u;
    if (peerState->bgraScratch.size() != totalBytes)
        peerState->bgraScratch.resize (totalBytes);

    vImage_Buffer src { buf->rgba.data(), static_cast<vImagePixelCount> (ph),
                        static_cast<vImagePixelCount> (pw), static_cast<size_t> (pw) * 4u };
    vImage_Buffer dst { peerState->bgraScratch.data(), static_cast<vImagePixelCount> (ph),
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
        [drawable.texture replaceRegion:region mipmapLevel:0
                              withBytes:peerState->bgraScratch.data()
                            bytesPerRow:static_cast<NSUInteger> (pw) * 4u];
        id<MTLCommandBuffer> cb = [self.commandQueue commandBuffer];
        [cb presentDrawable:drawable];
        [cb commit];
    }
}

- (torq::MouseEvent) buildMouseEventForComp:(torq::Component*)target
                                     rootPt:(torq::Point<float>)rp
                                      mods:(torq::ModifierKeys)mods
                                    clicks:(int)clicks
{
    torq::MouseInputSource src;
    const auto localPos  = target->getLocalPoint (peerState->root, rp);
    const auto localDown = target->getLocalPoint (peerState->root, peerState->downRootPos);
    torq::ModifierKeys::setCurrentModifiers (mods);
    return torq::MouseEvent (src, localPos, mods, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                             target, target, torq::Time::getCurrentTime(),
                             localDown, peerState->downTime, clicks, peerState->dragged);
}

- (void) updateHoverAt:(CGPoint)rawPt modFlags:(UIKeyModifierFlags)flags
{
    if (! peerState || ! peerState->root) return;
    const CGPoint pt = [self toLogicalPoint:rawPt];
    self.lastPointerPt = rawPt;
    self.lastModFlags = flags;
    const torq::Point<float> rp { static_cast<float> (pt.x), static_cast<float> (pt.y) };
    auto* hit = peerState->root->getComponentAt (static_cast<int> (pt.x), static_cast<int> (pt.y));
    auto* prev = peerState->hovered.getComponent();
    const auto mods = torq::iosModsFromFlags (flags);

    if (prev != hit)
    {
        if (prev)
        {
            torq::Component::SafePointer<torq::Component> sp (prev);
            auto me = [self buildMouseEventForComp:prev rootPt:rp mods:mods clicks:0];
            prev->mouseExit (me);
            if (sp.getComponent())
                torq::Component::notifyMouseListeners (sp.getComponent(), torq::Component::MouseListenerOp::exit, me);
            if (sp.getComponent()) sp->repaint();
        }
        peerState->hovered = hit;
        if (hit)
        {
            torq::Component::SafePointer<torq::Component> sh (hit);
            auto me = [self buildMouseEventForComp:hit rootPt:rp mods:mods clicks:0];
            hit->mouseEnter (me);
            if (sh.getComponent())
                torq::Component::notifyMouseListeners (sh.getComponent(), torq::Component::MouseListenerOp::enter, me);
            if (sh.getComponent()) sh->repaint();
        }
    }

    if (auto* cur = peerState->hovered.getComponent())
    {
        torq::Component::SafePointer<torq::Component> sc (cur);
        auto me = [self buildMouseEventForComp:cur rootPt:rp mods:mods clicks:0];
        cur->mouseMove (me);
        if (sc.getComponent())
            torq::Component::notifyMouseListeners (sc.getComponent(), torq::Component::MouseListenerOp::move, me);
        if (sc.getComponent())
            self.currentCursorType = torq::effectiveCursorFor (sc.getComponent()).type;
    }
    else
    {
        self.currentCursorType = torq::MouseCursor::NormalCursor;
    }
}

- (void) onHover:(UIHoverGestureRecognizer*)gr
{
    if (! peerState || ! peerState->root) return;
    if (gr.state == UIGestureRecognizerStateEnded || gr.state == UIGestureRecognizerStateCancelled)
    {
        if (auto* prev = peerState->hovered.getComponent())
        {
            torq::Component::SafePointer<torq::Component> sp (prev);
            auto me = [self buildMouseEventForComp:prev rootPt:{ 0.0f, 0.0f } mods:torq::ModifierKeys() clicks:0];
            peerState->hovered = nullptr;
            prev->mouseExit (me);
            if (sp.getComponent())
                torq::Component::notifyMouseListeners (sp.getComponent(), torq::Component::MouseListenerOp::exit, me);
        }
        self.currentCursorType = torq::MouseCursor::NormalCursor;
        return;
    }
    const CGPoint pt = [gr locationInView:self];
    [self updateHoverAt:pt modFlags:gr.modifierFlags];
}

- (void) onScroll:(UIPanGestureRecognizer*)gr
{
    if (! peerState || ! peerState->root) return;
    if (gr.state == UIGestureRecognizerStateBegan)
    {
        self.lastScrollTrans = CGPointZero;
        return;
    }
    if (gr.state != UIGestureRecognizerStateChanged) return;

    const CGPoint tr = [gr translationInView:self];
    const CGFloat dx = tr.x - self.lastScrollTrans.x;
    const CGFloat dy = tr.y - self.lastScrollTrans.y;
    self.lastScrollTrans = tr;
    if (std::abs (dx) < 1.0e-4 && std::abs (dy) < 1.0e-4) return;

    const CGPoint pt = [self toLogicalPoint:[gr locationInView:self]];
    const torq::Point<float> rp { static_cast<float> (pt.x), static_cast<float> (pt.y) };
    auto* hit = peerState->root->getComponentAt (static_cast<int> (pt.x), static_cast<int> (pt.y));
    if (! hit) hit = peerState->root;

    torq::MouseWheelDetails wd;
    constexpr float smoothScale = 1.0f / 100.0f;
    wd.deltaX = static_cast<float> (dx) * smoothScale;
    wd.deltaY = static_cast<float> (dy) * smoothScale;
    wd.isReversed = true;
    wd.isSmooth = true;
    wd.isInertial = false;

    torq::TooltipWindow::hideAllTooltips();
    const auto mods = torq::iosModsFromFlags (gr.modifierFlags);
    auto me = [self buildMouseEventForComp:hit rootPt:rp mods:mods clicks:0];
    torq::Component::SafePointer<torq::Component> sh (hit);
    hit->mouseWheelMove (me, wd);
    if (sh.getComponent())
        torq::Component::notifyMouseListeners (sh.getComponent(), torq::Component::MouseListenerOp::wheel, me, &wd);
    [self markDirty];
}

- (BOOL) gestureRecognizer:(UIGestureRecognizer*)gr shouldRecognizeSimultaneouslyWithGestureRecognizer:(UIGestureRecognizer*)other
{
    if ((gr == self.pinchGR && other == self.touchPanGR)
        || (gr == self.touchPanGR && other == self.pinchGR))
        return YES;
    return NO;
}

- (void) onTouchPan:(UIPanGestureRecognizer*)gr
{
    if (! peerState || ! peerState->root) return;
    if (gr.state == UIGestureRecognizerStateBegan)
    {
        torq::clearAllIosMouseGrabs();
        self.lastTouchPanTrans = CGPointZero;
        return;
    }
    if (gr.state != UIGestureRecognizerStateChanged) return;

    const CGPoint tr = [gr translationInView:self];
    const CGFloat fit = std::max<CGFloat> (0.25, self.logicalFitScale);
    const CGFloat dx = (tr.x - self.lastTouchPanTrans.x) / fit;
    const CGFloat dy = (tr.y - self.lastTouchPanTrans.y) / fit;
    self.lastTouchPanTrans = tr;
    if (std::abs (dx) < 1.0e-4 && std::abs (dy) < 1.0e-4) return;

    const CGPoint pt = [self toLogicalPoint:[gr locationInView:self]];
    const torq::Point<float> rp { static_cast<float> (pt.x), static_cast<float> (pt.y) };
    auto* hit = peerState->root->getComponentAt (static_cast<int> (pt.x), static_cast<int> (pt.y));
    if (! hit) hit = peerState->root;

    torq::MouseWheelDetails wd;
    constexpr float smoothScale = 1.0f / 110.0f;
    wd.deltaX = static_cast<float> (dx) * smoothScale;
    wd.deltaY = static_cast<float> (dy) * smoothScale;
    wd.isReversed = true;
    wd.isSmooth = true;
    wd.isInertial = false;

    torq::TooltipWindow::hideAllTooltips();
    const auto mods = torq::iosModsFromFlags (self.lastModFlags);
    auto me = [self buildMouseEventForComp:hit rootPt:rp mods:mods clicks:0];
    torq::Component::SafePointer<torq::Component> sh (hit);
    hit->mouseWheelMove (me, wd);
    if (sh.getComponent())
        torq::Component::notifyMouseListeners (sh.getComponent(), torq::Component::MouseListenerOp::wheel, me, &wd);
    [self markDirty];
}

- (void) onPinch:(UIPinchGestureRecognizer*)gr
{
    if (! peerState || ! peerState->root) return;
    if (gr.state == UIGestureRecognizerStateBegan)
    {
        torq::clearAllIosMouseGrabs();
        return;
    }
    if (gr.state != UIGestureRecognizerStateChanged) return;
    const CGFloat s = gr.scale;
    gr.scale = 1.0;
    if (s <= 0.0 || std::abs (s - 1.0) < 1.0e-4) return;
    const CGPoint pt = [self toLogicalPoint:[gr locationInView:self]];
    const torq::Point<float> rp { static_cast<float> (pt.x), static_cast<float> (pt.y) };
    auto* hit = peerState->root->getComponentAt (static_cast<int> (pt.x), static_cast<int> (pt.y));
    if (! hit) hit = peerState->root;
    auto me = [self buildMouseEventForComp:hit rootPt:rp mods:torq::iosModsFromFlags (self.lastModFlags) clicks:0];
    hit->mouseMagnify (me, static_cast<float> (s));
    [self markDirty];
}

- (void) onLongPress:(UILongPressGestureRecognizer*)gr
{
    if (! peerState || ! peerState->root) return;
    if (gr.state != UIGestureRecognizerStateBegan) return;

    torq::clearAllIosMouseGrabs();
    torq::triggerIosHaptic (1);

    const CGPoint rawPt = [gr locationInView:self];
    self.lastPointerPt = rawPt;
    const CGPoint pt = [self toLogicalPoint:rawPt];
    const torq::Point<float> rp { static_cast<float> (pt.x), static_cast<float> (pt.y) };
    auto* hit = peerState->root->getComponentAt (static_cast<int> (pt.x), static_cast<int> (pt.y));
    if (! hit) hit = peerState->root;

    torq::TooltipWindow::hideAllTooltips();
    torq::Component::SafePointer<torq::Component> sh (hit);
    const auto rightMods = torq::iosModsFromFlags (self.lastModFlags, false, true, false);
    auto downEv = [self buildMouseEventForComp:hit rootPt:rp mods:rightMods clicks:1];
    sh->mouseDown (downEv);
    if (sh.getComponent())
        torq::Component::notifyMouseListeners (sh.getComponent(), torq::Component::MouseListenerOp::down, downEv);
    if (sh.getComponent())
    {
        auto upEv = [self buildMouseEventForComp:sh.getComponent() rootPt:rp mods:rightMods clicks:1];
        sh->mouseUp (upEv);
        if (sh.getComponent())
            torq::Component::notifyMouseListeners (sh.getComponent(), torq::Component::MouseListenerOp::up, upEv);
    }
    if (sh.getComponent()) sh->repaint();
    [self markDirty];
}

- (void) touchesBegan:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event
{
    if (! peerState || ! peerState->root) return;
    if (self.floatingChrome && self.floatingChrome.superview)
        [self.floatingChrome.superview bringSubviewToFront:self.floatingChrome];
    torq::dismissTemporaryPeersExcept (peerState);

    UITouch* touch = [touches anyObject];
    if (! touch) return;

    // When a second direct finger lands, cancel any active single-finger press so 2-finger pan/pinch takes over cleanly
    if (event && event.allTouches.count >= 2 && touch.type == UITouchTypeDirect)
    {
        torq::clearAllIosMouseGrabs();
        [self markDirty];
        return;
    }

    const CGPoint rawPt = [touch locationInView:self];
    self.lastPointerPt = rawPt;
    const CGPoint pt = [self toLogicalPoint:rawPt];

    const UIKeyModifierFlags modFlags = event ? event.modifierFlags : 0;
    self.lastModFlags = modFlags;
    const UIEventButtonMask btnMask = event ? event.buttonMask : 0;
    const BOOL isRight = ((btnMask & UIEventButtonMaskSecondary) != 0)
                      || ((modFlags & UIKeyModifierControl) != 0);
    const BOOL isLeft = ! isRight;

    const torq::Point<float> rp { static_cast<float> (pt.x), static_cast<float> (pt.y) };
    auto* hit = peerState->root->getComponentAt (static_cast<int> (pt.x), static_cast<int> (pt.y));
    peerState->mouseGrab = hit;
    peerState->downRootPos = rp;
    peerState->downTime = torq::Time::getCurrentTime();
    peerState->dragged = false;
    torq::Component::pressedComponent() = hit;

    if (hit)
    {
        torq::Component::SafePointer<torq::Component> sh (hit);
        torq::Component* focusTarget = nullptr;
        for (auto* p = hit; p != nullptr; p = p->getParentComponent())
        {
            if (p->getWantsKeyboardFocus())
            {
                focusTarget = p;
                break;
            }
        }
        if (focusTarget != nullptr && focusTarget->getMouseClickGrabsKeyboardFocus())
        {
            focusTarget->grabKeyboardFocus();
            // Open software keyboard only if user tapped a TextEditor with a finger (not HW mouse)
            if (dynamic_cast<torq::TextEditor*> (focusTarget) != nullptr && touch.type == UITouchTypeDirect)
                [self becomeFirstResponder];
        }
        else if (auto* prev = torq::Component::getCurrentlyFocusedComponent())
        {
            prev->giveAwayKeyboardFocus();
        }

        if (! peerState || ! peerState->root || ! sh.getComponent()) return;
        const auto mods = torq::iosModsFromFlags (modFlags, isLeft, isRight, false);
        const int clicks = std::max<int> (1, static_cast<int> (touch.tapCount));
        auto me = [self buildMouseEventForComp:sh.getComponent() rootPt:rp mods:mods clicks:clicks];
        sh->mouseDown (me);
        if (sh.getComponent())
            torq::Component::notifyMouseListeners (sh.getComponent(), torq::Component::MouseListenerOp::down, me);
        if (peerState && clicks >= 2 && sh.getComponent() && peerState->mouseGrab.getComponent() == sh.getComponent())
        {
            sh->mouseDoubleClick (me);
            if (sh.getComponent())
                torq::Component::notifyMouseListeners (sh.getComponent(), torq::Component::MouseListenerOp::doubleClick, me);
        }
        if (sh.getComponent()) sh->repaint();
    }
    [self markDirty];
}

- (void) touchesMoved:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event
{
    if (! peerState || ! peerState->root) return;
    auto* target = peerState->mouseGrab.getComponent();
    if (! target) return;
    UITouch* touch = [touches anyObject];
    if (! touch) return;

    const CGPoint rawPt = [touch locationInView:self];
    self.lastPointerPt = rawPt;
    const CGPoint pt = [self toLogicalPoint:rawPt];
    const torq::Point<float> rp { static_cast<float> (pt.x), static_cast<float> (pt.y) };
    if (rp.getDistanceFrom (peerState->downRootPos) >= 3.0f)
        peerState->dragged = true;

    const UIKeyModifierFlags modFlags = event ? event.modifierFlags : self.lastModFlags;
    const UIEventButtonMask btnMask = event ? event.buttonMask : 0;
    const BOOL isRight = ((btnMask & UIEventButtonMaskSecondary) != 0);
    const auto mods = torq::iosModsFromFlags (modFlags, ! isRight, isRight, false);
    torq::Component::SafePointer<torq::Component> st (target);
    auto me = [self buildMouseEventForComp:target rootPt:rp mods:mods clicks:1];
    target->mouseDrag (me);
    if (st.getComponent())
        torq::Component::notifyMouseListeners (st.getComponent(), torq::Component::MouseListenerOp::drag, me);
    if (st.getComponent()) st->repaint();
    [self syncSoftwareKeyboard];
    [self markDirty];
}

- (void) finishTouches:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event
{
    if (! peerState || ! peerState->root) return;
    auto* target = peerState->mouseGrab.getComponent();
    peerState->mouseGrab = nullptr;
    torq::Component::pressedComponent() = nullptr;
    if (! target) return;

    UITouch* touch = [touches anyObject];
    const CGPoint rawPt = touch ? [touch locationInView:self] : self.lastPointerPt;
    const CGPoint pt = [self toLogicalPoint:rawPt];
    const torq::Point<float> rp { static_cast<float> (pt.x), static_cast<float> (pt.y) };
    const UIKeyModifierFlags modFlags = event ? event.modifierFlags : self.lastModFlags;
    const auto mods = torq::iosModsFromFlags (modFlags);

    torq::Component::SafePointer<torq::Component> st (target);
    auto me = [self buildMouseEventForComp:target rootPt:rp mods:mods clicks:1];
    target->mouseUp (me);
    if (st.getComponent())
        torq::Component::notifyMouseListeners (st.getComponent(), torq::Component::MouseListenerOp::up, me);
    if (st.getComponent()) st->repaint();
    [self syncSoftwareKeyboard];
    [self markDirty];
}

- (void) touchesEnded:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event     { [self finishTouches:touches withEvent:event]; }
- (void) touchesCancelled:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event { [self finishTouches:touches withEvent:event]; }

// Full hardware keyboard dispatch (Magic Keyboard / USB-C / Bluetooth keyboards)
- (BOOL) dispatchUiPress:(UIPress*)press isDown:(BOOL)isDown
{
    if (! peerState || ! peerState->root || ! press.key) return NO;
    torq::torq_wchar ch = 0;
    const int code = torq::iosKeyToTorq (press.key, ch);
    const auto mods = torq::iosModsFromFlags (press.key.modifierFlags);
    self.lastModFlags = press.key.modifierFlags;
    torq::ModifierKeys::setCurrentModifiers (mods);
    if (code == 0)
    {
        torq::Component::dispatchModifierKeysChangedToTree (peerState->root, mods);
        return NO;
    }

    torq::KeyPress::setKeyCurrentlyDown (code, isDown);
    if (ch >= 32 && ch < 127)
        torq::KeyPress::setKeyCurrentlyDown (static_cast<int> (ch), isDown);

    bool handled = false;
    if (isDown)
    {
        const torq::KeyPress kp (code, mods, ch);
        handled = torq::Component::dispatchKeyPressedToTree (peerState->root, kp);
        if (! handled && mods.isCommandDown() && mods.isShiftDown() && (code == '=' || code == '+'))
        {
            const torq::KeyPress unshifted ('=', mods.withoutFlags (torq::ModifierKeys::shiftModifier), '=');
            handled = torq::Component::dispatchKeyPressedToTree (peerState->root, unshifted);
        }
        if (! handled && mods.isShiftDown() && (code == '{' || code == '}'))
        {
            const int unshiftedCode = (code == '{') ? '[' : ']';
            const torq::KeyPress bracketKp (unshiftedCode, mods, static_cast<torq::torq_wchar> (unshiftedCode));
            handled = torq::Component::dispatchKeyPressedToTree (peerState->root, bracketKp);
        }
        if (peerState && peerState->root)
            torq::Component::dispatchKeyStateChangedToTree (peerState->root, true);
    }
    else
    {
        if (peerState && peerState->root)
            torq::Component::dispatchKeyStateChangedToTree (peerState->root, false);
    }
    [self markDirty];
    return handled ? YES : NO;
}

- (void) pressesBegan:(NSSet<UIPress*>*)presses withEvent:(UIPressesEvent*)event
{
    BOOL anyHandled = NO;
    for (UIPress* p in presses)
        if ([self dispatchUiPress:p isDown:YES])
            anyHandled = YES;
    if (! anyHandled)
        [super pressesBegan:presses withEvent:event];
}

- (void) pressesEnded:(NSSet<UIPress*>*)presses withEvent:(UIPressesEvent*)event
{
    for (UIPress* p in presses)
        [self dispatchUiPress:p isDown:NO];
    [super pressesEnded:presses withEvent:event];
}

- (void) pressesCancelled:(NSSet<UIPress*>*)presses withEvent:(UIPressesEvent*)event
{
    for (UIPress* p in presses)
        [self dispatchUiPress:p isDown:NO];
    [super pressesCancelled:presses withEvent:event];
}

@end

//==============================================================================
// Hardware Console In-Canvas PopupMenu Overlay (supports unlimited nested submenus on iPadOS)
@interface TorqIosPopupOverlay : UIView
{
@public
    torq::PopupMenu rootMenu;
    std::function<void (int)> completion;
}
@property (nonatomic, strong) NSMutableArray<UIView*>* panels;
@property (nonatomic, assign) CGPoint anchorPt;
- (void) openSubmenu:(const torq::PopupMenu*)sub atLevel:(NSInteger)level anchorRect:(CGRect)rect;
- (void) dismissWithId:(int)chosenId action:(std::function<void()>)action cmdMgr:(torq::ApplicationCommandManager*)mgr cmdId:(torq::CommandID)cid;
@end

@interface TorqIosMenuItemButton : UIButton
{
@public
    torq::PopupMenu::Item itemCopy;
}
@property (nonatomic, assign) NSInteger level;
@property (nonatomic, weak) TorqIosPopupOverlay* overlay;
@end

@implementation TorqIosMenuItemButton
@end

@implementation TorqIosPopupOverlay

- (instancetype) initWithFrame:(CGRect)frame menu:(const torq::PopupMenu&)menu anchor:(CGPoint)pt completion:(std::function<void (int)>)cb
{
    self = [super initWithFrame:frame];
    if (self)
    {
        rootMenu = menu;
        completion = std::move (cb);
        self.anchorPt = pt;
        self.panels = [NSMutableArray array];
        self.backgroundColor = [UIColor colorWithWhite:0.0 alpha:0.01];
        [self openSubmenu:&rootMenu atLevel:0 anchorRect:CGRectMake (pt.x, pt.y, 1, 1)];
    }
    return self;
}

- (void) touchesBegan:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event
{
    (void) event;
    UITouch* t = [touches anyObject];
    if (! t) return;
    const CGPoint p = [t locationInView:self];
    for (UIView* panel in self.panels)
        if (CGRectContainsPoint (panel.frame, p))
            return;
    [self dismissWithId:0 action:nullptr cmdMgr:nullptr cmdId:0];
}

- (BOOL) canBecomeFirstResponder { return YES; }

- (void) pressesBegan:(NSSet<UIPress*>*)presses withEvent:(UIPressesEvent*)event
{
    for (UIPress* p in presses)
    {
        if (p.key && p.key.keyCode == UIKeyboardHIDUsageKeyboardEscape)
        {
            [self dismissWithId:0 action:nullptr cmdMgr:nullptr cmdId:0];
            return;
        }
    }
    [super pressesBegan:presses withEvent:event];
}

- (void) openSubmenu:(const torq::PopupMenu*)sub atLevel:(NSInteger)level anchorRect:(CGRect)rect
{
    if (! sub) return;
    while (static_cast<NSInteger> (self.panels.count) > level)
    {
        UIView* old = [self.panels lastObject];
        [old removeFromSuperview];
        [self.panels removeLastObject];
    }

    const auto& items = sub->getItems();
    const bool compactPhone = self.bounds.size.width < 520.0;
    const CGFloat rowH = compactPhone ? 34.0 : 28.0;
    const CGFloat sepH = 9.0;
    const CGFloat pad = 6.0;
    CGFloat maxW = compactPhone ? 200.0 : 210.0;
    CGFloat totalH = pad * 2.0;

    UIFont* itemFont = [UIFont systemFontOfSize:(compactPhone ? 14.0 : 13.0) weight:UIFontWeightRegular];
    UIFont* hdrFont  = [UIFont systemFontOfSize:11.0 weight:UIFontWeightBold];

    const CGFloat maxAllowedW = std::max<CGFloat> (180.0, self.bounds.size.width - 20.0);
    for (const auto& it : items)
    {
        if (it.isSeparator) { totalH += sepH; continue; }
        totalH += rowH;
        NSString* title = torq::toNS (it.text);
        const CGSize sz = [title sizeWithAttributes:@{ NSFontAttributeName: it.isSectionHeader ? hdrFont : itemFont }];
        maxW = std::max<CGFloat> (maxW, std::min<CGFloat> (std::min<CGFloat> (360.0, maxAllowedW), sz.width + 64.0));
    }

    const CGFloat maxH = std::max<CGFloat> (120.0, self.bounds.size.height - 24.0);
    const CGFloat panelH = std::min (totalH, maxH);

    CGFloat px = (level == 0) ? rect.origin.x : CGRectGetMaxX (rect) - 2.0;
    CGFloat py = (level == 0) ? CGRectGetMaxY (rect) : rect.origin.y - pad;
    if (px + maxW > self.bounds.size.width - 8.0)
        px = (level == 0) ? std::max<CGFloat> (8.0, self.bounds.size.width - maxW - 8.0)
                          : std::max<CGFloat> (8.0, rect.origin.x - maxW + 2.0);
    if (py + panelH > self.bounds.size.height - 8.0)
        py = std::max<CGFloat> (8.0, self.bounds.size.height - panelH - 8.0);

    UIView* panel = [[UIView alloc] initWithFrame:CGRectMake (px, py, maxW, panelH)];
    panel.backgroundColor = [UIColor colorWithRed:0.12 green:0.14 blue:0.18 alpha:0.98];
    panel.layer.cornerRadius = 8.0;
    panel.layer.borderWidth = 1.0;
    panel.layer.borderColor = [UIColor colorWithRed:0.26 green:0.30 blue:0.38 alpha:1.0].CGColor;
    panel.layer.shadowColor = [UIColor blackColor].CGColor;
    panel.layer.shadowOpacity = 0.55f;
    panel.layer.shadowRadius = 14.0;
    panel.layer.shadowOffset = CGSizeMake (0.0, 6.0);

    UIScrollView* scroll = [[UIScrollView alloc] initWithFrame:panel.bounds];
    scroll.contentSize = CGSizeMake (maxW, totalH);
    scroll.layer.cornerRadius = 8.0;
    scroll.clipsToBounds = YES;
    [panel addSubview:scroll];

    CGFloat y = pad;
    for (const auto& it : items)
    {
        if (it.isSeparator)
        {
            UIView* sep = [[UIView alloc] initWithFrame:CGRectMake (10, y + 4.0, maxW - 20.0, 1.0)];
            sep.backgroundColor = [UIColor colorWithWhite:1.0 alpha:0.10];
            [scroll addSubview:sep];
            y += sepH;
            continue;
        }
        if (it.isSectionHeader)
        {
            UILabel* lbl = [[UILabel alloc] initWithFrame:CGRectMake (14, y, maxW - 28.0, rowH)];
            lbl.text = [torq::toNS (it.text) uppercaseString];
            lbl.font = hdrFont;
            lbl.textColor = [UIColor colorWithRed:1.0 green:0.42 blue:0.18 alpha:0.95];
            [scroll addSubview:lbl];
            y += rowH;
            continue;
        }

        TorqIosMenuItemButton* btn = [TorqIosMenuItemButton buttonWithType:UIButtonTypeCustom];
        btn.frame = CGRectMake (4, y, maxW - 8.0, rowH);
        btn.layer.cornerRadius = 5.0;
        btn->itemCopy = it;
        btn.level = level;
        btn.overlay = self;
        btn.enabled = it.isEnabled;

        NSString* prefix = it.isTicked ? @"✓ " : @"   ";
        NSString* suffix = it.subMenu ? @"  ▸" : @"";
        [btn setTitle:[NSString stringWithFormat:@"%@%@%@", prefix, torq::toNS (it.text), suffix] forState:UIControlStateNormal];
        btn.contentHorizontalAlignment = UIControlContentHorizontalAlignmentLeft;
        btn.contentEdgeInsets = UIEdgeInsetsMake (0, 8, 0, 8);
        btn.titleLabel.font = itemFont;
        btn.titleLabel.lineBreakMode = NSLineBreakByTruncatingTail;
        UIColor* textCol = it.isEnabled ? [UIColor colorWithWhite:0.94 alpha:1.0] : [UIColor colorWithWhite:0.50 alpha:1.0];
        [btn setTitleColor:textCol forState:UIControlStateNormal];

        [btn addTarget:self action:@selector (onItemTap:) forControlEvents:UIControlEventTouchUpInside];
        UIHoverGestureRecognizer* hov = [[UIHoverGestureRecognizer alloc] initWithTarget:self action:@selector (onItemHover:)];
        [btn addGestureRecognizer:hov];
        [scroll addSubview:btn];
        y += rowH;
    }

    [self addSubview:panel];
    [self.panels addObject:panel];
    [self becomeFirstResponder];
}

- (void) onItemHover:(UIHoverGestureRecognizer*)gr
{
    TorqIosMenuItemButton* btn = (TorqIosMenuItemButton*) gr.view;
    if (! [btn isKindOfClass:[TorqIosMenuItemButton class]]) return;
    const BOOL entered = (gr.state == UIGestureRecognizerStateBegan || gr.state == UIGestureRecognizerStateChanged);
    btn.backgroundColor = (entered && btn.enabled)
        ? [UIColor colorWithRed:1.0 green:0.36 blue:0.12 alpha:0.28]
        : [UIColor clearColor];
    if (entered && btn->itemCopy.subMenu)
    {
        const CGRect r = [btn convertRect:btn.bounds toView:self];
        [self openSubmenu:btn->itemCopy.subMenu.get() atLevel:(btn.level + 1) anchorRect:r];
    }
}

- (void) onItemTap:(TorqIosMenuItemButton*)btn
{
    if (! btn->itemCopy.isEnabled) return;
    if (btn->itemCopy.subMenu)
    {
        const CGRect r = [btn convertRect:btn.bounds toView:self];
        [self openSubmenu:btn->itemCopy.subMenu.get() atLevel:(btn.level + 1) anchorRect:r];
        return;
    }
    [self dismissWithId:btn->itemCopy.itemID
                 action:btn->itemCopy.action
                 cmdMgr:btn->itemCopy.commandManager
                  cmdId:btn->itemCopy.commandId];
}

- (void) dismissWithId:(int)chosenId action:(std::function<void()>)action cmdMgr:(torq::ApplicationCommandManager*)mgr cmdId:(torq::CommandID)cid
{
    auto cb = std::move (completion);
    completion = nullptr;
    [self removeFromSuperview];
    torq::clearAllIosMouseGrabs();
    if (chosenId != 0)
    {
        if (action) action();
        else if (mgr && cid != 0) mgr->invokeDirectly (cid, true);
    }
    if (cb) cb (chosenId);
}

@end

//==============================================================================
// Root UIViewController & 120 Hz ProMotion DisplayLink + UIMenuBuilder AppDelegate
@interface TorqIosRootViewController : UIViewController
@property (nonatomic, strong) UIView* desktopStage;
@property (nonatomic, assign) CGSize lastStageSize;
- (void) syncStageLayout:(BOOL)forceRepaint;
@end

@implementation TorqIosRootViewController

- (void) viewDidLoad
{
    [super viewDidLoad];
    self.view.backgroundColor = [UIColor colorWithRed:0.07 green:0.08 blue:0.10 alpha:1.0];
    self.desktopStage = [[UIView alloc] initWithFrame:self.view.bounds];
    self.desktopStage.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
    [self.view addSubview:self.desktopStage];
    self.lastStageSize = CGSizeZero;
}

- (UIStatusBarStyle) preferredStatusBarStyle { return UIStatusBarStyleLightContent; }
- (BOOL) prefersHomeIndicatorAutoHidden { return YES; }

- (void) syncStageLayout:(BOOL)forceRepaint
{
    const CGRect safe = self.view.safeAreaLayoutGuide.layoutFrame;
    const CGRect stageRect = (safe.size.width > 100.0 && safe.size.height > 100.0) ? safe : self.view.bounds;
    const BOOL sizeChanged = (std::abs (stageRect.size.width - self.lastStageSize.width) > 2.0
                              || std::abs (stageRect.size.height - self.lastStageSize.height) > 2.0);
    self.desktopStage.frame = stageRect;
    self.lastStageSize = stageRect.size;

    if (sizeChanged)
    {
        for (UIView* sub in [self.desktopStage.subviews copy])
            if ([sub isKindOfClass:[TorqIosPopupOverlay class]])
                [sub removeFromSuperview];
        torq::clearAllIosMouseGrabs();
    }

    if (self.view.window && self.view.window.screen)
    {
        const CGFloat sc = self.view.window.screen.scale;
        if (sc > 0.0)
            for (auto* st : torq::activeIosPeerStates())
                if (st && st->ownerPeer)
                    st->ownerPeer->setPlatformScaleFactor (sc);
    }

    torq::Desktop::getInstance().refreshPlatformDisplays();
    for (UIView* sub in self.desktopStage.subviews)
    {
        if ([sub isKindOfClass:[TorqIosMetalView class]])
        {
            TorqIosMetalView* mv = (TorqIosMetalView*) sub;
            if (mv->peerState && mv->peerState->isPrimaryWindow)
            {
                mv.frame = self.desktopStage.bounds;
                [mv layoutSubviews];
                if (forceRepaint || sizeChanged)
                    [mv presentIfNeeded];
            }
        }
        else if ([sub isKindOfClass:[TorqIosFloatingChrome class]])
        {
            TorqIosFloatingChrome* fc = (TorqIosFloatingChrome*) sub;
            if (fc->peerState && fc->peerState->ownerPeer && fc->peerState->root)
            {
                fc->peerState->ownerPeer->setBounds (fc->peerState->root->getBounds());
                if (forceRepaint || sizeChanged)
                    [fc.contentView presentIfNeeded];
            }
        }
    }
}

- (void) viewDidLayoutSubviews
{
    [super viewDidLayoutSubviews];
    [self syncStageLayout:NO];
}

- (void) viewSafeAreaInsetsDidChange
{
    [super viewSafeAreaInsetsDidChange];
    [self syncStageLayout:YES];
}

- (void) viewWillTransitionToSize:(CGSize)size withTransitionCoordinator:(id<UIViewControllerTransitionCoordinator>)coordinator
{
    [super viewWillTransitionToSize:size withTransitionCoordinator:coordinator];
    [coordinator animateAlongsideTransition:^(id<UIViewControllerTransitionCoordinatorContext>) {
        [self syncStageLayout:YES];
    } completion:^(id<UIViewControllerTransitionCoordinatorContext>) {
        [self syncStageLayout:YES];
    }];
}

@end

namespace torq
{
namespace
{
    TorqIosRootViewController* gRootVC = nil;
    std::function<std::unique_ptr<TorqApplication>()> gIosAppFactory;
    std::unique_ptr<TorqApplication> gIosApp;
    String gIosLaunchCmdLine;

    void dismissTemporaryPeersExcept (IosPeerState* keep) noexcept
    {
        for (auto* st : activeIosPeerStates())
        {
            if (st && st != keep && st->isTemporary && st->root)
            {
                st->root->setVisible (false);
                if (auto* cb = dynamic_cast<CallOutBox*> (st->root))
                    cb->dismiss();
            }
        }
    }

    UIMenu* buildIosUIMenu (const PopupMenu& pm, NSString* title, int topIdx, MenuBarModel* model)
    {
        NSMutableArray<UIMenuElement*>* elements = [NSMutableArray array];
        NSMutableArray<UIMenuElement*>* currentGroup = [NSMutableArray array];

        auto flushGroup = [&] {
            if (currentGroup.count > 0)
            {
                UIMenu* inlineGroup = [UIMenu menuWithTitle:@""
                                                      image:nil
                                                 identifier:nil
                                                    options:UIMenuOptionsDisplayInline
                                                   children:[currentGroup copy]];
                [elements addObject:inlineGroup];
                [currentGroup removeAllObjects];
            }
        };

        for (const auto& it : pm.getItems())
        {
            if (it.isSeparator)
            {
                flushGroup();
                continue;
            }
            if (it.isSectionHeader)
            {
                flushGroup();
                continue;
            }
            NSString* itemTitle = toNS (it.text);
            if (it.subMenu)
            {
                UIMenu* sub = buildIosUIMenu (*it.subMenu, itemTitle, topIdx, model);
                [currentGroup addObject:sub];
                continue;
            }

            const int itemId = it.itemID;
            auto actionCopy = it.action;
            auto* cmdMgr = it.commandManager;
            const CommandID cmdId = it.commandId;
            UIAction* act = [UIAction actionWithTitle:itemTitle
                                                image:nil
                                           identifier:nil
                                              handler:^(__kindof UIAction* /*a*/) {
                if (actionCopy) actionCopy();
                else if (cmdMgr && cmdId != 0) cmdMgr->invokeDirectly (cmdId, true);
                else if (model && topIdx >= 0) model->menuItemSelected (itemId, topIdx);
            }];
            if (! it.isEnabled) act.attributes = UIMenuElementAttributesDisabled;
            if (it.isTicked)    act.state = UIMenuElementStateOn;
            [currentGroup addObject:act];
        }
        flushGroup();
        return [UIMenu menuWithTitle:(title != nil ? title : @"") children:elements];
    }

    class TorqIosPeer final : public ComponentPeer
    {
    public:
        TorqIosPeer (Component& owner, int styleFlags)
        {
            state = std::make_unique<IosPeerState>();
            state->root = &owner;
            state->ownerPeer = this;
            state->styleFlags = styleFlags;
            state->isTemporary = (styleFlags & windowIsTemporary) != 0;
            state->allowTransparency = (styleFlags & windowIsSemiTransparent) != 0;
            state->isPrimaryWindow = (activeIosPeerStates().empty() && ! state->isTemporary);
            activeIosPeerStates().push_back (state.get());

            @autoreleasepool
            {
                UIView* stage = gRootVC ? gRootVC.desktopStage : activeMainWindow().rootViewController.view;
                const CGFloat scale = (stage.window && stage.window.screen) ? stage.window.screen.scale : UIScreen.mainScreen.scale;
                setPlatformScaleFactor (scale > 0.0 ? scale : 2.0);

                if (state->isPrimaryWindow)
                {
                    const CGRect b = stage ? stage.bounds : UIScreen.mainScreen.bounds;
                    metalView = [[TorqIosMetalView alloc] initWithFrame:b];
                    metalView->peerState = state.get();
                    metalView.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
                    if (stage) [stage addSubview:metalView];
                    setNativeHandle ((__bridge void*) metalView);

                    const int w = std::max (1, static_cast<int> (std::lround (b.size.width)));
                    const int h = std::max (1, static_cast<int> (std::lround (b.size.height)));
                    state->inNativeResize = true;
                    owner.setBounds (0, 0, w, h);
                    state->inNativeResize = false;
                }
                else
                {
                    const bool hasBar = (styleFlags & windowHasTitleBar) != 0 && ! state->isTemporary;
                    const bool canResize = (styleFlags & windowIsResizable) != 0 && ! state->isTemporary;
                    const int w = jmax (160, owner.getWidth() > 0 ? owner.getWidth() : 640);
                    const int h = jmax (100, owner.getHeight() > 0 ? owner.getHeight() : 420);
                    const CGFloat barH = hasBar ? 30.0 : 0.0;

                    chrome = [[TorqIosFloatingChrome alloc] initWithFrame:CGRectMake (16, 16, w, h + barH)
                                                              hasTitleBar:hasBar
                                                                resizable:canResize];
                    chrome->peerState = state.get();
                    chrome.contentView->peerState = state.get();
                    metalView = chrome.contentView;
                    if (stage) [stage addSubview:chrome];
                    setNativeHandle ((__bridge void*) metalView);
                    fitFloatingToStage (stage, owner.getX(), owner.getY(), w, h);
                }
            }
        }

        void fitFloatingToStage (UIView* stage, int reqX, int reqY, int reqW, int reqH)
        {
            if (! chrome || ! state || ! state->root) return;
            const CGRect sb = stage ? stage.bounds : UIScreen.mainScreen.bounds;
            const CGFloat barH = chrome.hasTitleBar ? 30.0 : 0.0;
            const CGFloat margin = (sb.size.width < 520.0) ? 8.0 : 16.0;
            const CGFloat maxW = std::max<CGFloat> (240.0, sb.size.width - margin);
            const CGFloat maxH = std::max<CGFloat> (180.0, sb.size.height - margin - barH);

            int logicalW = jmax (120, reqW > 0 ? reqW : preferredW);
            int logicalH = jmax (80, reqH > 0 ? reqH : preferredH);

            // Reflow resizable windows cleanly at 1.0x native scale whenever their min size fits the stage
            // (Settings, Plug-ins, User Guide, Sound Library, Ask Torq); keep proportional fitScale for
            // fixed-size or wide hardware-console windows (Torqwave Synth, Basic Drums, Parametric EQ).
            const bool canReflowWidth  = chrome.isResizable && (minLimW <= 0 || minLimW <= static_cast<int> (std::floor (maxW)));
            const bool canReflowHeight = chrome.isResizable && (minLimH <= 0 || minLimH <= static_cast<int> (std::floor (maxH)));
            if (chrome.isResizable && canReflowWidth && canReflowHeight)
            {
                int targetW = std::min (std::max (logicalW, preferredW), static_cast<int> (std::floor (maxW)));
                int targetH = std::min (std::max (logicalH, preferredH), static_cast<int> (std::floor (maxH)));
                if (minLimW > 0) targetW = std::max (minLimW, targetW);
                if (minLimH > 0) targetH = std::max (minLimH, targetH);
                if (targetW != state->root->getWidth() || targetH != state->root->getHeight())
                {
                    state->inNativeResize = true;
                    state->root->setBounds (state->root->getX(), state->root->getY(), targetW, targetH);
                    state->inNativeResize = false;
                }
                logicalW = jmax (120, state->root->getWidth());
                logicalH = jmax (80, state->root->getHeight());
            }

            const CGFloat scaleX = (logicalW > maxW) ? (maxW / static_cast<CGFloat> (logicalW)) : 1.0;
            const CGFloat scaleY = (logicalH > maxH) ? (maxH / static_cast<CGFloat> (logicalH)) : 1.0;
            const CGFloat fitScale = std::min<CGFloat> (1.0, std::min (scaleX, scaleY));
            const CGFloat visW = std::round (static_cast<CGFloat> (logicalW) * fitScale);
            const CGFloat visH = std::round (static_cast<CGFloat> (logicalH) * fitScale);

            const CGFloat pad = margin * 0.5;
            CGFloat x = static_cast<CGFloat> (reqX);
            CGFloat y = static_cast<CGFloat> (reqY);
            if ((x <= 0 && y <= 0) || (x + visW > sb.size.width - pad) || (y + visH + barH > sb.size.height - pad))
            {
                x = std::max<CGFloat> (pad, (sb.size.width - visW) * 0.5);
                y = std::max<CGFloat> (pad, (sb.size.height - (visH + barH)) * 0.5);
            }
            x = std::clamp<CGFloat> (x, pad, std::max<CGFloat> (pad, sb.size.width - visW - pad));
            y = std::clamp<CGFloat> (y, pad, std::max<CGFloat> (pad, sb.size.height - (visH + barH) - pad));

            chrome.contentView.logicalFitScale = fitScale;
            chrome.frame = CGRectMake (x, y, visW, visH + barH);
            [chrome layoutSubviews];
            [chrome syncThemeWithComponent:state->root];
        }

        ~TorqIosPeer() override
        {
            auto& list = activeIosPeerStates();
            list.erase (std::remove (list.begin(), list.end(), state.get()), list.end());
            @autoreleasepool
            {
                if (metalView)
                {
                    metalView->peerState = nullptr;
                    if (! chrome) [metalView removeFromSuperview];
                    metalView = nil;
                }
                if (chrome)
                {
                    chrome->peerState = nullptr;
                    [chrome removeFromSuperview];
                    chrome = nil;
                }
            }
            setNativeHandle (nullptr);
        }

        void setBounds (Rectangle<int> b) override
        {
            if (state->inNativeResize) return;
            @autoreleasepool
            {
                if (chrome)
                {
                    if (b.getWidth() > 0 && preferredW == 0)  preferredW = b.getWidth();
                    if (b.getHeight() > 0 && preferredH == 0) preferredH = b.getHeight();
                    if (b.getWidth() > preferredW)  preferredW = b.getWidth();
                    if (b.getHeight() > preferredH) preferredH = b.getHeight();
                    UIView* stage = chrome.superview ? chrome.superview : (gRootVC ? gRootVC.desktopStage : activeMainWindow().rootViewController.view);
                    fitFloatingToStage (stage, b.getX(), b.getY(), b.getWidth(), b.getHeight());
                }
                else if (metalView && ! state->isPrimaryWindow)
                {
                    metalView.frame = CGRectMake (b.getX(), b.getY(), jmax (1, b.getWidth()), jmax (1, b.getHeight()));
                }
                if (metalView) [metalView markDirty];
            }
        }

        void setResizable (bool r) override
        {
            @autoreleasepool
            {
                if (chrome)
                {
                    chrome.isResizable = r ? YES : NO;
                    if (chrome.resizeHandle) chrome.resizeHandle.hidden = ! r;
                    UIView* stage = chrome.superview ? chrome.superview : (gRootVC ? gRootVC.desktopStage : activeMainWindow().rootViewController.view);
                    if (state && state->root)
                        fitFloatingToStage (stage, state->root->getX(), state->root->getY(), state->root->getWidth(), state->root->getHeight());
                }
            }
        }

        void setResizeLimits (int minW, int minH, int, int) override
        {
            minLimW = minW;
            minLimH = minH;
            @autoreleasepool
            {
                if (chrome && state && state->root)
                {
                    UIView* stage = chrome.superview ? chrome.superview : (gRootVC ? gRootVC.desktopStage : activeMainWindow().rootViewController.view);
                    fitFloatingToStage (stage, state->root->getX(), state->root->getY(), state->root->getWidth(), state->root->getHeight());
                }
            }
        }

        void setVisible (bool v) override
        {
            @autoreleasepool
            {
                if (chrome) chrome.hidden = ! v;
                else if (metalView) metalView.hidden = ! v;
                if (v && metalView)
                {
                    [metalView markDirty];
                    [metalView presentIfNeeded];
                }
            }
        }

        void setTitle (const String& t) override
        {
            @autoreleasepool
            {
                if (chrome && chrome.titleLabel)
                    chrome.titleLabel.text = toNS (t);
            }
        }

        void toFront (bool makeActive) override
        {
            @autoreleasepool
            {
                if (chrome && chrome.superview)
                    [chrome.superview bringSubviewToFront:chrome];
                if (makeActive && metalView && state->isPrimaryWindow)
                    [metalView becomeFirstResponder];
                if (metalView)
                {
                    [metalView markDirty];
                    [metalView presentIfNeeded];
                }
            }
        }

        void repaint() override
        {
            if (metalView) [metalView markDirty];
        }

        void setMouseCursor (const MouseCursor& c) override
        {
            if (metalView) metalView.currentCursorType = c.type;
        }

        TorqIosMetalView* view() const noexcept { return metalView; }

    private:
        std::unique_ptr<IosPeerState> state;
        TorqIosMetalView* metalView = nil;
        TorqIosFloatingChrome* chrome = nil;
        int minLimW = 0, minLimH = 0;
        int preferredW = 0, preferredH = 0;
    };
}
} // namespace torq

@interface TorqIosSceneDelegate : UIResponder <UIWindowSceneDelegate>
@property (nonatomic, strong) UIWindow* window;
@property (nonatomic, strong) CADisplayLink* displayLink;
@property (nonatomic, weak) UIScreen* displayLinkScreen;
- (void) attachDisplayLinkForScene:(UIWindowScene*)windowScene;
- (void) syncSceneGeometry:(UIWindowScene*)windowScene;
@end

@implementation TorqIosSceneDelegate

- (void) attachDisplayLinkForScene:(UIWindowScene*)windowScene
{
    UIScreen* targetScreen = windowScene ? windowScene.screen : UIScreen.mainScreen;
    if (self.displayLink && self.displayLinkScreen == targetScreen)
        return;

    if (self.displayLink)
    {
        [self.displayLink invalidate];
        self.displayLink = nil;
    }

    // Bind ProMotion CADisplayLink to the active windowScene (iOS 27+) so folding/unfolding
    // between iPhone Duo's outer cover display and inner dual-screen stays synced.
    CADisplayLink* link = nil;
   #if defined(__IPHONE_27_0) && __IPHONE_OS_VERSION_MAX_ALLOWED >= __IPHONE_27_0
    if (@available (iOS 27.0, *))
    {
        if (windowScene && [windowScene respondsToSelector:@selector (displayLinkWithTarget:selector:)])
            link = [windowScene displayLinkWithTarget:self selector:@selector (onFrame:)];
    }
   #endif
    if (! link)
        link = [CADisplayLink displayLinkWithTarget:self selector:@selector (onFrame:)];

    if (@available (iOS 15.0, *))
        link.preferredFrameRateRange = CAFrameRateRangeMake (60, 120, 120);
    [link addToRunLoop:[NSRunLoop mainRunLoop] forMode:NSRunLoopCommonModes];
    self.displayLink = link;
    self.displayLinkScreen = targetScreen;
}

- (void) syncSceneGeometry:(UIWindowScene*)windowScene
{
    [self attachDisplayLinkForScene:windowScene];
    if (windowScene && windowScene.screen && windowScene.screen.scale > 0.0)
        for (auto* st : torq::activeIosPeerStates())
            if (st && st->ownerPeer)
                st->ownerPeer->setPlatformScaleFactor (windowScene.screen.scale);

    if (self.window)
    {
        [self.window setNeedsLayout];
        [self.window layoutIfNeeded];
    }
    if (torq::gRootVC)
        [torq::gRootVC syncStageLayout:YES];

    for (auto* st : torq::activeIosPeerStates())
    {
        if (st && st->ownerPeer && st->ownerPeer->getNativeHandle())
        {
            TorqIosMetalView* mv = (__bridge TorqIosMetalView*) st->ownerPeer->getNativeHandle();
            [mv markDirty];
            [mv presentIfNeeded];
        }
    }
}

- (void) scene:(UIScene*)scene willConnectToSession:(UISceneSession*)session options:(UISceneConnectionOptions*)connectionOptions
{
    (void) session;
    if (! [scene isKindOfClass:[UIWindowScene class]])
        return;

    UIWindowScene* windowScene = (UIWindowScene*) scene;
    torq::MessageManager::getInstance()->setCurrentThreadAsMessageThread();
    torq::iosGuiActive() = true;

    self.window = [[UIWindow alloc] initWithWindowScene:windowScene];
    torq::gRootVC = [[TorqIosRootViewController alloc] init];
    self.window.rootViewController = torq::gRootVC;
    [self.window makeKeyAndVisible];
    [torq::gRootVC loadViewIfNeeded];
    [self.window layoutIfNeeded];
    torq::Desktop::getInstance().refreshPlatformDisplays();

    if (! torq::gIosApp && torq::gIosAppFactory)
    {
        tq::MessageLoop::instance().resetQuit();
        torq::gIosApp = torq::gIosAppFactory();
        if (torq::gIosApp)
        {
            struct AppAccess : torq::TorqApplication { static torq::TorqApplication*& slot() noexcept { return activeInstance(); } };
            AppAccess::slot() = torq::gIosApp.get();
            torq::gIosApp->initialise (torq::gIosLaunchCmdLine);
        }
    }

    if (connectionOptions.URLContexts.count > 0)
        [self scene:scene openURLContexts:connectionOptions.URLContexts];

    [self attachDisplayLinkForScene:windowScene];
}

#if defined(__IPHONE_26_0) && __IPHONE_OS_VERSION_MAX_ALLOWED >= __IPHONE_26_0
- (void) windowScene:(UIWindowScene*)windowScene didUpdateEffectiveGeometry:(UIWindowSceneGeometry*)previousEffectiveGeometry
{
    (void) previousEffectiveGeometry;
    [self syncSceneGeometry:windowScene];
}
#endif

- (void) windowScene:(UIWindowScene*)windowScene
    didUpdateCoordinateSpace:(id<UICoordinateSpace>)previousCoordinateSpace
        interfaceOrientation:(UIInterfaceOrientation)previousInterfaceOrientation
             traitCollection:(UITraitCollection*)previousTraitCollection
{
    (void) previousCoordinateSpace; (void) previousInterfaceOrientation; (void) previousTraitCollection;
    [self syncSceneGeometry:windowScene];
}

#if defined(__IPHONE_27_0) && __IPHONE_OS_VERSION_MAX_ALLOWED >= __IPHONE_27_0
- (UIInterfaceOrientationMask) supportedInterfaceOrientationsForWindowScene:(UIWindowScene*)windowScene
{
    if (@available (iOS 26.0, *))
    {
        const CGRect b = windowScene.effectiveGeometry.coordinateSpace.bounds;
        if (std::min (b.size.width, b.size.height) >= 600.0)
            return UIInterfaceOrientationMaskAll;
    }
    return UIInterfaceOrientationMaskAllButUpsideDown;
}
#endif

- (void) onFrame:(CADisplayLink*)link
{
    (void) link;
    tq::MessageLoop::instance().runUntil (0);
    for (auto* st : torq::activeIosPeerStates())
    {
        if (st && st->ownerPeer && st->ownerPeer->getNativeHandle())
        {
            TorqIosMetalView* mv = (__bridge TorqIosMetalView*) st->ownerPeer->getNativeHandle();
            [mv syncSoftwareKeyboard];
            [mv presentIfNeeded];
        }
    }
}

- (void) scene:(UIScene*)scene openURLContexts:(NSSet<UIOpenURLContext*>*)URLContexts
{
    (void) scene;
    for (UIOpenURLContext* ctx in URLContexts)
    {
        NSURL* url = ctx.URL;
        if (! url) continue;
        if ([url startAccessingSecurityScopedResource])
            [torq::activeSecurityScopedUrls() addObject:url];
        if (torq::gIosApp && url.path)
            torq::gIosApp->anotherInstanceStarted (torq::fromNS (url.path).quoted());
    }
}

- (void) sceneDidBecomeActive:(UIScene*)scene
{
    if ([scene isKindOfClass:[UIWindowScene class]])
        [self syncSceneGeometry:(UIWindowScene*) scene];
    if (self.displayLink)
        self.displayLink.paused = NO;
    for (auto* st : torq::activeIosPeerStates())
        if (st && st->ownerPeer && st->ownerPeer->getNativeHandle())
            [(__bridge TorqIosMetalView*) st->ownerPeer->getNativeHandle() markDirty];
}

- (void) sceneDidDisconnect:(UIScene*)scene
{
    (void) scene;
    [self.displayLink invalidate];
    self.displayLink = nil;
    self.displayLinkScreen = nil;
}

@end

@interface TorqIosAppDelegate : UIResponder <UIApplicationDelegate>
@end

@implementation TorqIosAppDelegate

- (BOOL) application:(UIApplication*)application didFinishLaunchingWithOptions:(NSDictionary*)launchOptions
{
    (void) application; (void) launchOptions;
    torq::MessageManager::getInstance()->setCurrentThreadAsMessageThread();
    return YES;
}

- (UISceneConfiguration*) application:(UIApplication*)application
    configurationForConnectingSceneSession:(UISceneSession*)connectingSceneSession
                                   options:(UISceneConnectionOptions*)options
{
    (void) application; (void) options;
    UISceneConfiguration* cfg = [[UISceneConfiguration alloc] initWithName:@"Default Configuration"
                                                               sessionRole:connectingSceneSession.role];
    cfg.delegateClass = [TorqIosSceneDelegate class];
    return cfg;
}

- (void) buildMenuWithBuilder:(id<UIMenuBuilder>)builder
{
    [super buildMenuWithBuilder:builder];
    if (builder.system != [UIMenuSystem mainSystem]) return;
    if (! torq::gIosMenuModel) return;

    const auto names = torq::gIosMenuModel->getMenuBarNames();
    for (int i = 0; i < names.size(); ++i)
    {
        NSString* title = torq::toNS (names[i]);
        const auto pm = torq::gIosMenuModel->getMenuForIndex (i, names[i]);
        UIMenu* menu = torq::buildIosUIMenu (pm, title, i, torq::gIosMenuModel);
        [builder insertSiblingMenu:menu afterMenuForIdentifier:UIMenuEdit];
    }
}

- (void) applicationWillTerminate:(UIApplication*)application
{
    (void) application;
    if (torq::gIosApp)
    {
        torq::gIosApp->shutdown();
        struct AppAccess : torq::TorqApplication { static torq::TorqApplication*& slot() noexcept { return activeInstance(); } };
        AppAccess::slot() = nullptr;
        torq::gIosApp.reset();
    }
    for (NSURL* u in torq::activeSecurityScopedUrls())
        [u stopAccessingSecurityScopedResource];
    [torq::activeSecurityScopedUrls() removeAllObjects];
    torq::iosGuiActive() = false;
}

@end

//==============================================================================
// UIDocumentPickerViewController delegate for FileChooser::launchAsync
@interface TorqIosDocPickerDelegate : NSObject <UIDocumentPickerDelegate>
@property (nonatomic, copy) void (^onDone)(NSArray<NSURL*>* urls);
@end

@implementation TorqIosDocPickerDelegate
- (void) documentPicker:(UIDocumentPickerViewController*)controller didPickDocumentsAtURLs:(NSArray<NSURL*>*)urls
{
    (void) controller;
    if (self.onDone) self.onDone (urls);
}
- (void) documentPickerWasCancelled:(UIDocumentPickerViewController*)controller
{
    (void) controller;
    if (self.onDone) self.onDone (@[]);
}
@end

namespace torq
{
void Process::setDockIconVisible (bool) {}

bool Process::isRunningUnderDebugger() noexcept
{
    int mib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_PID, getpid() };
    struct kinfo_proc info {};
    size_t sz = sizeof (info);
    if (sysctl (mib, 4, &info, &sz, nullptr, 0) == 0)
        return (info.kp_proc.p_flag & P_TRACED) != 0;
    return false;
}

bool Process::openDocument (const String& docUrl, const String&)
{
    @autoreleasepool
    {
        NSString* s = toNS (docUrl);
        NSURL* url = docUrl.contains ("://") ? [NSURL URLWithString:s] : [NSURL fileURLWithPath:s];
        if (! url) return false;
        dispatch_async (dispatch_get_main_queue(), ^{
            [[UIApplication sharedApplication] openURL:url options:@{} completionHandler:nil];
        });
        return true;
    }
}

void File::revealToUser() const
{
    @autoreleasepool
    {
        UIViewController* vc = topViewController();
        NSURL* url = [NSURL fileURLWithPath:toNS (getFullPathName())];
        if (! vc || ! url) return;
        dispatch_async (dispatch_get_main_queue(), ^{
            UIActivityViewController* act = [[UIActivityViewController alloc] initWithActivityItems:@[url] applicationActivities:nil];
            if (act.popoverPresentationController)
            {
                act.popoverPresentationController.sourceView = vc.view;
                act.popoverPresentationController.sourceRect = CGRectMake (vc.view.bounds.size.width * 0.5, vc.view.bounds.size.height * 0.5, 1, 1);
            }
            [vc presentViewController:act animated:YES completion:nil];
        });
    }
}

bool File::startAsProcess (const String& params) const { return Process::openDocument (getFullPathName(), params); }
bool URL::launchInDefaultBrowser() const               { return Process::openDocument (urlStr); }

namespace SystemClipboard
{
    void copyTextToClipboard (const String& text)
    {
        @autoreleasepool { [UIPasteboard generalPasteboard].string = toNS (text); }
    }

    String getTextFromClipboard()
    {
        @autoreleasepool { return fromNS ([UIPasteboard generalPasteboard].string); }
    }
}

void FileChooser::launchAsync (int flags, std::function<void (const FileChooser&)> callback, FilePreviewComponent*)
{
    if (! iosGuiActive())
    {
        results.clear();
        if (callback) callback (*this);
        return;
    }

    const bool isSave = (flags & FileBrowserComponent::saveMode) != 0;
    const bool isDir  = (flags & FileBrowserComponent::canSelectDirectories) != 0
                     && (flags & FileBrowserComponent::canSelectFiles) == 0;
    const bool multi  = (flags & FileBrowserComponent::canSelectMultipleItems) != 0;

    auto aliveFlag = alive;
    FileChooser* selfPtr = this;

    dispatch_async (dispatch_get_main_queue(), ^{
        @autoreleasepool
        {
            UIViewController* vc = topViewController();
            if (! vc)
            {
                if (aliveFlag && aliveFlag->load())
                {
                    selfPtr->results.clear();
                    if (callback) callback (*selfPtr);
                }
                return;
            }

            if (isSave)
            {
                // Prompt for a filename inside the Files-visible Documents/Torqwave folder
                NSString* rawModel = [UIDevice currentDevice].model;
                NSString* devModel = (rawModel != nil && rawModel.length > 0) ? rawModel : @"iPad";
                NSString* saveMsg = [NSString stringWithFormat:@"Saved into On My %@ > Torqwave (visible in the Files app).", devModel];
                UIAlertController* ac = [UIAlertController alertControllerWithTitle:toNS (selfPtr->dialogTitle.isNotEmpty() ? selfPtr->dialogTitle : String ("Save File"))
                                                                            message:saveMsg
                                                                     preferredStyle:UIAlertControllerStyleAlert];
                const String defName = selfPtr->initialFile.getFileName().isNotEmpty() ? selfPtr->initialFile.getFileName() : String ("Untitled.wav");
                [ac addTextFieldWithConfigurationHandler:^(UITextField* tf) { tf.text = toNS (defName); }];
                [ac addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:^(UIAlertAction*) {
                    if (aliveFlag && aliveFlag->load()) { selfPtr->results.clear(); if (callback) callback (*selfPtr); }
                }]];
                [ac addAction:[UIAlertAction actionWithTitle:@"Save" style:UIAlertActionStyleDefault handler:^(UIAlertAction*) {
                    if (aliveFlag && aliveFlag->load())
                    {
                        String typed = fromNS (ac.textFields.firstObject.text).trim();
                        if (typed.isEmpty()) typed = defName;
                        File baseDir = File::getSpecialLocation (File::userDocumentsDirectory);
                        baseDir.createDirectory();
                        selfPtr->results.clear();
                        selfPtr->results.push_back (baseDir.getChildFile (typed));
                        if (callback) callback (*selfPtr);
                    }
                }]];
                [vc presentViewController:ac animated:YES completion:nil];
                return;
            }

            NSMutableArray<UTType*>* types = [NSMutableArray array];
            if (isDir)
            {
                [types addObject:UTTypeFolder];
            }
            else
            {
                const auto tokens = StringArray::fromTokens (selfPtr->filePatterns, ";, ", "");
                for (int i = 0; i < tokens.size(); ++i)
                {
                    String tok = tokens[i].trim();
                    if (tok == "*" || tok == "*.*") { [types removeAllObjects]; break; }
                    if (tok.startsWith ("*.")) tok = tok.substring (2);
                    else if (tok.startsWith (".")) tok = tok.substring (1);
                    if (tok.isEmpty() || tok.containsChar ('*')) continue;
                    UTType* ut = [UTType typeWithFilenameExtension:toNS (tok.toLowerCase())];
                    if (ut && ! [types containsObject:ut]) [types addObject:ut];
                }
                if (types.count == 0)
                    [types addObject:UTTypeItem];
            }

            static TorqIosDocPickerDelegate* gPickerDel = nil;
            gPickerDel = [[TorqIosDocPickerDelegate alloc] init];
            gPickerDel.onDone = ^(NSArray<NSURL*>* urls) {
                if (aliveFlag && aliveFlag->load())
                {
                    selfPtr->results.clear();
                    for (NSURL* u in urls)
                    {
                        if ([u startAccessingSecurityScopedResource])
                            [activeSecurityScopedUrls() addObject:u];
                        if (u.path)
                            selfPtr->results.push_back (File (fromNS (u.path)));
                    }
                    if (callback) callback (*selfPtr);
                }
                gPickerDel = nil;
            };

            UIDocumentPickerViewController* picker = [[UIDocumentPickerViewController alloc] initForOpeningContentTypes:types asCopy:NO];
            picker.delegate = gPickerDel;
            picker.allowsMultipleSelection = multi;
            [vc presentViewController:picker animated:YES completion:nil];
        }
    });
}

void triggerIosHaptic (int style) noexcept
{
    if (! iosGuiActive()) return;
    auto fire = ^{
        @autoreleasepool
        {
            if (style == 2)
            {
                UISelectionFeedbackGenerator* gen = [[UISelectionFeedbackGenerator alloc] init];
                [gen prepare];
                [gen selectionChanged];
            }
            else
            {
                const UIImpactFeedbackStyle impactStyle = (style == 1) ? UIImpactFeedbackStyleMedium : UIImpactFeedbackStyleLight;
                UIImpactFeedbackGenerator* gen = [[UIImpactFeedbackGenerator alloc] initWithStyle:impactStyle];
                [gen prepare];
                [gen impactOccurred];
            }
        }
    };
    if ([NSThread isMainThread])
        fire();
    else
        dispatch_async (dispatch_get_main_queue(), fire);
}

void showIosSaveCompleteAndShare (const String& title, const String& message, const File& path)
{
    if (! iosGuiActive()) return;
    const String titleCopy = title;
    const String msgCopy = message;
    const String fullPath = path.getFullPathName();
    const bool isDir = path.isDirectory();

    dispatch_async (dispatch_get_main_queue(), ^{
        @autoreleasepool
        {
            UIViewController* vc = topViewController();
            if (! vc) return;

            UIAlertController* ac = [UIAlertController alertControllerWithTitle:toNS (titleCopy)
                                                                        message:toNS (msgCopy)
                                                                 preferredStyle:UIAlertControllerStyleAlert];
            [ac addAction:[UIAlertAction actionWithTitle:@"Done" style:UIAlertActionStyleCancel handler:nil]];
            [ac addAction:[UIAlertAction actionWithTitle:@"Share / AirDrop..." style:UIAlertActionStyleDefault handler:^(UIAlertAction*) {
                UIViewController* host = topViewController();
                if (! host) return;
                NSURL* url = [NSURL fileURLWithPath:toNS (fullPath) isDirectory:(isDir ? YES : NO)];
                if (! url) return;
                UIActivityViewController* avc = [[UIActivityViewController alloc] initWithActivityItems:@[url] applicationActivities:nil];
                if (UIPopoverPresentationController* pop = avc.popoverPresentationController)
                {
                    pop.sourceView = host.view;
                    pop.sourceRect = CGRectMake (CGRectGetMidX (host.view.bounds), CGRectGetMidY (host.view.bounds), 1.0, 1.0);
                    pop.permittedArrowDirections = 0;
                }
                [host presentViewController:avc animated:YES completion:nil];
            }]];
            [vc presentViewController:ac animated:YES completion:nil];
        }
    });
}

Image Graphics::renderEmojiTextMac (const String& text, int w, int h, float px, Colour colour, Justification j)
{
    if (w <= 0 || h <= 0 || text.isEmpty()) return {};
    @autoreleasepool
    {
        NSString* ns = [NSString stringWithUTF8String:text.toRawUTF8()];
        if (! ns) return {};
        Image img (Image::ARGB, w, h, true);
        auto* buf = img.rawBuffer();
        if (! buf || ! buf->isValid()) return {};

        CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
        CGContextRef ctx = CGBitmapContextCreate (buf->rgba.data(), static_cast<size_t> (w), static_cast<size_t> (h),
                                                  8, static_cast<size_t> (w) * 4u, cs,
                                                  static_cast<uint32_t> (kCGImageAlphaPremultipliedLast)
                                                      | static_cast<uint32_t> (kCGBitmapByteOrder32Big));
        CGColorSpaceRelease (cs);
        if (! ctx) return {};

        // UIKit draws top-down, whereas CGBitmapContext origin is bottom-left.
        CGContextTranslateCTM (ctx, 0.0, static_cast<CGFloat> (h));
        CGContextScaleCTM (ctx, 1.0, -1.0);
        UIGraphicsPushContext (ctx);

        UIFont* font = [UIFont systemFontOfSize:px * 0.85f];
        UIColor* col = [UIColor colorWithRed:static_cast<CGFloat> (colour.getRed()) / 255.0
                                       green:static_cast<CGFloat> (colour.getGreen()) / 255.0
                                        blue:static_cast<CGFloat> (colour.getBlue()) / 255.0
                                       alpha:static_cast<CGFloat> (colour.getAlpha()) / 255.0];
        NSDictionary* attrs = @{ NSFontAttributeName: font, NSForegroundColorAttributeName: col };
        CGSize sz = [ns sizeWithAttributes:attrs];

        CGFloat x = 0.0;
        if (j.testFlags (Justification::horizontallyCentred)) x = (static_cast<CGFloat> (w) - sz.width) * 0.5;
        else if (j.testFlags (Justification::right))          x = static_cast<CGFloat> (w) - sz.width;
        CGFloat y = (static_cast<CGFloat> (h) - sz.height) * 0.5;
        if (j.testFlags (Justification::top))         y = 0.0;
        else if (j.testFlags (Justification::bottom)) y = static_cast<CGFloat> (h) - sz.height;

        [ns drawAtPoint:CGPointMake (x, y) withAttributes:attrs];
        UIGraphicsPopContext();
        CGContextRelease (ctx);
        return img;
    }
}

float Graphics::measureEmojiTextWidthIos (const String& text, float px) noexcept
{
    if (text.isEmpty()) return 0.0f;
    @autoreleasepool
    {
        NSString* ns = [NSString stringWithUTF8String:text.toRawUTF8()];
        if (! ns) return static_cast<float> (text.length()) * px * 0.55f;
        UIFont* font = [UIFont systemFontOfSize:px * 0.85f];
        const CGSize sz = [ns sizeWithAttributes:@{ NSFontAttributeName: font }];
        return static_cast<float> (sz.width);
    }
}

bool JPEGImageFormat::encodeJpegMac (const Image& img, float quality, OutputStream& out)
{
    const auto* buf = img.rawBuffer();
    if (! buf || ! buf->isValid()) return false;
    @autoreleasepool
    {
        CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
        CGDataProviderRef prov = CGDataProviderCreateWithData (nullptr, buf->rgba.data(), buf->rgba.size(), nullptr);
        CGImageRef cgImg = CGImageCreate (static_cast<size_t> (buf->width), static_cast<size_t> (buf->height),
                                          8, 32, static_cast<size_t> (buf->width) * 4u, cs,
                                          static_cast<CGBitmapInfo> (kCGBitmapByteOrderDefault) | static_cast<CGBitmapInfo> (kCGImageAlphaLast),
                                          prov, nullptr, false, kCGRenderingIntentDefault);
        bool ok = false;
        if (cgImg)
        {
            UIImage* ui = [UIImage imageWithCGImage:cgImg];
            NSData* data = UIImageJPEGRepresentation (ui, quality);
            if (data && data.length > 0)
                ok = out.write (data.bytes, static_cast<size_t> (data.length));
            CGImageRelease (cgImg);
        }
        CGDataProviderRelease (prov);
        CGColorSpaceRelease (cs);
        return ok;
    }
}

void NSViewComponent::syncPlatformView()
{
    if (! iosGuiActive() || ! viewHandle) return;
    if (! [NSThread isMainThread])
    {
        SafePointer<NSViewComponent> safe (this);
        dispatch_async (dispatch_get_main_queue(), ^{
            if (safe != nullptr) safe->syncPlatformView();
        });
        return;
    }
    @autoreleasepool
    {
        UIView* child = (__bridge UIView*) viewHandle;
        auto* top = getTopLevelComponent();
        auto* topPeer = top ? top->getPeer() : nullptr;
        UIView* hostView = (topPeer && topPeer->getNativeHandle()) ? (__bridge UIView*) topPeer->getNativeHandle() : nil;
        if (! hostView || ! isShowing() || getBounds().isEmpty())
        {
            child.hidden = YES;
            if (child.superview != nil)
                [child removeFromSuperview];
            return;
        }
        const auto pos = localPointToGlobal ({ 0, 0 }) - top->getPosition();
        const CGRect frame = CGRectMake (pos.x, pos.y, jmax (1, getWidth()), jmax (1, getHeight()));
        bool justAttached = false;
        if (child.superview != hostView)
        {
            [hostView addSubview:child];
            justAttached = true;
        }
        if (! CGRectEqualToRect (child.frame, frame))
            child.frame = frame;
        if (child.hidden)
            child.hidden = NO;
        if (justAttached && onAttachedToWindow)
            onAttachedToWindow();
    }
}

void NSViewComponent::detachPlatformView()
{
    if (! viewHandle || ! iosGuiActive()) return;
    void* raw = viewHandle;
    auto doDetach = [raw] {
        @autoreleasepool
        {
            UIView* child = (__bridge UIView*) raw;
            child.hidden = YES;
            [child removeFromSuperview];
        }
    };
    if ([NSThread isMainThread]) doDetach();
    else dispatch_sync (dispatch_get_main_queue(), ^{ doDetach(); });
}

void NSViewComponent::resizeToFitView()
{
    if (! iosGuiActive() || ! viewHandle || ! [NSThread isMainThread]) return;
    @autoreleasepool
    {
        UIView* child = (__bridge UIView*) viewHandle;
        const CGRect f = child.frame;
        if (f.size.width > 0 && f.size.height > 0)
            setSize (static_cast<int> (std::lround (f.size.width)), static_cast<int> (std::lround (f.size.height)));
    }
}

AudioProcessorEditor* createNativeHostedPluginEditor (AudioPluginInstance& owner, tq::AudioProcessor& inner)
{
    if (! iosGuiActive() || ! [NSThread isMainThread] || ! inner.hasNativeEditor())
        return nullptr;

    @autoreleasepool
    {
        UIView* container = [[UIView alloc] initWithFrame:CGRectMake (0, 0, 640, 420)];
        container.backgroundColor = [UIColor colorWithRed:0.09 green:0.11 blue:0.14 alpha:1.0];
        int w = 640, h = 420;
        void* nativeHandle = inner.createNativeEditorView ((__bridge void*) container, w, h);
        if (! nativeHandle)
            return nullptr;

        w = jmax (160, w);
        h = jmax (120, h);
        container.frame = CGRectMake (0, 0, w, h);

        class NativeIosPluginEditor final : public AudioProcessorEditor
        {
        public:
            NativeIosPluginEditor (AudioPluginInstance& proc, tq::AudioProcessor& tqProc,
                                   UIView* containerView, void* handle, int initW, int initH)
                : AudioProcessorEditor (proc), innerProc (tqProc), container (containerView), nativeHandle (handle)
            {
                host.setView ((__bridge void*) container);
                addAndMakeVisible (host);
                setSize (initW, initH);
                Component::SafePointer<NativeIosPluginEditor> safe (this);
                innerProc.setNativeEditorResizeCallback ([safe] (int nw, int nh) {
                    if (safe == nullptr || nw <= 0 || nh <= 0) return;
                    safe->inPluginResize = true;
                    @autoreleasepool
                    {
                        if (safe->container)
                            safe->container.frame = CGRectMake (0, 0, nw, nh);
                    }
                    safe->setSize (nw, nh);
                    if (auto* top = safe->getTopLevelComponent(); top != nullptr && top != safe.getComponent())
                        top->setSize (nw, nh);
                    safe->inPluginResize = false;
                });
            }
            ~NativeIosPluginEditor() override
            {
                innerProc.setNativeEditorResizeCallback (nullptr);
                if (nativeHandle)
                {
                    innerProc.destroyNativeEditorView (nativeHandle);
                    nativeHandle = nullptr;
                }
                host.setView (nullptr);
                container = nil;
            }
            void resized() override
            {
                host.setBounds (getLocalBounds());
                if (! inPluginResize)
                    innerProc.resizeNativeEditorView (getWidth(), getHeight());
            }
        private:
            tq::AudioProcessor& innerProc;
            UIView* container = nil;
            void* nativeHandle = nullptr;
            bool inPluginResize = false;
            NSViewComponent host;
        };

        return new NativeIosPluginEditor (owner, inner, container, nativeHandle, w, h);
    }
}

bool ComponentPeer::isDesktopGuiRunning() noexcept { return iosGuiActive(); }
void ComponentPeer::setDesktopGuiEnabledForTesting (bool enabled) { iosGuiActive() = enabled; }

void ComponentPeer::pumpNativeEventLoop (int milliseconds)
{
    @autoreleasepool
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds (jmax (1, milliseconds));
        while (std::chrono::steady_clock::now() < deadline)
        {
            tq::MessageLoop::instance().runUntil (5);
            if ([NSThread isMainThread])
                [[NSRunLoop mainRunLoop] runMode:NSDefaultRunLoopMode beforeDate:[NSDate dateWithTimeIntervalSinceNow:0.005]];
        }
    }
}

bool DragAndDropContainer::performExternalDragDropOfFiles (const StringArray&, bool, Component*, std::function<void()> cb)
{
    if (cb) cb();
    return false;
}

std::unique_ptr<ComponentPeer> ComponentPeer::createPlatformPeer (Component& owner, int styleFlags, void*)
{
    if (! iosGuiActive()) return nullptr;
    return std::make_unique<TorqIosPeer> (owner, styleFlags);
}

void Desktop::refreshPlatformDisplays()
{
    if (! iosGuiActive()) return;
    @autoreleasepool
    {
        UIWindow* win = activeMainWindow();
        UIScreen* screen = (win && win.screen) ? win.screen : UIScreen.mainScreen;
        const CGRect b = gRootVC && gRootVC.desktopStage ? gRootVC.desktopStage.bounds : screen.bounds;
        Display d;
        d.totalArea = { 0, 0, std::max (1, static_cast<int> (std::lround (b.size.width))),
                              std::max (1, static_cast<int> (std::lround (b.size.height))) };
        d.userArea = d.totalArea;
        d.userBounds = d.totalArea;
        d.scale = screen.scale > 0.0 ? screen.scale : 2.0;
        d.isMain = true;
        for (auto* st : activeIosPeerStates())
            if (st && st->ownerPeer)
                st->ownerPeer->setPlatformScaleFactor (d.scale);
        disp.displays.clear();
        disp.displays.add (d);
    }
}

void PopupMenu::showMenuAsync (const Options& opts, std::function<void (int)> cb) const
{
    if (! iosGuiActive())
    {
        if (cb) cb (0);
        return;
    }

    PopupMenu copy (*this);
    const auto optsCopy = opts;
    dispatch_async (dispatch_get_main_queue(), ^{
        @autoreleasepool
        {
            UIView* stage = gRootVC ? gRootVC.desktopStage : activeMainWindow().rootViewController.view;
            if (! stage) { if (cb) cb (0); return; }

            // Dismiss any existing popup overlay first
            for (UIView* sub in [stage.subviews copy])
                if ([sub isKindOfClass:[TorqIosPopupOverlay class]])
                    [sub removeFromSuperview];

            CGPoint anchor = CGPointMake (stage.bounds.size.width * 0.5, stage.bounds.size.height * 0.3);
            if (! optsCopy.useMousePos && ! optsCopy.targetArea.isEmpty())
            {
                anchor = CGPointMake (optsCopy.targetArea.getX(), optsCopy.targetArea.getBottom());
            }
            else if (! optsCopy.useMousePos && optsCopy.targetComp)
            {
                const auto pt = optsCopy.targetComp->localPointToGlobal ({ 0, optsCopy.targetComp->getHeight() });
                anchor = CGPointMake (pt.x, pt.y);
            }
            else if (! activeIosPeerStates().empty())
            {
                for (auto it = activeIosPeerStates().rbegin(); it != activeIosPeerStates().rend(); ++it)
                {
                    if (*it && (*it)->ownerPeer && (*it)->ownerPeer->getNativeHandle())
                    {
                        TorqIosMetalView* mv = (__bridge TorqIosMetalView*) (*it)->ownerPeer->getNativeHandle();
                        anchor = [mv convertPoint:mv.lastPointerPt toView:stage];
                        break;
                    }
                }
            }

            clearAllIosMouseGrabs();
            TorqIosPopupOverlay* overlay = [[TorqIosPopupOverlay alloc] initWithFrame:stage.bounds
                                                                                menu:copy
                                                                              anchor:anchor
                                                                          completion:cb];
            [stage addSubview:overlay];
            [stage bringSubviewToFront:overlay];
        }
    });
}

void PopupMenu::dismissAllActiveMenus()
{
    if (! iosGuiActive()) return;
    auto doDismiss = ^{
        @autoreleasepool
        {
            UIView* stage = gRootVC ? gRootVC.desktopStage : activeMainWindow().rootViewController.view;
            if (! stage) return;
            for (UIView* sub in [stage.subviews copy])
                if ([sub isKindOfClass:[TorqIosPopupOverlay class]])
                    [sub removeFromSuperview];
            clearAllIosMouseGrabs();
        }
    };
    if ([NSThread isMainThread])
        doDismiss();
    else
        dispatch_async (dispatch_get_main_queue(), doDismiss);
}

void MenuBarModel::setMacMainMenu (MenuBarModel* model, const PopupMenu* extraAppleMenuItems, const String&)
{
    gIosMenuModel = model;
    gIosExtraAppMenu = extraAppleMenuItems ? *extraAppleMenuItems : PopupMenu();
    if (iosGuiActive())
        dispatch_async (dispatch_get_main_queue(), ^{ [[UIMenuSystem mainSystem] setNeedsRebuild]; });
}

void MenuBarModel::menuItemsChanged()
{
    if (gIosMenuModel != this || ! iosGuiActive()) return;
    static std::atomic<bool> scheduled { false };
    if (scheduled.exchange (true)) return;
    dispatch_after (dispatch_time (DISPATCH_TIME_NOW, static_cast<int64_t> (150 * NSEC_PER_MSEC)),
                    dispatch_get_main_queue(), ^{
                        scheduled.store (false);
                        [[UIMenuSystem mainSystem] setNeedsRebuild];
                    });
}

void AlertWindow::showMessageBoxAsync (MessageBoxIconType icon, const String& title, const String& msg, const String& btn, Component*, ModalCallbackFunction::Callback* cb)
{
    MessageBoxOptions o;
    o.icon = icon; o.title = title; o.message = msg; o.button1 = btn.isNotEmpty() ? btn : String ("OK");
    showAsync (o, [cb] (int r) { if (cb) { cb->modalStateFinished (r); delete cb; } });
}

void AlertWindow::showOkCancelBox (MessageBoxIconType icon, const String& title, const String& msg, const String& okText, const String& cancelText, Component*, ModalCallbackFunction::Callback* cb)
{
    MessageBoxOptions o;
    o.icon = icon; o.title = title; o.message = msg;
    o.button1 = okText.isNotEmpty() ? okText : String ("OK");
    o.button2 = cancelText.isNotEmpty() ? cancelText : String ("Cancel");
    showAsync (o, [cb] (int r) { if (cb) { cb->modalStateFinished (r); delete cb; } });
}

void AlertWindow::showYesNoCancelBox (MessageBoxIconType icon, const String& title, const String& msg, const String& yesText, const String& noText, const String& cancelText, Component*, ModalCallbackFunction::Callback* cb)
{
    MessageBoxOptions o;
    o.icon = icon; o.title = title; o.message = msg;
    o.button1 = yesText.isNotEmpty() ? yesText : String ("Yes");
    o.button2 = noText.isNotEmpty() ? noText : String ("No");
    o.button3 = cancelText.isNotEmpty() ? cancelText : String ("Cancel");
    showAsync (o, [cb] (int r) { if (cb) { cb->modalStateFinished (r); delete cb; } });
}

void AlertWindow::showAsync (const MessageBoxOptions& opts, std::function<void (int)> cb)
{
    if (! iosGuiActive()) { if (cb) cb (0); return; }
    const auto optsCopy = opts;
    dispatch_async (dispatch_get_main_queue(), ^{
        @autoreleasepool
        {
            UIViewController* vc = topViewController();
            if (! vc) { if (cb) cb (0); return; }

            UIAlertController* ac = [UIAlertController alertControllerWithTitle:toNS (optsCopy.title)
                                                                        message:toNS (optsCopy.message)
                                                                 preferredStyle:UIAlertControllerStyleAlert];
            const int nBtns = optsCopy.button3.isNotEmpty() ? 3 : (optsCopy.button2.isNotEmpty() ? 2 : 1);
            NSString* b1 = toNS (optsCopy.button1.isNotEmpty() ? optsCopy.button1 : String ("OK"));
            [ac addAction:[UIAlertAction actionWithTitle:b1 style:UIAlertActionStyleDefault handler:^(UIAlertAction*) {
                if (cb) cb (nBtns == 1 ? 0 : 1);
            }]];
            if (optsCopy.button2.isNotEmpty())
            {
                [ac addAction:[UIAlertAction actionWithTitle:toNS (optsCopy.button2)
                                                       style:(nBtns == 2 ? UIAlertActionStyleCancel : UIAlertActionStyleDefault)
                                                     handler:^(UIAlertAction*) {
                    if (cb) cb (nBtns == 2 ? 0 : 2);
                }]];
            }
            if (optsCopy.button3.isNotEmpty())
            {
                [ac addAction:[UIAlertAction actionWithTitle:toNS (optsCopy.button3)
                                                       style:UIAlertActionStyleCancel
                                                     handler:^(UIAlertAction*) {
                    if (cb) cb (0);
                }]];
            }
            [vc presentViewController:ac animated:YES completion:nil];
        }
    });
}

void dismissIosAlerts()
{
    if (! iosGuiActive()) return;
    auto doDismiss = ^{
        @autoreleasepool
        {
            UIViewController* root = gRootVC ? (UIViewController*) gRootVC : activeMainWindow().rootViewController;
            if (root && root.presentedViewController != nil)
                [root dismissViewControllerAnimated:NO completion:nil];
        }
    };
    if ([NSThread isMainThread])
        doDismiss();
    else
        dispatch_async (dispatch_get_main_queue(), doDismiss);
}

int TorqApplication::runMain (int argc, char** argv, std::function<std::unique_ptr<TorqApplication>()> factory)
{
    MessageManager::getInstance()->setCurrentThreadAsMessageThread();
    String cmd;
    for (int i = 1; i < argc; ++i)
    {
        const String a (argv[i]);
        if (cmd.isNotEmpty()) cmd += " ";
        cmd += a.containsChar (' ') ? a.quoted() : a;
    }
    activeCmdLine() = cmd;
    gIosLaunchCmdLine = cmd;
    gIosAppFactory = std::move (factory);

    @autoreleasepool
    {
        return UIApplicationMain (argc, argv, nil, NSStringFromClass ([TorqIosAppDelegate class]));
    }
}
} // namespace torq
