#include "torq/TorqHeader.h"

#import <AppKit/AppKit.h>
#import <Foundation/Foundation.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#include <sys/sysctl.h>
#include <unistd.h>

namespace torq
{
namespace { bool& desktopGuiActive() noexcept; }

void Process::setDockIconVisible (bool visible)
{
    @autoreleasepool
    {
        [NSApplication sharedApplication];
        const auto policy = visible ? NSApplicationActivationPolicyRegular
                                    : (desktopGuiActive() ? NSApplicationActivationPolicyAccessory
                                                          : NSApplicationActivationPolicyProhibited);
        [NSApp setActivationPolicy:policy];
    }
}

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
        NSString* s = [NSString stringWithUTF8String:docUrl.toRawUTF8()];
        if (! s) return false;
        NSURL* url = docUrl.contains ("://") ? [NSURL URLWithString:s] : [NSURL fileURLWithPath:s];
        return url && [[NSWorkspace sharedWorkspace] openURL:url];
    }
}

void File::revealToUser() const
{
    @autoreleasepool
    {
        NSString* s = [NSString stringWithUTF8String:getFullPathName().toRawUTF8()];
        if (! s) return;
        NSURL* url = [NSURL fileURLWithPath:s];
        if (url) [[NSWorkspace sharedWorkspace] activateFileViewerSelectingURLs:@[url]];
    }
}

bool File::startAsProcess (const String& params) const
{
    return Process::openDocument (getFullPathName(), params);
}

bool URL::launchInDefaultBrowser() const
{
    return Process::openDocument (urlStr);
}

namespace SystemClipboard
{
    void copyTextToClipboard (const String& text)
    {
        @autoreleasepool
        {
            NSPasteboard* pb = [NSPasteboard generalPasteboard];
            [pb clearContents];
            NSString* s = [NSString stringWithUTF8String:text.toRawUTF8()];
            if (s) [pb setString:s forType:NSPasteboardTypeString];
        }
    }

    String getTextFromClipboard()
    {
        @autoreleasepool
        {
            NSPasteboard* pb = [NSPasteboard generalPasteboard];
            NSString* s = [pb stringForType:NSPasteboardTypeString];
            return s ? String::fromUTF8 ([s UTF8String]) : String();
        }
    }
}

namespace
{
    bool& desktopGuiActive() noexcept;
    id<NSOpenSavePanelDelegate> attachOpenPanelPreview (NSOpenPanel* panel, FilePreviewComponent* preview);

    void applyFilePatternsToPanel (NSSavePanel* panel, const String& patterns)
    {
        if (! panel || patterns.isEmpty()) return;
        const auto tokens = StringArray::fromTokens (patterns, ";, ", "");
        NSMutableArray<UTType*>* utTypes = [NSMutableArray array];
        for (int i = 0; i < tokens.size(); ++i)
        {
            String tok = tokens[i].trim();
            if (tok == "*" || tok == "*.*" || tok.isEmpty())
                return; // wildcard allows all files
            if (tok.startsWith ("*.")) tok = tok.substring (2);
            else if (tok.startsWith (".")) tok = tok.substring (1);
            if (tok.isEmpty() || tok.containsChar ('*') || tok.containsChar ('?')) continue;
            NSString* ext = [NSString stringWithUTF8String:tok.toLowerCase().toRawUTF8()];
            if (! ext) continue;
            if (@available (macOS 11.0, *))
            {
                UTType* ut = [UTType typeWithFilenameExtension:ext];
                if (ut && ! [utTypes containsObject:ut])
                    [utTypes addObject:ut];
            }
        }
        if (@available (macOS 11.0, *))
        {
            if ([utTypes count] > 0)
            {
                [panel setAllowedContentTypes:utTypes];
                [panel setAllowsOtherFileTypes:YES];
            }
        }
    }
}

void FileChooser::launchAsync (int flags, std::function<void (const FileChooser&)> callback, FilePreviewComponent* preview)
{
    results.clear();
    if (! desktopGuiActive())
    {
        if (callback) callback (*this);
        return;
    }

    const bool isSave   = (flags & FileBrowserComponent::saveMode) != 0;
    const bool canFiles = (flags & FileBrowserComponent::canSelectFiles) != 0;
    const bool canDirs  = (flags & FileBrowserComponent::canSelectDirectories) != 0;
    const bool multi    = (flags & FileBrowserComponent::canSelectMultipleItems) != 0;
    const String titleCopy = dialogTitle;
    const File initCopy    = initialFile;
    const String patCopy   = filePatterns;
    auto aliveToken        = alive;
    auto cbCopy            = std::move (callback);
    FileChooser* self      = this;
    Component::SafePointer<FilePreviewComponent> safePreview (preview);

    // Defer onto the next main-loop turn and use non-blocking beginWithCompletionHandler:
    // so AppKit's mouseUp:/NSMenu tracking finishes before connecting to openAndSavePanelService.
    dispatch_async (dispatch_get_main_queue(), ^{
        @autoreleasepool
        {
            if (! aliveToken || ! aliveToken->load())
                return;

            if (isSave)
            {
                NSSavePanel* panel = [NSSavePanel savePanel];
                [panel setCanCreateDirectories:YES];
                applyFilePatternsToPanel (panel, patCopy);
                if (titleCopy.isNotEmpty())
                {
                    NSString* nsTitle = [NSString stringWithUTF8String:titleCopy.toRawUTF8()];
                    if (nsTitle)
                    {
                        [panel setTitle:nsTitle];
                        [panel setMessage:nsTitle];
                    }
                }
                if (initCopy.exists() || initCopy.getParentDirectory().exists())
                {
                    const auto dir = initCopy.isDirectory() ? initCopy : initCopy.getParentDirectory();
                    NSString* nsDir = [NSString stringWithUTF8String:dir.getFullPathName().toRawUTF8()];
                    if (nsDir) [panel setDirectoryURL:[NSURL fileURLWithPath:nsDir isDirectory:YES]];
                    if (! initCopy.isDirectory() && initCopy.getFileName().isNotEmpty())
                    {
                        NSString* nsName = [NSString stringWithUTF8String:initCopy.getFileName().toRawUTF8()];
                        if (nsName) [panel setNameFieldStringValue:nsName];
                    }
                }
                [panel beginWithCompletionHandler:^(NSModalResponse response) {
                    if (! aliveToken || ! aliveToken->load())
                        return;
                    self->results.clear();
                    if (response == NSModalResponseOK && [panel URL] && [[panel URL] path])
                        self->results.emplace_back (String::fromUTF8 ([[[panel URL] path] UTF8String]));
                    if (cbCopy) cbCopy (*self);
                }];
            }
            else
            {
                NSOpenPanel* panel = [NSOpenPanel openPanel];
                [panel setCanChooseFiles:(canFiles || ! canDirs)];
                [panel setCanChooseDirectories:canDirs];
                [panel setCanCreateDirectories:YES];
                [panel setAllowsMultipleSelection:multi];
                [panel setResolvesAliases:YES];
                if (canFiles || ! canDirs)
                    applyFilePatternsToPanel (panel, patCopy);
                if (titleCopy.isNotEmpty())
                {
                    NSString* nsTitle = [NSString stringWithUTF8String:titleCopy.toRawUTF8()];
                    if (nsTitle)
                    {
                        [panel setTitle:nsTitle];
                        [panel setMessage:nsTitle];
                    }
                }
                if (initCopy.exists() || initCopy.getParentDirectory().exists())
                {
                    const auto dir = initCopy.isDirectory() ? initCopy : initCopy.getParentDirectory();
                    NSString* nsDir = [NSString stringWithUTF8String:dir.getFullPathName().toRawUTF8()];
                    if (nsDir) [panel setDirectoryURL:[NSURL fileURLWithPath:nsDir isDirectory:YES]];
                }
                id<NSOpenSavePanelDelegate> previewDelegate = safePreview ? attachOpenPanelPreview (panel, safePreview.getComponent()) : nil;
                [panel beginWithCompletionHandler:^(NSModalResponse response) {
                    (void) previewDelegate;
                    panel.delegate = nil;
                    panel.accessoryView = nil;
                    if (! aliveToken || ! aliveToken->load())
                        return;
                    self->results.clear();
                    if (response == NSModalResponseOK)
                    {
                        for (NSURL* u in [panel URLs])
                            if ([u path]) self->results.emplace_back (String::fromUTF8 ([[u path] UTF8String]));
                    }
                    if (cbCopy) cbCopy (*self);
                }];
            }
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
                                                  8, static_cast<size_t> (w * 4), cs,
                                                  static_cast<uint32_t> (kCGImageAlphaPremultipliedLast)
                                                      | static_cast<uint32_t> (kCGBitmapByteOrder32Big));
        CGColorSpaceRelease (cs);
        if (! ctx) return {};

        NSGraphicsContext* prev = [NSGraphicsContext currentContext];
        NSGraphicsContext* nsgc = [NSGraphicsContext graphicsContextWithCGContext:ctx flipped:NO];
        [NSGraphicsContext setCurrentContext:nsgc];

        NSFont* font = [NSFont systemFontOfSize:px];
        NSColor* col = [NSColor colorWithSRGBRed:static_cast<CGFloat> (colour.getRed()) / 255.0
                                           green:static_cast<CGFloat> (colour.getGreen()) / 255.0
                                            blue:static_cast<CGFloat> (colour.getBlue()) / 255.0
                                           alpha:static_cast<CGFloat> (colour.getAlpha()) / 255.0];
        NSDictionary* attrs = @{ NSFontAttributeName: font, NSForegroundColorAttributeName: col };
        NSSize sz = [ns sizeWithAttributes:attrs];

        CGFloat x = 0.0;
        if (j.testFlags (Justification::horizontallyCentred)) x = (static_cast<CGFloat> (w) - sz.width) * 0.5;
        else if (j.testFlags (Justification::right))          x = static_cast<CGFloat> (w) - sz.width;
        CGFloat y = (static_cast<CGFloat> (h) - sz.height) * 0.5;
        if (j.testFlags (Justification::top))         y = static_cast<CGFloat> (h) - sz.height;
        else if (j.testFlags (Justification::bottom)) y = 0.0;

        [ns drawAtPoint:NSMakePoint (x, y) withAttributes:attrs];
        [NSGraphicsContext setCurrentContext:prev];
        CGContextRelease (ctx);
        return img;
    }
}

bool JPEGImageFormat::encodeJpegMac (const Image& img, float quality, OutputStream& out)
{
    const auto* buf = img.rawBuffer();
    if (! buf || ! buf->isValid()) return false;
    @autoreleasepool
    {
        const NSInteger w = buf->width;
        const NSInteger h = buf->height;
        NSBitmapImageRep* rep = [[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL
                                                                        pixelsWide:w
                                                                        pixelsHigh:h
                                                                     bitsPerSample:8
                                                                   samplesPerPixel:3
                                                                          hasAlpha:NO
                                                                          isPlanar:NO
                                                                    colorSpaceName:NSDeviceRGBColorSpace
                                                                       bytesPerRow:w * 3
                                                                      bitsPerPixel:24];
        if (! rep) return false;
        unsigned char* dst = [rep bitmapData];
        const unsigned char* src = buf->rgba.data();
        const size_t total = static_cast<size_t> (w) * static_cast<size_t> (h);
        for (size_t i = 0; i < total; ++i)
        {
            dst[i * 3 + 0] = src[i * 4 + 0];
            dst[i * 3 + 1] = src[i * 4 + 1];
            dst[i * 3 + 2] = src[i * 4 + 2];
        }
        NSDictionary* props = @{ NSImageCompressionFactor: @(quality) };
        NSData* data = [rep representationUsingType:NSBitmapImageFileTypeJPEG properties:props];
        if (! data || [data length] == 0) return false;
        return out.write ([data bytes], static_cast<size_t> ([data length]));
    }
}

//==============================================================================
// Native macOS Desktop Windowing, AppKit Run Loop, Main Menu Bar, PopupMenu & NSAlert
namespace
{
    bool& desktopGuiActive() noexcept
    {
        static bool active = false;
        return active;
    }

    CGFloat primaryScreenHeight()
    {
        NSScreen* primary = [[NSScreen screens] firstObject];
        return primary ? primary.frame.size.height : 900.0;
    }

    ModifierKeys macModsFromEvent (NSEventModifierFlags flags, bool leftBtn = false, bool rightBtn = false, bool middleBtn = false) noexcept
    {
        int bits = 0;
        if (flags & NSEventModifierFlagShift)   bits |= ModifierKeys::shiftModifier;
        if (flags & NSEventModifierFlagControl) bits |= ModifierKeys::ctrlModifier;
        if (flags & NSEventModifierFlagOption)  bits |= ModifierKeys::altModifier;
        if (flags & NSEventModifierFlagCommand) bits |= ModifierKeys::commandModifier;
        if (leftBtn)   bits |= ModifierKeys::leftButtonModifier;
        if (rightBtn)  bits |= ModifierKeys::rightButtonModifier;
        if (middleBtn) bits |= ModifierKeys::middleButtonModifier;
        return ModifierKeys (bits);
    }

    int macKeyCodeToTorq (NSEvent* ev, torq_wchar& outChar)
    {
        outChar = 0;
        NSString* chars = [ev characters];
        NSString* charsNoMod = [ev charactersIgnoringModifiers];
        if ([chars length] > 0)
        {
            const unichar c = [chars characterAtIndex:0];
            if (c >= 32 && c < 0xf700) outChar = static_cast<torq_wchar> (c);
        }
        switch (ev.keyCode)
        {
            case 36: case 76: return KeyPress::returnKey;
            case 53:          return KeyPress::escapeKey;
            case 48:          return KeyPress::tabKey;
            case 49:          outChar = ' '; return KeyPress::spaceKey;
            case 51:          return KeyPress::backspaceKey;
            case 117:         return KeyPress::deleteKey;
            case 123:         return KeyPress::leftKey;
            case 124:         return KeyPress::rightKey;
            case 125:         return KeyPress::downKey;
            case 126:         return KeyPress::upKey;
            case 115:         return KeyPress::homeKey;
            case 119:         return KeyPress::endKey;
            case 116:         return KeyPress::pageUpKey;
            case 121:         return KeyPress::pageDownKey;
            case 122:         return KeyPress::F1Key;
            case 120:         return KeyPress::F2Key;
            case 99:          return KeyPress::F3Key;
            case 118:         return KeyPress::F4Key;
            case 96:          return KeyPress::F5Key;
            case 97:          return KeyPress::F6Key;
            case 98:          return KeyPress::F7Key;
            case 100:         return KeyPress::F8Key;
            case 101:         return KeyPress::F9Key;
            case 109:         return KeyPress::F10Key;
            case 103:         return KeyPress::F11Key;
            case 111:         return KeyPress::F12Key;
            case 69:          outChar = '+'; return '=';
            case 78:          outChar = '-'; return '-';
            default: break;
        }
        if ([charsNoMod length] > 0)
        {
            const unichar c = [charsNoMod characterAtIndex:0];
            if (c >= 32 && c < 127)
                return static_cast<int> (std::toupper (static_cast<unsigned char> (c)));
            return static_cast<int> (c);
        }
        return 0;
    }

    NSCursor* macCursorFor (const MouseCursor& c)
    {
        if (c.custom && c.customImg.isValid())
        {
            const auto* buf = c.customImg.rawBuffer();
            if (buf && buf->isValid() && buf->width > 0 && buf->height > 0)
            {
                NSBitmapImageRep* rep = [[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL
                                                                                pixelsWide:buf->width
                                                                                pixelsHigh:buf->height
                                                                             bitsPerSample:8
                                                                           samplesPerPixel:4
                                                                                  hasAlpha:YES
                                                                                  isPlanar:NO
                                                                            colorSpaceName:NSCalibratedRGBColorSpace
                                                                               bytesPerRow:buf->width * 4
                                                                              bitsPerPixel:32];
                if (rep)
                {
                    std::memcpy ([rep bitmapData], buf->rgba.data(), buf->rgba.size());
                    const double scale = (c.scaleFactor > 0.1f) ? static_cast<double> (c.scaleFactor) : 1.0;
                    const NSSize logicalSize = NSMakeSize (static_cast<CGFloat> (buf->width) / scale,
                                                           static_cast<CGFloat> (buf->height) / scale);
                    [rep setSize:logicalSize];
                    NSImage* img = [[NSImage alloc] initWithSize:logicalSize];
                    [img addRepresentation:rep];
                    return [[NSCursor alloc] initWithImage:img hotSpot:NSMakePoint (c.hotSpotX, c.hotSpotY)];
                }
            }
        }
        auto makeRetinaArrowCursor = [] (int mode) -> NSCursor*
        {
            // mode: 0 = NW-SE diagonal, 1 = NE-SW diagonal, 2 = 4-way move/resize, 3 = invisible
            if (mode == 3)
            {
                NSImage* empty = [[NSImage alloc] initWithSize:NSMakeSize (1, 1)];
                return [[NSCursor alloc] initWithImage:empty hotSpot:NSMakePoint (0, 0)];
            }
            constexpr int sz = 20, scale = 2;
            Image img (Image::ARGB, sz * scale, sz * scale, true);
            Graphics g (img);
            g.addTransform (AffineTransform::scale (static_cast<float> (scale)));

            auto drawDoubleArrow = [&] (float x1, float y1, float x2, float y2)
            {
                const float dx = x2 - x1, dy = y2 - y1;
                const float len = std::hypot (dx, dy);
                if (len < 1.0f) return;
                const float ux = dx / len, uy = dy / len;
                const float px = -uy, py = ux;
                const float head = 4.2f, wing = 3.2f;
                Path p;
                p.startNewSubPath (x1, y1);
                p.lineTo (x2, y2);
                p.startNewSubPath (x1 + ux * head + px * wing, y1 + uy * head + py * wing);
                p.lineTo (x1, y1);
                p.lineTo (x1 + ux * head - px * wing, y1 + uy * head - py * wing);
                p.startNewSubPath (x2 - ux * head + px * wing, y2 - uy * head + py * wing);
                p.lineTo (x2, y2);
                p.lineTo (x2 - ux * head - px * wing, y2 - uy * head - py * wing);
                g.setColour (Colours::black);
                g.strokePath (p, PathStrokeType (3.0f, PathStrokeType::mitered, PathStrokeType::rounded));
                g.setColour (Colours::white);
                g.strokePath (p, PathStrokeType (1.4f, PathStrokeType::mitered, PathStrokeType::rounded));
            };

            if (mode == 0)
                drawDoubleArrow (4.0f, 4.0f, 16.0f, 16.0f);
            else if (mode == 1)
                drawDoubleArrow (16.0f, 4.0f, 4.0f, 16.0f);
            else
            {
                drawDoubleArrow (3.0f, 10.0f, 17.0f, 10.0f);
                drawDoubleArrow (10.0f, 3.0f, 10.0f, 17.0f);
            }

            const auto* buf = img.rawBuffer();
            if (! buf || ! buf->isValid()) return [NSCursor arrowCursor];
            NSBitmapImageRep* rep = [[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL
                                                                            pixelsWide:buf->width
                                                                            pixelsHigh:buf->height
                                                                         bitsPerSample:8
                                                                       samplesPerPixel:4
                                                                              hasAlpha:YES
                                                                              isPlanar:NO
                                                                        colorSpaceName:NSCalibratedRGBColorSpace
                                                                           bytesPerRow:buf->width * 4
                                                                          bitsPerPixel:32];
            if (! rep) return [NSCursor arrowCursor];
            std::memcpy ([rep bitmapData], buf->rgba.data(), buf->rgba.size());
            const NSSize logicalSize = NSMakeSize (sz, sz);
            [rep setSize:logicalSize];
            NSImage* nsImg = [[NSImage alloc] initWithSize:logicalSize];
            [nsImg addRepresentation:rep];
            return [[NSCursor alloc] initWithImage:nsImg hotSpot:NSMakePoint (sz / 2, sz / 2)];
        };

        switch (c.type)
        {
            case MouseCursor::NoCursor:
            {
                static NSCursor* cur = makeRetinaArrowCursor (3);
                return cur;
            }
            case MouseCursor::IBeamCursor:             return [NSCursor IBeamCursor];
            case MouseCursor::CrosshairCursor:         return [NSCursor crosshairCursor];
            case MouseCursor::PointingHandCursor:      return [NSCursor pointingHandCursor];
            case MouseCursor::DraggingHandCursor:      return [NSCursor closedHandCursor];
            case MouseCursor::LeftRightResizeCursor:
            case MouseCursor::LeftEdgeResizeCursor:
            case MouseCursor::RightEdgeResizeCursor:   return [NSCursor resizeLeftRightCursor];
            case MouseCursor::UpDownResizeCursor:
            case MouseCursor::TopEdgeResizeCursor:
            case MouseCursor::BottomEdgeResizeCursor:  return [NSCursor resizeUpDownCursor];
            case MouseCursor::TopLeftCornerResizeCursor:
            case MouseCursor::BottomRightCornerResizeCursor:
            {
                static NSCursor* cur = makeRetinaArrowCursor (0);
                return cur;
            }
            case MouseCursor::TopRightCornerResizeCursor:
            case MouseCursor::BottomLeftCornerResizeCursor:
            {
                static NSCursor* cur = makeRetinaArrowCursor (1);
                return cur;
            }
            case MouseCursor::UpDownLeftRightResizeCursor:
            {
                static NSCursor* cur = makeRetinaArrowCursor (2);
                return cur;
            }
            case MouseCursor::CopyingCursor:           return [NSCursor dragCopyCursor];
            default:                                   return [NSCursor arrowCursor];
        }
    }

    MouseCursor effectiveCursorFor (Component* c) noexcept
    {
        if (c == nullptr)
            return MouseCursor::NormalCursor;

        // Interactive leaf controls own their own cursor and must never inherit a parent
        // container's transient canvas cursor (e.g. MultitrackView's DraggingHandCursor).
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

    struct MacPeerState
    {
        Component* root = nullptr;
        ComponentPeer* ownerPeer = nullptr;
        Component::SafePointer<Component> mouseGrab;
        Component::SafePointer<Component> hovered;
        Component::SafePointer<Component> fileDropComp;
        StringArray activeDropFiles;
        Point<float> downRootPos;
        Time downTime;
        bool dragged = false;
        bool inNativeResizeOrMove = false;
        bool allowTransparency = false;
        Image framebuffer;
    };

    inline std::vector<MacPeerState*>& activeMacPeerStates() noexcept
    {
        static std::vector<MacPeerState*> list;
        return list;
    }

    inline void clearAllMacMouseGrabs() noexcept
    {
        Component::pressedComponent() = nullptr;
        for (auto* st : activeMacPeerStates())
            if (st)
                st->mouseGrab = nullptr;
    }
}
} // namespace torq

@interface TorqExternalDragSource : NSObject <NSDraggingSource>
@property (nonatomic, copy) void (^completion)(void);
@end

@implementation TorqExternalDragSource
- (NSDragOperation) draggingSession:(NSDraggingSession*)session sourceOperationMaskForDraggingContext:(NSDraggingContext)context
{
    (void) session;
    return (context == NSDraggingContextOutsideApplication) ? NSDragOperationCopy : NSDragOperationCopy;
}
- (void) draggingSession:(NSDraggingSession*)session endedAtPoint:(NSPoint)screenPoint operation:(NSDragOperation)operation
{
    (void) session; (void) screenPoint; (void) operation;
    if (self.completion) self.completion();
}
@end

@interface TorqMacView : NSView <NSDraggingDestination>
{
@public
    torq::MacPeerState* peerState;
}
@end

@implementation TorqMacView

- (instancetype) initWithFrame:(NSRect)frameRect
{
    self = [super initWithFrame:frameRect];
    if (self)
        [self registerForDraggedTypes:@[NSPasteboardTypeFileURL]];
    return self;
}

- (torq::StringArray) extractDraggedFiles:(id<NSDraggingInfo>)sender
{
    torq::StringArray files;
    NSPasteboard* pb = [sender draggingPasteboard];
    NSArray<NSURL*>* urls = [pb readObjectsForClasses:@[[NSURL class]]
                                              options:@{ NSPasteboardURLReadingFileURLsOnlyKey: @YES }];
    for (NSURL* u in urls)
        if ([u path]) files.add (torq::String::fromUTF8 ([[u path] UTF8String]));
    return files;
}

- (torq::Component*) findFileDropTargetAt:(NSPoint)pt files:(const torq::StringArray&)files
{
    if (! peerState || ! peerState->root || files.isEmpty()) return nullptr;
    auto* hit = peerState->root->getComponentAt (static_cast<int> (pt.x), static_cast<int> (pt.y));
    if (! hit) hit = peerState->root;
    for (auto* c = hit; c != nullptr; c = c->getParentComponent())
        if (auto* t = dynamic_cast<torq::FileDragAndDropTarget*> (c))
            if (t->isInterestedInFileDrag (files))
                return c;
    return nullptr;
}

- (NSDragOperation) draggingEntered:(id<NSDraggingInfo>)sender
{
    if (! peerState || ! peerState->root) return NSDragOperationNone;
    const NSPoint pt = [self convertPoint:[sender draggingLocation] fromView:nil];
    const auto files = [self extractDraggedFiles:sender];
    peerState->activeDropFiles = files;
    auto* comp = [self findFileDropTargetAt:pt files:files];
    peerState->fileDropComp = comp;
    if (comp)
    {
        if (auto* t = dynamic_cast<torq::FileDragAndDropTarget*> (comp))
        {
            const auto lp = comp->getLocalPoint (peerState->root, torq::Point<float> (static_cast<float> (pt.x), static_cast<float> (pt.y))).roundToInt();
            t->fileDragEnter (files, lp.x, lp.y);
            return NSDragOperationCopy;
        }
    }
    return NSDragOperationNone;
}

- (NSDragOperation) draggingUpdated:(id<NSDraggingInfo>)sender
{
    if (! peerState || ! peerState->root) return NSDragOperationNone;
    const NSPoint pt = [self convertPoint:[sender draggingLocation] fromView:nil];
    const auto& files = peerState->activeDropFiles;
    auto* prev = peerState->fileDropComp.getComponent();
    auto* comp = [self findFileDropTargetAt:pt files:files];
    if (prev != comp)
    {
        if (prev)
            if (auto* ptgt = dynamic_cast<torq::FileDragAndDropTarget*> (prev))
                ptgt->fileDragExit (files);
        peerState->fileDropComp = comp;
        if (comp)
            if (auto* ntgt = dynamic_cast<torq::FileDragAndDropTarget*> (comp))
            {
                const auto lp = comp->getLocalPoint (peerState->root, torq::Point<float> (static_cast<float> (pt.x), static_cast<float> (pt.y))).roundToInt();
                ntgt->fileDragEnter (files, lp.x, lp.y);
            }
    }
    else if (comp)
    {
        if (auto* tgt = dynamic_cast<torq::FileDragAndDropTarget*> (comp))
        {
            const auto lp = comp->getLocalPoint (peerState->root, torq::Point<float> (static_cast<float> (pt.x), static_cast<float> (pt.y))).roundToInt();
            tgt->fileDragMove (files, lp.x, lp.y);
        }
    }
    return comp ? NSDragOperationCopy : NSDragOperationNone;
}

- (void) draggingExited:(id<NSDraggingInfo>)sender
{
    (void) sender;
    if (! peerState) return;
    if (auto* prev = peerState->fileDropComp.getComponent())
        if (auto* ptgt = dynamic_cast<torq::FileDragAndDropTarget*> (prev))
            ptgt->fileDragExit (peerState->activeDropFiles);
    peerState->fileDropComp = nullptr;
    peerState->activeDropFiles.clear();
}

- (BOOL) performDragOperation:(id<NSDraggingInfo>)sender
{
    if (! peerState || ! peerState->root) return NO;
    const NSPoint pt = [self convertPoint:[sender draggingLocation] fromView:nil];
    const auto files = [self extractDraggedFiles:sender];
    auto* comp = [self findFileDropTargetAt:pt files:files];
    peerState->fileDropComp = nullptr;
    peerState->activeDropFiles.clear();
    if (comp)
    {
        if (auto* tgt = dynamic_cast<torq::FileDragAndDropTarget*> (comp))
        {
            const auto lp = comp->getLocalPoint (peerState->root, torq::Point<float> (static_cast<float> (pt.x), static_cast<float> (pt.y))).roundToInt();
            tgt->filesDropped (files, lp.x, lp.y);
            return YES;
        }
    }
    return NO;
}

- (BOOL) isFlipped { return YES; }
- (BOOL) isOpaque { return (peerState && peerState->allowTransparency) ? NO : YES; }
- (BOOL) acceptsFirstResponder { return YES; }

- (void) updateTrackingAreas
{
    [super updateTrackingAreas];
    for (NSTrackingArea* ta in [self trackingAreas])
        [self removeTrackingArea:ta];
    NSTrackingArea* area = [[NSTrackingArea alloc] initWithRect:self.bounds
                                                        options:(NSTrackingMouseMoved | NSTrackingMouseEnteredAndExited
                                                                 | NSTrackingActiveInActiveApp | NSTrackingInVisibleRect)
                                                          owner:self
                                                       userInfo:nil];
    [self addTrackingArea:area];
}

- (void) drawRect: (NSRect) dirtyRect
{
    if (! peerState || ! peerState->root)
        return;

    const CGFloat scale = (self.window && self.window.backingScaleFactor > 0.0) ? self.window.backingScaleFactor : 2.0;
    const int w = std::max (1, static_cast<int> (std::lround (self.bounds.size.width)));
    const int h = std::max (1, static_cast<int> (std::lround (self.bounds.size.height)));
    const int pw = std::max (1, static_cast<int> (std::lround (static_cast<double> (w) * scale)));
    const int ph = std::max (1, static_cast<int> (std::lround (static_cast<double> (h) * scale)));

    const bool resizedBuf = (! peerState->framebuffer.isValid()
                             || peerState->framebuffer.getWidth() != pw
                             || peerState->framebuffer.getHeight() != ph);
    if (resizedBuf)
        peerState->framebuffer = torq::Image (torq::Image::ARGB, pw, ph, true);

    // Intersect dirtyRect with view bounds (expand 1 logical px for AA fringes)
    const int lx0 = resizedBuf ? 0 : std::max (0, static_cast<int> (std::floor (dirtyRect.origin.x)) - 1);
    const int ly0 = resizedBuf ? 0 : std::max (0, static_cast<int> (std::floor (dirtyRect.origin.y)) - 1);
    const int lx1 = resizedBuf ? w : std::min (w, static_cast<int> (std::ceil (dirtyRect.origin.x + dirtyRect.size.width)) + 1);
    const int ly1 = resizedBuf ? h : std::min (h, static_cast<int> (std::ceil (dirtyRect.origin.y + dirtyRect.size.height)) + 1);
    if (lx0 >= lx1 || ly0 >= ly1)
        return;

    if (peerState->allowTransparency)
    {
        if (auto* clearBuf = peerState->framebuffer.rawBuffer(); clearBuf && clearBuf->isValid())
            std::fill (clearBuf->rgba.begin(), clearBuf->rgba.end(), static_cast<uint8_t> (0));
    }

    {
        torq::Graphics g (peerState->framebuffer);
        if (std::abs (scale - 1.0) > 1.0e-5)
            g.addTransform (torq::AffineTransform::scale (static_cast<float> (scale)));
        g.reduceClipRegion ({ lx0, ly0, lx1 - lx0, ly1 - ly0 });
        peerState->root->paintEntireComponent (g, true);
    }

    for (auto* nvc : torq::NSViewComponent::activeList())
        if (nvc && nvc->getTopLevelComponent() == peerState->root)
            nvc->syncPlatformView();

    auto* buf = peerState->framebuffer.rawBuffer();
    if (! buf || ! buf->isValid())
        return;

    const int px0 = std::max (0, static_cast<int> (std::floor (static_cast<double> (lx0) * scale)));
    const int py0 = std::max (0, static_cast<int> (std::floor (static_cast<double> (ly0) * scale)));
    const int px1 = std::min (buf->width, static_cast<int> (std::ceil (static_cast<double> (lx1) * scale)));
    const int py1 = std::min (buf->height, static_cast<int> (std::ceil (static_cast<double> (ly1) * scale)));
    const int subW = px1 - px0;
    const int subH = py1 - py0;
    if (subW <= 0 || subH <= 0)
        return;

    const size_t rowBytes = static_cast<size_t> (buf->width) * 4u;
    const size_t startOff = static_cast<size_t> (py0) * rowBytes + static_cast<size_t> (px0) * 4u;
    const size_t dataLen  = buf->rgba.size() - startOff;

    CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
    CGDataProviderRef prov = CGDataProviderCreateWithData (nullptr, buf->rgba.data() + startOff, dataLen, nullptr);
    const CGBitmapInfo alphaInfo = peerState->allowTransparency
                                       ? static_cast<CGBitmapInfo> (kCGImageAlphaLast)
                                       : static_cast<CGBitmapInfo> (kCGImageAlphaNoneSkipLast);
    CGImageRef cgImg = CGImageCreate (static_cast<size_t> (subW),
                                      static_cast<size_t> (subH),
                                      8, 32,
                                      rowBytes,
                                      cs,
                                      static_cast<CGBitmapInfo> (kCGBitmapByteOrderDefault) | alphaInfo,
                                      prov, nullptr, false, kCGRenderingIntentDefault);
    if (cgImg)
    {
        CGContextRef ctx = NSGraphicsContext.currentContext.CGContext;
        const NSRect dstRect = NSMakeRect (static_cast<CGFloat> (px0) / scale,
                                           static_cast<CGFloat> (py0) / scale,
                                           static_cast<CGFloat> (subW) / scale,
                                           static_cast<CGFloat> (subH) / scale);
        CGContextSaveGState (ctx);
        CGContextTranslateCTM (ctx, 0.0, dstRect.origin.y * 2.0 + dstRect.size.height);
        CGContextScaleCTM (ctx, 1.0, -1.0);
        CGContextDrawImage (ctx, dstRect, cgImg);
        CGContextRestoreGState (ctx);
        CGImageRelease (cgImg);
    }
    CGDataProviderRelease (prov);
    CGColorSpaceRelease (cs);
}

- (torq::MouseEvent) buildEvent:(NSEvent*)ev forComp:(torq::Component*)target rootPt:(torq::Point<float>)rp left:(BOOL)left right:(BOOL)right middle:(BOOL)middle
{
    torq::MouseInputSource src;
    const NSPoint scr = [NSEvent mouseLocation];
    src.screenPos = { static_cast<float> (scr.x), static_cast<float> (torq::primaryScreenHeight() - scr.y) };
    torq::Desktop::getInstance().setMainMousePosition (src.screenPos);

    const auto localPos = target ? target->getLocalPoint (peerState->root, rp) : rp;
    const auto localDown = target ? target->getLocalPoint (peerState->root, peerState->downRootPos) : peerState->downRootPos;
    const auto mods = torq::macModsFromEvent (ev.modifierFlags, left, right, middle);
    torq::ModifierKeys::setCurrentModifiers (mods);
    const auto now = torq::Time::getCurrentTime();
    NSInteger clicks = 0;
    switch (ev.type)
    {
        case NSEventTypeLeftMouseDown:
        case NSEventTypeLeftMouseUp:
        case NSEventTypeLeftMouseDragged:
        case NSEventTypeRightMouseDown:
        case NSEventTypeRightMouseUp:
        case NSEventTypeRightMouseDragged:
        case NSEventTypeOtherMouseDown:
        case NSEventTypeOtherMouseUp:
        case NSEventTypeOtherMouseDragged:
            clicks = std::max<NSInteger> (1, ev.clickCount);
            break;
        default:
            clicks = 0;
            break;
    }
    return torq::MouseEvent (src, localPos, mods, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                             target, target, now, localDown, peerState->downTime,
                             static_cast<int> (clicks), peerState->dragged);
}

- (void) handleMouseDown:(NSEvent*)ev left:(BOOL)isLeft right:(BOOL)isRight middle:(BOOL)isMiddle
{
    if (! peerState || ! peerState->root) return;
    [self.window makeFirstResponder:self];
    const NSPoint pt = [self convertPoint:ev.locationInWindow fromView:nil];
    const torq::Point<float> rp { static_cast<float> (pt.x), static_cast<float> (pt.y) };
    auto* hit = peerState->root->getComponentAt (static_cast<int> (pt.x), static_cast<int> (pt.y));
    peerState->mouseGrab = hit;
    peerState->downRootPos = rp;
    peerState->downTime = torq::Time::getCurrentTime();
    peerState->dragged = false;
    torq::Component::pressedComponent() = hit;
    if (hit)
    {
        torq::Component::SafePointer<torq::Component> safeHit (hit);
        torq::Component* focusTarget = nullptr;
        for (auto* p = hit; p != nullptr; p = p->getParentComponent())
        {
            if (p->getWantsKeyboardFocus())
            {
                focusTarget = p;
                break;
            }
        }
        if (focusTarget != nullptr)
        {
            if (focusTarget->getMouseClickGrabsKeyboardFocus())
                focusTarget->grabKeyboardFocus();
        }
        else if (auto* prevFocused = torq::Component::getCurrentlyFocusedComponent())
        {
            prevFocused->giveAwayKeyboardFocus();
        }
        if (! peerState || ! peerState->root || ! safeHit.getComponent()) return;
        auto me = [self buildEvent:ev forComp:safeHit.getComponent() rootPt:rp left:isLeft right:isRight middle:isMiddle];
        safeHit->mouseDown (me);
        if (safeHit.getComponent())
            torq::Component::notifyMouseListeners (safeHit.getComponent(), torq::Component::MouseListenerOp::down, me);
        if (peerState && ev.clickCount >= 2 && safeHit.getComponent() && peerState->mouseGrab.getComponent() == safeHit.getComponent())
        {
            safeHit->mouseDoubleClick (me);
            if (safeHit.getComponent())
                torq::Component::notifyMouseListeners (safeHit.getComponent(), torq::Component::MouseListenerOp::doubleClick, me);
        }
        if (safeHit.getComponent())
            safeHit->repaint();
    }
    else if (auto* prevFocused = torq::Component::getCurrentlyFocusedComponent())
    {
        prevFocused->giveAwayKeyboardFocus();
    }
}

- (void) handleMouseDrag:(NSEvent*)ev left:(BOOL)isLeft right:(BOOL)isRight middle:(BOOL)isMiddle
{
    if (! peerState || ! peerState->root) return;
    auto* target = peerState->mouseGrab.getComponent();
    if (! target) return;
    const NSPoint pt = [self convertPoint:ev.locationInWindow fromView:nil];
    const torq::Point<float> rp { static_cast<float> (pt.x), static_cast<float> (pt.y) };
    if (rp.getDistanceFrom (peerState->downRootPos) >= 3.0f)
        peerState->dragged = true;
    auto me = [self buildEvent:ev forComp:target rootPt:rp left:isLeft right:isRight middle:isMiddle];
    torq::Component::SafePointer<torq::Component> safeTarget (target);
    target->mouseDrag (me);
    if (safeTarget.getComponent())
        torq::Component::notifyMouseListeners (safeTarget.getComponent(), torq::Component::MouseListenerOp::drag, me);
    if (! peerState || ! peerState->root) return;
    if (auto* dnd = torq::DragAndDropContainer::activeContainer(); dnd && dnd->isDragAndDropActive())
        dnd->updateDragOver (peerState->root, rp);
}

- (void) handleMouseUp:(NSEvent*)ev left:(BOOL)isLeft right:(BOOL)isRight middle:(BOOL)isMiddle
{
    if (! peerState || ! peerState->root) return;
    const NSPoint pt = [self convertPoint:ev.locationInWindow fromView:nil];
    const torq::Point<float> rp { static_cast<float> (pt.x), static_cast<float> (pt.y) };
    if (auto* dnd = torq::DragAndDropContainer::activeContainer(); dnd && dnd->isDragAndDropActive())
        dnd->finishDrag (peerState->root, rp);

    if (! peerState || ! peerState->root)
    {
        torq::Component::pressedComponent() = nullptr;
        return;
    }
    torq::Component::SafePointer<torq::Component> safeTarget (peerState->mouseGrab.getComponent());
    peerState->mouseGrab = nullptr;
    torq::Component::pressedComponent() = nullptr;
    if (safeTarget.getComponent())
    {
        auto me = [self buildEvent:ev forComp:safeTarget.getComponent() rootPt:rp left:isLeft right:isRight middle:isMiddle];
        safeTarget->mouseUp (me);
        if (safeTarget.getComponent())
            torq::Component::notifyMouseListeners (safeTarget.getComponent(), torq::Component::MouseListenerOp::up, me);
        if (safeTarget.getComponent())
            safeTarget->repaint();
    }
    if (! peerState || ! peerState->root) return;
    auto* nowHit = peerState->root->getComponentAt (static_cast<int> (pt.x), static_cast<int> (pt.y));
    peerState->hovered = nowHit;
    torq::Component::hoveredComponent() = nowHit;
    if (nowHit)
        [torq::macCursorFor (torq::effectiveCursorFor (nowHit)) set];
    else
        [[NSCursor arrowCursor] set];
}

- (void) mouseDown:(NSEvent*)ev         { [self handleMouseDown:ev left:YES right:NO middle:NO]; }
- (void) rightMouseDown:(NSEvent*)ev    { [self handleMouseDown:ev left:NO right:YES middle:NO]; }
- (void) otherMouseDown:(NSEvent*)ev    { [self handleMouseDown:ev left:NO right:NO middle:(ev.buttonNumber == 2)]; }
- (void) mouseDragged:(NSEvent*)ev      { [self handleMouseDrag:ev left:YES right:NO middle:NO]; }
- (void) rightMouseDragged:(NSEvent*)ev { [self handleMouseDrag:ev left:NO right:YES middle:NO]; }
- (void) otherMouseDragged:(NSEvent*)ev { [self handleMouseDrag:ev left:NO right:NO middle:(ev.buttonNumber == 2)]; }
- (void) mouseUp:(NSEvent*)ev           { [self handleMouseUp:ev left:YES right:NO middle:NO]; }
- (void) rightMouseUp:(NSEvent*)ev      { [self handleMouseUp:ev left:NO right:YES middle:NO]; }
- (void) otherMouseUp:(NSEvent*)ev      { [self handleMouseUp:ev left:NO right:NO middle:(ev.buttonNumber == 2)]; }

- (void) mouseMoved:(NSEvent*)ev
{
    if (! peerState || ! peerState->root) return;
    const NSPoint pt = [self convertPoint:ev.locationInWindow fromView:nil];
    const torq::Point<float> rp { static_cast<float> (pt.x), static_cast<float> (pt.y) };
    torq::Component::SafePointer<torq::Component> safeHit (peerState->root->getComponentAt (static_cast<int> (pt.x), static_cast<int> (pt.y)));
    torq::Component::SafePointer<torq::Component> safePrev (peerState->hovered.getComponent());
    if (safePrev.getComponent() != safeHit.getComponent())
    {
        torq::Component::hoveredComponent() = safeHit.getComponent();
        if (safePrev.getComponent())
        {
            auto mePrev = [self buildEvent:ev forComp:safePrev.getComponent() rootPt:rp left:NO right:NO middle:NO];
            safePrev->mouseExit (mePrev);
            if (safePrev.getComponent())
                torq::Component::notifyMouseListeners (safePrev.getComponent(), torq::Component::MouseListenerOp::exit, mePrev);
            if (safePrev.getComponent())
                safePrev->repaint();
        }
        if (! peerState || ! peerState->root) return;
        peerState->hovered = safeHit.getComponent();
        torq::Component::hoveredComponent() = safeHit.getComponent();
        if (safeHit.getComponent())
        {
            auto meHit = [self buildEvent:ev forComp:safeHit.getComponent() rootPt:rp left:NO right:NO middle:NO];
            safeHit->mouseEnter (meHit);
            if (safeHit.getComponent())
                torq::Component::notifyMouseListeners (safeHit.getComponent(), torq::Component::MouseListenerOp::enter, meHit);
            if (safeHit.getComponent())
            {
                auto meMove = [self buildEvent:ev forComp:safeHit.getComponent() rootPt:rp left:NO right:NO middle:NO];
                safeHit->mouseMove (meMove);
                if (safeHit.getComponent())
                    torq::Component::notifyMouseListeners (safeHit.getComponent(), torq::Component::MouseListenerOp::move, meMove);
            }
            if (safeHit.getComponent())
            {
                safeHit->repaint();
                [torq::macCursorFor (torq::effectiveCursorFor (safeHit.getComponent())) set];
            }
        }
        else
        {
            [[NSCursor arrowCursor] set];
        }
    }
    else if (safeHit.getComponent())
    {
        auto meHit = [self buildEvent:ev forComp:safeHit.getComponent() rootPt:rp left:NO right:NO middle:NO];
        safeHit->mouseMove (meHit);
        if (safeHit.getComponent())
            torq::Component::notifyMouseListeners (safeHit.getComponent(), torq::Component::MouseListenerOp::move, meHit);
        if (safeHit.getComponent())
            [torq::macCursorFor (torq::effectiveCursorFor (safeHit.getComponent())) set];
    }
}

- (void) mouseExited:(NSEvent*)ev
{
    if (! peerState) return;
    torq::Component::SafePointer<torq::Component> safePrev (peerState->hovered.getComponent());
    peerState->hovered = nullptr;
    torq::Component::hoveredComponent() = nullptr;
    if (safePrev.getComponent())
    {
        auto me = [self buildEvent:ev forComp:safePrev.getComponent() rootPt:{ 0.0f, 0.0f } left:NO right:NO middle:NO];
        safePrev->mouseExit (me);
        if (safePrev.getComponent())
            torq::Component::notifyMouseListeners (safePrev.getComponent(), torq::Component::MouseListenerOp::exit, me);
        if (safePrev.getComponent())
            safePrev->repaint();
    }
    [[NSCursor arrowCursor] set];
}

- (void) scrollWheel:(NSEvent*)ev
{
    if (! peerState || ! peerState->root) return;
    NSPoint winPt = ev.locationInWindow;
    if (self.window && ev.window != self.window)
        winPt = [self.window convertPointFromScreen:[NSEvent mouseLocation]];
    NSPoint pt = [self convertPoint:winPt fromView:nil];
    if (self.window && ! NSPointInRect (pt, self.bounds))
    {
        const NSPoint fallbackWin = [self.window convertPointFromScreen:[NSEvent mouseLocation]];
        const NSPoint fallbackPt = [self convertPoint:fallbackWin fromView:nil];
        if (NSPointInRect (fallbackPt, self.bounds))
            pt = fallbackPt;
    }
    const torq::Point<float> rp { static_cast<float> (pt.x), static_cast<float> (pt.y) };
    auto* hit = peerState->root->getComponentAt (static_cast<int> (pt.x), static_cast<int> (pt.y));
    if (! hit) hit = peerState->root;

    const double rawX = std::abs (ev.scrollingDeltaX) > 1.0e-5 ? ev.scrollingDeltaX : ev.deltaX;
    const double rawY = std::abs (ev.scrollingDeltaY) > 1.0e-5 ? ev.scrollingDeltaY : ev.deltaY;

    torq::MouseWheelDetails wd;
    if (ev.hasPreciseScrollingDeltas)
    {
        constexpr float smoothScale = 1.0f / 100.0f;
        wd.deltaX = static_cast<float> (rawX) * smoothScale;
        wd.deltaY = static_cast<float> (rawY) * smoothScale;
    }
    else
    {
        auto scaleStep = [] (double raw) -> float {
            if (std::abs (raw) < 1.0e-5) return 0.0f;
            const float s = static_cast<float> (raw) * 0.25f;
            if (std::abs (s) < 0.25f) return s > 0.0f ? 0.25f : -0.25f;
            return s;
        };
        wd.deltaX = scaleStep (rawX);
        wd.deltaY = scaleStep (rawY);
    }
    wd.isReversed = ev.directionInvertedFromDevice;
    wd.isSmooth = ev.hasPreciseScrollingDeltas;
    wd.isInertial = (ev.momentumPhase != NSEventPhaseNone);

    torq::TooltipWindow::hideAllTooltips();
    auto meHit = [self buildEvent:ev forComp:hit rootPt:rp left:NO right:NO middle:NO];
    torq::Component::SafePointer<torq::Component> safeHit (hit);
    hit->mouseWheelMove (meHit, wd);
    if (safeHit.getComponent())
        torq::Component::notifyMouseListeners (safeHit.getComponent(), torq::Component::MouseListenerOp::wheel, meHit, &wd);
    if (safeHit.getComponent())
        [torq::macCursorFor (torq::effectiveCursorFor (safeHit.getComponent())) set];
}

- (void) magnifyWithEvent:(NSEvent*)ev
{
    if (! peerState || ! peerState->root) return;
    const NSPoint pt = [self convertPoint:ev.locationInWindow fromView:nil];
    const torq::Point<float> rp { static_cast<float> (pt.x), static_cast<float> (pt.y) };
    auto* hit = peerState->root->getComponentAt (static_cast<int> (pt.x), static_cast<int> (pt.y));
    if (! hit) hit = peerState->root;
    const float factor = static_cast<float> (1.0 + ev.magnification);
    if (factor <= 0.0f) return;
    auto meHit = [self buildEvent:ev forComp:hit rootPt:rp left:NO right:NO middle:NO];
    hit->mouseMagnify (meHit, factor);
}

- (BOOL) dispatchTorqKeyEvent:(NSEvent*)ev
{
    if (! peerState || ! peerState->root) return NO;
    torq::torq_wchar ch = 0;
    const int code = torq::macKeyCodeToTorq (ev, ch);
    if (code == 0) return NO;
    const auto mods = torq::macModsFromEvent (ev.modifierFlags);
    torq::ModifierKeys::setCurrentModifiers (mods);
    torq::KeyPress::setKeyCurrentlyDown (code, true);
    if (ch >= 32 && ch < 127)
        torq::KeyPress::setKeyCurrentlyDown (static_cast<int> (ch), true);
    const torq::KeyPress kp (code, mods, ch);

    bool handled = torq::Component::dispatchKeyPressedToTree (peerState->root, kp);
    // Support Cmd+Shift+= (Cmd++) as an alias for Cmd+= when Cmd+Shift+= is unbound
    if (! handled && peerState && peerState->root && mods.isCommandDown() && mods.isShiftDown() && (code == '=' || code == '+'))
    {
        const torq::KeyPress unshifted ('=', mods.withoutFlags (torq::ModifierKeys::shiftModifier), '=');
        handled = torq::Component::dispatchKeyPressedToTree (peerState->root, unshifted);
    }
    // Support Shift+{ / Shift+} matching [ / ] bindings (e.g. Cmd+Shift+[ / Cmd+Shift+])
    if (! handled && peerState && peerState->root && mods.isShiftDown() && (code == '{' || code == '}'))
    {
        const int unshiftedCode = (code == '{') ? '[' : ']';
        const torq::KeyPress bracketKp (unshiftedCode, mods, static_cast<torq::torq_wchar> (unshiftedCode));
        handled = torq::Component::dispatchKeyPressedToTree (peerState->root, bracketKp);
    }
    if (peerState && peerState->root)
        torq::Component::dispatchKeyStateChangedToTree (peerState->root, true);
    return handled ? YES : NO;
}

- (BOOL) performKeyEquivalent:(NSEvent*)ev
{
    if (! peerState || ! peerState->root || ! self.window || ! self.window.isKeyWindow)
        return NO;
    if (ev.type != NSEventTypeKeyDown)
        return NO;
    const NSEventModifierFlags flags = ev.modifierFlags;
    if ((flags & (NSEventModifierFlagCommand | NSEventModifierFlagControl)) == 0)
        return NO;
    if ([self dispatchTorqKeyEvent:ev])
        return YES;
    return [super performKeyEquivalent:ev];
}

- (void) keyDown:(NSEvent*)ev
{
    [self dispatchTorqKeyEvent:ev];
}

- (void) keyUp:(NSEvent*)ev
{
    if (! peerState || ! peerState->root) return;
    torq::torq_wchar ch = 0;
    const int code = torq::macKeyCodeToTorq (ev, ch);
    const auto mods = torq::macModsFromEvent (ev.modifierFlags);
    torq::ModifierKeys::setCurrentModifiers (mods);
    if (code != 0)
        torq::KeyPress::setKeyCurrentlyDown (code, false);
    if (ch >= 32 && ch < 127)
        torq::KeyPress::setKeyCurrentlyDown (static_cast<int> (ch), false);

    if (peerState && peerState->root)
        torq::Component::dispatchKeyStateChangedToTree (peerState->root, false);
}

- (void) flagsChanged:(NSEvent*)ev
{
    if (! peerState || ! peerState->root) return;
    const auto mods = torq::macModsFromEvent (ev.modifierFlags);
    torq::Component::dispatchModifierKeysChangedToTree (peerState->root, mods);
    if (peerState && peerState->root)
        torq::Component::dispatchKeyStateChangedToTree (peerState->root, false);
}

@end

namespace torq
{
namespace
{
    class OpenPanelPreviewPeer final : public ComponentPeer
    {
    public:
        explicit OpenPanelPreviewPeer (TorqMacView* v) : view (v) {}
        void repaint() override
        {
            if (view) [view setNeedsDisplay:YES];
        }
    private:
        __weak TorqMacView* view = nil;
    };
}
}

@interface TorqOpenPanelDelegate : NSObject <NSOpenSavePanelDelegate>
{
@public
    torq::Component::SafePointer<torq::FilePreviewComponent> preview;
    torq::MacPeerState previewState;
}
@property (nonatomic, strong) TorqMacView* previewView;
@end

@implementation TorqOpenPanelDelegate
- (void) dealloc
{
    if (self.previewView) self.previewView->peerState = nullptr;
    if (auto* p = preview.getComponent()) p->detachPeer();
}
- (void) panelSelectionDidChange:(id)sender
{
    if (! preview.getComponent()) return;
    NSOpenPanel* panel = (NSOpenPanel*) sender;
    NSURL* url = [[panel URLs] firstObject];
    if (! url) url = [panel URL];
    torq::File selected = (url && [url path]) ? torq::File (torq::String::fromUTF8 ([[url path] UTF8String])) : torq::File();
    preview->selectedFileChanged (selected);
    if (self.previewView) [self.previewView setNeedsDisplay:YES];
}
@end

@interface TorqMacWindow : NSWindow
{
@public
    BOOL torqCanBecomeKey;
}
@end

@implementation TorqMacWindow
- (BOOL) canBecomeKeyWindow { return torqCanBecomeKey || [super canBecomeKeyWindow]; }
@end

@interface TorqMacWindowDelegate : NSObject <NSWindowDelegate>
{
@public
    torq::MacPeerState* peerState;
}
@end

@implementation TorqMacWindowDelegate

- (void) windowDidResize:(NSNotification*)note
{
    if (! peerState || ! peerState->root || peerState->inNativeResizeOrMove) return;
    NSWindow* win = note.object;
    const NSRect content = [win contentRectForFrameRect:win.frame];
    const int w = std::max (1, static_cast<int> (std::lround (content.size.width)));
    const int h = std::max (1, static_cast<int> (std::lround (content.size.height)));
    const int x = static_cast<int> (std::lround (content.origin.x));
    const int y = static_cast<int> (std::lround (torq::primaryScreenHeight() - (content.origin.y + content.size.height)));
    peerState->inNativeResizeOrMove = true;
    peerState->root->setBounds (x, y, w, h);
    peerState->inNativeResizeOrMove = false;
    [win.contentView setNeedsDisplay:YES];
}

- (void) windowDidMove:(NSNotification*)note
{
    if (! peerState || ! peerState->root || peerState->inNativeResizeOrMove) return;
    NSWindow* win = note.object;
    const NSRect content = [win contentRectForFrameRect:win.frame];
    const int w = std::max (1, static_cast<int> (std::lround (content.size.width)));
    const int h = std::max (1, static_cast<int> (std::lround (content.size.height)));
    const int x = static_cast<int> (std::lround (content.origin.x));
    const int y = static_cast<int> (std::lround (torq::primaryScreenHeight() - (content.origin.y + content.size.height)));
    peerState->inNativeResizeOrMove = true;
    peerState->root->setBounds (x, y, w, h);
    peerState->inNativeResizeOrMove = false;
}

- (void) windowDidChangeBackingProperties:(NSNotification*)note
{
    if (! peerState) return;
    NSWindow* win = note.object;
    if (peerState->ownerPeer && win && win.backingScaleFactor > 0.0)
        peerState->ownerPeer->setPlatformScaleFactor (win.backingScaleFactor);
    if (win) [win.contentView setNeedsDisplay:YES];
}

- (void) windowDidBecomeKey:(NSNotification*)note
{
    (void) note;
    torq::clearAllMacMouseGrabs();
    [[NSCursor arrowCursor] set];
    if (! peerState || ! peerState->root) return;
    if (auto* rw = dynamic_cast<torq::ResizableWindow*> (peerState->root))
        rw->activeWindowStatusChanged();
}

- (void) windowDidResignKey:(NSNotification*)note
{
    (void) note;
    torq::KeyPress::clearCurrentlyDownKeys();
    torq::TooltipWindow::hideAllTooltips();
    if (! peerState || ! peerState->root) return;
    if (peerState->hovered.getComponent() && torq::Component::hoveredComponent() == peerState->hovered.getComponent())
        torq::Component::hoveredComponent() = nullptr;
    peerState->hovered = nullptr;
    if (auto* cb = dynamic_cast<torq::CallOutBox*> (peerState->root))
    {
        cb->dismiss();
        return;
    }
    if (auto* rw = dynamic_cast<torq::ResizableWindow*> (peerState->root))
        rw->activeWindowStatusChanged();
}

- (BOOL) windowShouldClose:(NSWindow*)sender
{
    (void) sender;
    if (! peerState || ! peerState->root) return YES;
    if (auto* dw = dynamic_cast<torq::DocumentWindow*> (peerState->root))
    {
        dw->closeButtonPressed();
        return NO;
    }
    if (peerState->root->isCurrentlyModal())
    {
        peerState->root->exitModalState (0);
        return NO;
    }
    peerState->root->setVisible (false);
    return NO;
}

@end

@interface TorqMenuTarget : NSObject
@property (nonatomic, copy) void (^handler)(void);
- (void) invoke:(id)sender;
@end

@implementation TorqMenuTarget
- (void) invoke:(id)sender
{
    (void) sender;
    if (self.handler) self.handler();
}
@end

namespace torq
{
    static void refreshMacMenuForDelegate (NSMenu* menu, int topIdx, NSString* title, NSMutableArray<TorqMenuTarget*>* targets);
    static void syncMacMainMenuOnLaunch();
    static int gOpenMenuDepth = 0;
}

@interface TorqMenuDelegate : NSObject <NSMenuDelegate>
@property (nonatomic, assign) int topLevelIndex;
@property (nonatomic, copy) NSString* menuTitle;
@property (nonatomic, strong) NSMutableArray<TorqMenuTarget*>* targets;
@end

@implementation TorqMenuDelegate
- (void) menuNeedsUpdate:(NSMenu*)menu
{
    if (! self.targets) self.targets = [NSMutableArray array];
    torq::refreshMacMenuForDelegate (menu, self.topLevelIndex, self.menuTitle, self.targets);
}
- (void) menuWillOpen:(NSMenu*)menu
{
    (void) menu;
    ++torq::gOpenMenuDepth;
}
- (void) menuDidClose:(NSMenu*)menu
{
    (void) menu;
    if (torq::gOpenMenuDepth > 0) --torq::gOpenMenuDepth;
}
@end

@interface TorqAppDelegate : NSObject <NSApplicationDelegate>
@property (nonatomic, strong) NSTimer* pumpTimer;
@end

@implementation TorqAppDelegate

- (void) applicationDidFinishLaunching:(NSNotification*)note
{
    (void) note;
    torq::syncMacMainMenuOnLaunch();
}

- (void) applicationDidResignActive:(NSNotification*)note
{
    (void) note;
    torq::KeyPress::clearCurrentlyDownKeys();
    torq::clearAllMacMouseGrabs();
    torq::Component::hoveredComponent() = nullptr;
    torq::TooltipWindow::hideAllTooltips();
}

- (void) tickPump:(NSTimer*)timer
{
    (void) timer;
    tq::MessageLoop::instance().dispatchPending (false);
    if (tq::MessageLoop::instance().quitRequested())
    {
        [NSApp stop:nil];
        NSEvent* wake = [NSEvent otherEventWithType:NSEventTypeApplicationDefined
                                           location:NSZeroPoint
                                      modifierFlags:0
                                          timestamp:0
                                       windowNumber:0
                                            context:nil
                                            subtype:0
                                              data1:0
                                              data2:0];
        [NSApp postEvent:wake atStart:YES];
    }
}

- (NSApplicationTerminateReply) applicationShouldTerminate:(NSApplication*)sender
{
    (void) sender;
    if (auto* app = torq::TorqApplication::getInstance())
    {
        app->systemRequestedQuit();
        return NSTerminateCancel;
    }
    return NSTerminateNow;
}

- (BOOL) application:(NSApplication*)sender openFile:(NSString*)filename
{
    (void) sender;
    if (auto* app = torq::TorqApplication::getInstance(); app && filename)
    {
        torq::String p = torq::String::fromUTF8 ([filename UTF8String]);
        app->anotherInstanceStarted (p.containsChar (' ') ? p.quoted() : p);
        return YES;
    }
    return NO;
}

- (void) application:(NSApplication*)sender openFiles:(NSArray<NSString*>*)filenames
{
    (void) sender;
    if (auto* app = torq::TorqApplication::getInstance(); app && filenames)
    {
        torq::String cmd;
        for (NSString* f in filenames)
        {
            if (cmd.isNotEmpty()) cmd += " ";
            torq::String p = torq::String::fromUTF8 ([f UTF8String]);
            cmd += p.containsChar (' ') ? p.quoted() : p;
        }
        if (cmd.isNotEmpty()) app->anotherInstanceStarted (cmd);
    }
    [NSApp replyToOpenOrPrint:NSApplicationDelegateReplySuccess];
}

@end

namespace torq
{
namespace
{
    id<NSOpenSavePanelDelegate> attachOpenPanelPreview (NSOpenPanel* panel, FilePreviewComponent* preview)
    {
        if (! panel || ! preview) return nil;
        TorqOpenPanelDelegate* del = [[TorqOpenPanelDelegate alloc] init];
        del->preview = preview;
        const int w = jmax (260, preview->getWidth());
        const int h = jmax (56, preview->getHeight());
        preview->setSize (w, h);
        preview->setVisible (true);
        del->previewState.root = preview;
        TorqMacView* acc = [[TorqMacView alloc] initWithFrame:NSMakeRect (0, 0, w, h)];
        acc->peerState = &del->previewState;
        del.previewView = acc;
        preview->attachPeer (std::make_unique<OpenPanelPreviewPeer> (acc));
        panel.accessoryView = acc;
        panel.delegate = del;
        return del;
    }

    class TorqMacPeer final : public ComponentPeer
    {
    public:
        TorqMacPeer (Component& owner, int styleFlags)
        {
            state.root = &owner;
            state.ownerPeer = this;
            activeMacPeerStates().push_back (&state);
            @autoreleasepool
            {
                NSWindowStyleMask mask = NSWindowStyleMaskBorderless;
                if ((styleFlags & windowHasTitleBar) != 0)
                {
                    mask = NSWindowStyleMaskTitled | NSWindowStyleMaskResizable;
                    if ((styleFlags & windowHasCloseButton) != 0)    mask |= NSWindowStyleMaskClosable;
                    if ((styleFlags & windowHasMinimiseButton) != 0) mask |= NSWindowStyleMaskMiniaturizable;
                }
                const auto b = owner.getBounds();
                const int w = jmax (200, b.getWidth());
                const int h = jmax (120, b.getHeight());
                const CGFloat scrH = primaryScreenHeight();
                const NSRect rect = NSMakeRect (b.getX(), scrH - (b.getY() + h), w, h);

                TorqMacWindow* torqWin = [[TorqMacWindow alloc] initWithContentRect:rect
                                                                          styleMask:mask
                                                                            backing:NSBackingStoreBuffered
                                                                              defer:NO];
                ignoresClicks = ((styleFlags & windowIgnoresMouseClicks) != 0);
                torqWin->torqCanBecomeKey = ! ignoresClicks;
                window = torqWin;
                window.releasedWhenClosed = NO;
                window.hasShadow = ((styleFlags & windowHasDropShadow) != 0) || ((styleFlags & windowHasTitleBar) != 0);
                window.appearance = [NSAppearance appearanceNamed:NSAppearanceNameDarkAqua];
                window.acceptsMouseMovedEvents = YES;
                window.ignoresMouseEvents = ignoresClicks ? YES : NO;
                if ((styleFlags & windowHasTitleBar) == 0
                    && (dynamic_cast<TooltipWindow*> (&owner) != nullptr
                        || dynamic_cast<CallOutBox*> (&owner) != nullptr))
                {
                    state.allowTransparency = true;
                    window.opaque = NO;
                    window.backgroundColor = [NSColor clearColor];
                }
                if ((styleFlags & windowHasTitleBar) != 0)
                {
                    if ((styleFlags & windowHasMaximiseButton) != 0)
                        window.collectionBehavior = NSWindowCollectionBehaviorFullScreenPrimary;
                    else
                        window.collectionBehavior = NSWindowCollectionBehaviorFullScreenAuxiliary;
                }
                if (owner.isAlwaysOnTop() || ignoresClicks)
                    window.level = NSFloatingWindowLevel;
                if (owner.getName().isNotEmpty())
                    window.title = [NSString stringWithUTF8String:owner.getName().toRawUTF8()];

                view = [[TorqMacView alloc] initWithFrame:NSMakeRect (0, 0, w, h)];
                view->peerState = &state;
                window.contentView = view;

                delegate = [[TorqMacWindowDelegate alloc] init];
                delegate->peerState = &state;
                window.delegate = delegate;

                setNativeHandle ((__bridge void*) view);
                setPlatformScaleFactor (window.backingScaleFactor > 0.0 ? window.backingScaleFactor : 2.0);
            }
        }

        ~TorqMacPeer() override
        {
            auto& states = activeMacPeerStates();
            states.erase (std::remove (states.begin(), states.end(), &state), states.end());
            @autoreleasepool
            {
                if (view)     view->peerState = nullptr;
                if (delegate) delegate->peerState = nullptr;
                NSWindow* win = window;
                TorqMacView* v = view;
                TorqMacWindowDelegate* del = delegate;
                window = nil;
                view = nil;
                delegate = nil;
                if (win)
                {
                    // Detach delegate immediately and order the window off-screen, then defer
                    // [win close] and release past the current CA/NSWMWindowCoordinator XPC
                    // transaction so rapid modal window create/close cycles never corrupt
                    // WindowManagement's transaction collection on macOS.
                    auto teardown = ^{
                        @autoreleasepool
                        {
                            win.delegate = nil;
                            [win orderOut:nil];
                            dispatch_after (dispatch_time (DISPATCH_TIME_NOW, static_cast<int64_t> (50 * NSEC_PER_MSEC)),
                                            dispatch_get_main_queue(), ^{
                                @autoreleasepool
                                {
                                    (void) v;
                                    (void) del;
                                    [win close];
                                }
                            });
                        }
                    };
                    if ([NSThread isMainThread])
                        teardown();
                    else
                        dispatch_async (dispatch_get_main_queue(), teardown);
                }
            }
        }

        void setBounds (Rectangle<int> r) override
        {
            if (state.inNativeResizeOrMove || ! window) return;
            @autoreleasepool
            {
                const int w = jmax (1, r.getWidth());
                const int h = jmax (1, r.getHeight());
                const CGFloat scrH = primaryScreenHeight();
                const NSRect content = NSMakeRect (r.getX(), scrH - (r.getY() + h), w, h);
                const NSRect frame = [window frameRectForContentRect:content];
                state.inNativeResizeOrMove = true;
                [window setFrame:frame display:YES];
                state.inNativeResizeOrMove = false;
            }
        }

        void setVisible (bool v) override
        {
            if (! window) return;
            @autoreleasepool
            {
                if (v)
                {
                    if (ignoresClicks)
                    {
                        [window orderFront:nil];
                    }
                    else
                    {
                        [window makeKeyAndOrderFront:nil];
                        [NSApp activateIgnoringOtherApps:YES];
                    }
                    [view setNeedsDisplay:YES];
                }
                else
                {
                    [window orderOut:nil];
                }
            }
        }

        void setTitle (const String& t) override
        {
            if (! window) return;
            @autoreleasepool
            {
                NSString* s = [NSString stringWithUTF8String:t.toRawUTF8()];
                if (s) window.title = s;
            }
        }

        void toFront (bool setFocus) override
        {
            if (! window) return;
            @autoreleasepool
            {
                if (setFocus)
                {
                    [window makeKeyAndOrderFront:nil];
                    [NSApp activateIgnoringOtherApps:YES];
                }
                else
                {
                    [window orderFront:nil];
                }
            }
        }

        void repaint() override
        {
            if (! view) return;
            @autoreleasepool
            {
                if ([NSThread isMainThread])
                {
                    [view setNeedsDisplay:YES];
                }
                else
                {
                    TorqMacView* v = view;
                    dispatch_async (dispatch_get_main_queue(), ^{ [v setNeedsDisplay:YES]; });
                }
            }
        }

        void repaint (Rectangle<int> area) override
        {
            if (! view || area.isEmpty()) return;
            const NSRect r = NSMakeRect (area.getX(), area.getY(), area.getWidth(), area.getHeight());
            @autoreleasepool
            {
                if ([NSThread isMainThread])
                {
                    [view setNeedsDisplayInRect:r];
                }
                else
                {
                    TorqMacView* v = view;
                    dispatch_async (dispatch_get_main_queue(), ^{ [v setNeedsDisplayInRect:r]; });
                }
            }
        }

        void setResizable (bool r) override
        {
            if (! window) return;
            @autoreleasepool
            {
                NSWindowStyleMask m = window.styleMask;
                if (r) m |= NSWindowStyleMaskResizable;
                else   m &= ~NSWindowStyleMaskResizable;
                window.styleMask = m;
            }
        }

        void setResizeLimits (int minW, int minH, int maxW, int maxH) override
        {
            if (! window) return;
            @autoreleasepool
            {
                window.contentMinSize = NSMakeSize (jmax (1, minW), jmax (1, minH));
                window.contentMaxSize = NSMakeSize (jmax (minW, maxW), jmax (minH, maxH));
            }
        }

        void setFullScreen (bool fs) override
        {
            if (! window) return;
            @autoreleasepool
            {
                const bool currentlyFs = (window.styleMask & NSWindowStyleMaskFullScreen) != 0;
                if (currentlyFs != fs)
                    [window toggleFullScreen:nil];
            }
        }

        bool isFullScreen() const override
        {
            return window ? ((window.styleMask & NSWindowStyleMaskFullScreen) != 0) : false;
        }

        void setAlwaysOnTop (bool onTop) override
        {
            if (! window) return;
            @autoreleasepool
            {
                window.level = onTop ? NSFloatingWindowLevel : NSNormalWindowLevel;
            }
        }

        void setMouseCursor (const MouseCursor& c) override
        {
            if (! window) return;
            @autoreleasepool
            {
                [macCursorFor (c) set];
            }
        }

        void setMinimised (bool b) override
        {
            if (! window) return;
            @autoreleasepool
            {
                if (b) [window miniaturize:nil];
                else   [window deminiaturize:nil];
            }
        }

        bool isMinimised() const override
        {
            return window ? (window.isMiniaturized == YES) : false;
        }

        bool isFocused() const override
        {
            return window ? (window.isKeyWindow == YES) : false;
        }

    private:
        MacPeerState state;
        NSWindow* window = nil;
        TorqMacView* view = nil;
        TorqMacWindowDelegate* delegate = nil;
        bool ignoresClicks = false;
    };

    static MenuBarModel* gMacMenuModel = nullptr;
    static PopupMenu gMacExtraAppleMenu;
    static NSMutableArray<TorqMenuTarget*>* gMenuTargets = nil;
    static NSMutableArray<TorqMenuDelegate*>* gMenuDelegates = nil;
    static NSArray* gRetainedPrevTargets = nil;
    static NSArray* gRetainedPrevDelegates = nil;

    static void applyShortcutToItem (NSMenuItem* mi, ApplicationCommandManager* mgr, CommandID cmdId)
    {
        if (! mgr || cmdId == 0) return;
        const auto keys = mgr->getKeyMappings()->getKeyPressesAssignedToCommand (cmdId);
        if (keys.isEmpty()) return;
        const auto& kp = keys[0];
        // Never bind bare letters or Shift-only keys to NSMenu: AppKit would steal them
        // before TextEditors and the QWERTY instrument keyboard can receive keyDown:.
        if (! kp.getModifiers().isCommandDown() && ! kp.getModifiers().isCtrlDown())
            return;
        const int kc = kp.getKeyCode();
        NSString* eq = nil;
        auto fnStr = [] (unichar u) -> NSString* { return [NSString stringWithCharacters:&u length:1]; };
        if (kc >= 33 && kc < 127)
        {
            char buf[2] = { static_cast<char> (std::tolower (kc)), 0 };
            eq = [NSString stringWithUTF8String:buf];
        }
        else if (kc == KeyPress::backspaceKey) eq = @"\b";
        else if (kc == KeyPress::deleteKey)    eq = fnStr (NSDeleteFunctionKey);
        else if (kc == KeyPress::returnKey)    eq = @"\r";
        else if (kc == KeyPress::tabKey)       eq = @"\t";
        else if (kc == KeyPress::spaceKey)     eq = @" ";
        else if (kc == KeyPress::leftKey)      eq = fnStr (NSLeftArrowFunctionKey);
        else if (kc == KeyPress::rightKey)     eq = fnStr (NSRightArrowFunctionKey);
        else if (kc == KeyPress::upKey)        eq = fnStr (NSUpArrowFunctionKey);
        else if (kc == KeyPress::downKey)      eq = fnStr (NSDownArrowFunctionKey);
        else if (kc == KeyPress::homeKey)      eq = fnStr (NSHomeFunctionKey);
        else if (kc == KeyPress::endKey)       eq = fnStr (NSEndFunctionKey);
        else if (kc == KeyPress::pageUpKey)    eq = fnStr (NSPageUpFunctionKey);
        else if (kc == KeyPress::pageDownKey)  eq = fnStr (NSPageDownFunctionKey);
        if (! eq) return;
        mi.keyEquivalent = eq;
        NSEventModifierFlags mask = 0;
        if (kp.getModifiers().isCommandDown()) mask |= NSEventModifierFlagCommand;
        if (kp.getModifiers().isShiftDown())   mask |= NSEventModifierFlagShift;
        if (kp.getModifiers().isAltDown())     mask |= NSEventModifierFlagOption;
        if (kp.getModifiers().isCtrlDown())    mask |= NSEventModifierFlagControl;
        mi.keyEquivalentModifierMask = mask;
    }

    static NSMenu* buildNSMenu (const PopupMenu& pm, NSString* title, int topIdx,
                                MenuBarModel* barModel, NSMutableArray<TorqMenuTarget*>* targets,
                                int* chosenOut = nullptr);

    static void populateNSMenu (NSMenu* menu, const PopupMenu& pm, int topIdx,
                                MenuBarModel* barModel, NSMutableArray<TorqMenuTarget*>* targets,
                                int* chosenOut = nullptr)
    {
        menu.autoenablesItems = NO;
        for (const auto& item : pm.getItems())
        {
            if (item.isSeparator)
            {
                [menu addItem:[NSMenuItem separatorItem]];
                continue;
            }
            NSString* label = [NSString stringWithUTF8String:item.text.toRawUTF8()];
            if (! label) label = @"";
            if (item.isSectionHeader)
            {
                NSMenuItem* hdr = [[NSMenuItem alloc] initWithTitle:label action:nil keyEquivalent:@""];
                hdr.enabled = NO;
                [menu addItem:hdr];
                continue;
            }
            NSMenuItem* mi = [[NSMenuItem alloc] initWithTitle:label action:nil keyEquivalent:@""];
            if (item.colour.getAlpha() > 0)
            {
                NSColor* col = [NSColor colorWithSRGBRed:static_cast<CGFloat> (item.colour.getRed())   / 255.0
                                                   green:static_cast<CGFloat> (item.colour.getGreen()) / 255.0
                                                    blue:static_cast<CGFloat> (item.colour.getBlue())  / 255.0
                                                   alpha:static_cast<CGFloat> (item.colour.getAlpha()) / 255.0];
                NSDictionary* attrs = @{ NSForegroundColorAttributeName: col,
                                         NSFontAttributeName: [NSFont menuFontOfSize:0] };
                mi.attributedTitle = [[NSAttributedString alloc] initWithString:label attributes:attrs];
            }
            mi.enabled = item.isEnabled ? YES : NO;
            mi.state = item.isTicked ? NSControlStateValueOn : NSControlStateValueOff;
            if (item.subMenu)
            {
                mi.submenu = buildNSMenu (*item.subMenu, label, topIdx, barModel, targets, chosenOut);
            }
            else
            {
                TorqMenuTarget* tgt = [[TorqMenuTarget alloc] init];
                const int itemId = item.itemID;
                const CommandID cmdId = item.commandId;
                ApplicationCommandManager* cmdMgr = item.commandManager;
                auto actionCopy = item.action;
                tgt.handler = ^{
                    if (chosenOut) *chosenOut = itemId;
                    if (actionCopy) actionCopy();
                    else if (cmdMgr && cmdId != 0) cmdMgr->invokeDirectly (cmdId, true);
                    else if (barModel && topIdx >= 0) barModel->menuItemSelected (itemId, topIdx);
                };
                mi.target = tgt;
                mi.action = @selector (invoke:);
                if (cmdMgr && cmdId != 0)
                    applyShortcutToItem (mi, cmdMgr, cmdId);
                [targets addObject:tgt];
            }
            [menu addItem:mi];
        }
    }

    static NSMenu* buildNSMenu (const PopupMenu& pm, NSString* title, int topIdx,
                                MenuBarModel* barModel, NSMutableArray<TorqMenuTarget*>* targets,
                                int* chosenOut)
    {
        NSMenu* menu = [[NSMenu alloc] initWithTitle:(title ? title : @"")];
        populateNSMenu (menu, pm, topIdx, barModel, targets, chosenOut);
        return menu;
    }

    static void rebuildMacMainMenu()
    {
        if (! desktopGuiActive()) return;
        if (! [NSThread isMainThread])
        {
            dispatch_async (dispatch_get_main_queue(), ^{ rebuildMacMainMenu(); });
            return;
        }
        if (gOpenMenuDepth > 0) return;
        @autoreleasepool
        {
            if (gMenuTargets)   gRetainedPrevTargets = [gMenuTargets copy];
            if (gMenuDelegates) gRetainedPrevDelegates = [gMenuDelegates copy];
            if (! gMenuTargets)   gMenuTargets = [NSMutableArray array];
            if (! gMenuDelegates) gMenuDelegates = [NSMutableArray array];
            [gMenuTargets removeAllObjects];
            [gMenuDelegates removeAllObjects];

            NSMenu* mainMenu = [[NSMenu alloc] initWithTitle:@"MainMenu"];
            NSString* appName = [[NSBundle mainBundle] objectForInfoDictionaryKey:@"CFBundleDisplayName"];
            if (! appName || [appName length] == 0)
                appName = [[NSBundle mainBundle] objectForInfoDictionaryKey:@"CFBundleName"];
            if (! appName || [appName length] == 0)
                appName = [[NSProcessInfo processInfo] processName];

            // Application menu
            NSMenuItem* appItem = [[NSMenuItem alloc] initWithTitle:appName action:nil keyEquivalent:@""];
            NSMenu* appMenu = buildNSMenu (gMacExtraAppleMenu, appName, -1, nullptr, gMenuTargets);
            if ([appMenu numberOfItems] > 0)
                [appMenu addItem:[NSMenuItem separatorItem]];
            NSMenuItem* hideItem = [[NSMenuItem alloc] initWithTitle:[@"Hide " stringByAppendingString:appName]
                                                              action:@selector (hide:)
                                                       keyEquivalent:@"h"];
            [appMenu addItem:hideItem];
            [appMenu addItem:[NSMenuItem separatorItem]];
            NSMenuItem* quitItem = [[NSMenuItem alloc] initWithTitle:[@"Quit " stringByAppendingString:appName]
                                                              action:@selector (terminate:)
                                                       keyEquivalent:@"q"];
            [appMenu addItem:quitItem];
            appItem.submenu = appMenu;
            [mainMenu addItem:appItem];

            if (gMacMenuModel)
            {
                const auto names = gMacMenuModel->getMenuBarNames();
                for (int i = 0; i < names.size(); ++i)
                {
                    NSString* title = [NSString stringWithUTF8String:names[i].toRawUTF8()];
                    if (! title) title = @"";
                    const auto pm = gMacMenuModel->getMenuForIndex (i, names[i]);
                    TorqMenuDelegate* del = [[TorqMenuDelegate alloc] init];
                    del.topLevelIndex = i;
                    del.menuTitle = title;
                    del.targets = [NSMutableArray array];
                    NSMenu* sub = buildNSMenu (pm, title, i, gMacMenuModel, del.targets);
                    sub.delegate = del;
                    [gMenuDelegates addObject:del];

                    NSMenuItem* topItem = [[NSMenuItem alloc] initWithTitle:title action:nil keyEquivalent:@""];
                    topItem.submenu = sub;
                    [mainMenu addItem:topItem];
                }
            }
            [NSApp setMainMenu:mainMenu];
        }
    }
}

static void refreshMacMenuForDelegate (NSMenu* menu, int topIdx, NSString* title, NSMutableArray<TorqMenuTarget*>* targets)
{
    if (! desktopGuiActive() || ! gMacMenuModel || ! menu) return;
    @autoreleasepool
    {
        const String name = title ? String::fromUTF8 ([title UTF8String]) : String();
        const auto pm = gMacMenuModel->getMenuForIndex (topIdx, name);
        gRetainedPrevTargets = [targets copy];
        [targets removeAllObjects];
        [menu removeAllItems];
        populateNSMenu (menu, pm, topIdx, gMacMenuModel, targets, nullptr);
    }
}

static void syncMacMainMenuOnLaunch()
{
    if (gMacMenuModel != nullptr)
        rebuildMacMainMenu();
}

void NSViewComponent::syncPlatformView()
{
    if (! desktopGuiActive() || ! viewHandle) return;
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
        NSView* child = (__bridge NSView*) viewHandle;
        auto* top = getTopLevelComponent();
        auto* topPeer = top ? top->getPeer() : nullptr;
        NSView* hostView = (topPeer && topPeer->getNativeHandle()) ? (__bridge NSView*) topPeer->getNativeHandle() : nil;
        if (! hostView || ! isShowing() || getBounds().isEmpty())
        {
            [child setHidden:YES];
            if ([child superview] != nil)
                [child removeFromSuperview];
            return;
        }
        const auto pos = localPointToGlobal ({ 0, 0 }) - top->getPosition();
        const NSRect frame = NSMakeRect (pos.x, pos.y, jmax (1, getWidth()), jmax (1, getHeight()));
        bool justAttached = false;
        if ([child superview] != hostView)
        {
            [hostView addSubview:child];
            justAttached = true;
        }
        if (! NSEqualRects ([child frame], frame))
            [child setFrame:frame];
        if ([child isHidden])
            [child setHidden:NO];
        if (justAttached && onAttachedToWindow)
            onAttachedToWindow();
    }
}

void NSViewComponent::detachPlatformView()
{
    if (! viewHandle) return;
    if (! desktopGuiActive()) return;
    void* raw = viewHandle;
    auto doDetach = [raw] {
        @autoreleasepool
        {
            NSView* child = (__bridge NSView*) raw;
            [child setHidden:YES];
            [child removeFromSuperview];
        }
    };
    if ([NSThread isMainThread]) doDetach();
    else dispatch_sync (dispatch_get_main_queue(), ^{ doDetach(); });
}

void NSViewComponent::resizeToFitView()
{
    if (! desktopGuiActive() || ! viewHandle || ! [NSThread isMainThread]) return;
    @autoreleasepool
    {
        NSView* child = (__bridge NSView*) viewHandle;
        const NSRect f = [child frame];
        if (f.size.width > 0 && f.size.height > 0)
            setSize (static_cast<int> (std::lround (f.size.width)), static_cast<int> (std::lround (f.size.height)));
    }
}

AudioProcessorEditor* createNativeHostedPluginEditor (AudioPluginInstance& owner, tq::AudioProcessor& inner)
{
    if (! desktopGuiActive() || ! [NSThread isMainThread] || ! inner.hasNativeEditor())
        return nullptr;

    @autoreleasepool
    {
        NSView* container = [[NSView alloc] initWithFrame:NSMakeRect (0, 0, 600, 400)];
        int w = 600, h = 400;
        void* nativeHandle = inner.createNativeEditorView ((__bridge void*) container, w, h);
        if (! nativeHandle)
            return nullptr;

        w = jmax (160, w);
        h = jmax (100, h);
        [container setFrame:NSMakeRect (0, 0, w, h)];

        class NativeMacPluginEditor final : public AudioProcessorEditor, private Timer
        {
        public:
            NativeMacPluginEditor (AudioPluginInstance& proc, tq::AudioProcessor& tqProc,
                                   NSView* containerView, void* handle, int initW, int initH)
                : AudioProcessorEditor (proc), innerProc (tqProc), container (containerView),
                  nativeHandle (handle), attachedToWindow (! tqProc.needsWindowBeforeAttach())
            {
                host.setView ((__bridge void*) container);
                addAndMakeVisible (host);
                setSize (initW, initH);
                Component::SafePointer<NativeMacPluginEditor> safe (this);
                host.onAttachedToWindow = [safe]()
                {
                    if (safe != nullptr)
                        safe->tryAttachToWindow();
                };
                innerProc.setNativeEditorResizeCallback ([safe] (int nw, int nh)
                {
                    if (safe == nullptr || nw <= 0 || nh <= 0) return;
                    safe->inPluginResize = true;
                    @autoreleasepool
                    {
                        if (safe->container)
                            [safe->container setFrameSize:NSMakeSize (nw, nh)];
                    }
                    safe->setSize (nw, nh);
                    if (auto* top = safe->getTopLevelComponent(); top != nullptr && top != safe.getComponent())
                        top->setSize (nw, nh);
                    safe->inPluginResize = false;
                });
                startTimerHz (30);
            }
            ~NativeMacPluginEditor() override
            {
                stopTimer();
                innerProc.setNativeEditorResizeCallback (nullptr);
                if (nativeHandle)
                {
                    innerProc.destroyNativeEditorView (nativeHandle);
                    nativeHandle = nullptr;
                }
                host.setView (nullptr);
                container = nil;
            }
            void tryAttachToWindow()
            {
                if (attachedToWindow || ! nativeHandle || container == nil)
                    return;
                host.syncPlatformView();
                @autoreleasepool
                {
                    if ([container window] == nil)
                        return;
                    attachedToWindow = true;
                    int nw = getWidth();
                    int nh = getHeight();
                    if (innerProc.attachNativeEditorViewToWindow ((__bridge void*) container, nw, nh))
                    {
                        nw = jmax (160, nw);
                        nh = jmax (100, nh);
                        if (nw != getWidth() || nh != getHeight())
                        {
                            inPluginResize = true;
                            [container setFrameSize:NSMakeSize (nw, nh)];
                            setSize (nw, nh);
                            if (auto* top = getTopLevelComponent(); top != nullptr && top != this)
                                top->setSize (nw, nh);
                            inPluginResize = false;
                        }
                    }
                }
            }
            void parentHierarchyChanged() override
            {
                tryAttachToWindow();
            }
            void visibilityChanged() override
            {
                if (isShowing())
                    tryAttachToWindow();
            }
            void resized() override
            {
                host.setBounds (getLocalBounds());
                tryAttachToWindow();
                if (! inPluginResize && attachedToWindow)
                    innerProc.resizeNativeEditorView (getWidth(), getHeight());
            }
            void timerCallback() override
            {
                if (attachedToWindow && nativeHandle != nullptr)
                    innerProc.idleNativeEditor();
            }
        private:
            tq::AudioProcessor& innerProc;
            NSView* container = nil;
            void* nativeHandle = nullptr;
            bool attachedToWindow = false;
            bool inPluginResize = false;
            NSViewComponent host;
        };

        return new NativeMacPluginEditor (owner, inner, container, nativeHandle, w, h);
    }
}

bool ComponentPeer::isDesktopGuiRunning() noexcept
{
    return desktopGuiActive();
}

void ComponentPeer::setDesktopGuiEnabledForTesting (bool enabled)
{
    @autoreleasepool
    {
        if (enabled)
        {
            [NSApplication sharedApplication];
            [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
            desktopGuiActive() = true;
        }
        else
        {
            desktopGuiActive() = false;
        }
    }
}

void ComponentPeer::pumpNativeEventLoop (int milliseconds)
{
    @autoreleasepool
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds (jmax (1, milliseconds));
        while (std::chrono::steady_clock::now() < deadline)
        {
            tq::MessageLoop::instance().runUntil (5);
            if ([NSThread isMainThread])
            {
                NSDate* until = [NSDate dateWithTimeIntervalSinceNow:0.01];
                while (NSEvent* ev = [NSApp nextEventMatchingMask:NSEventMaskAny
                                                        untilDate:until
                                                           inMode:NSDefaultRunLoopMode
                                                          dequeue:YES])
                {
                    [NSApp sendEvent:ev];
                    until = [NSDate distantPast];
                }
                [[NSRunLoop mainRunLoop] runMode:NSDefaultRunLoopMode beforeDate:[NSDate dateWithTimeIntervalSinceNow:0.005]];
            }
        }
    }
}

bool DragAndDropContainer::performExternalDragDropOfFiles (const StringArray& files, bool, Component* sourceComp, std::function<void()> callback)
{
    if (! desktopGuiActive() || files.isEmpty() || ! [NSThread isMainThread])
        return false;
    @autoreleasepool
    {
        NSView* hostView = nil;
        if (sourceComp)
            if (auto* top = sourceComp->getTopLevelComponent(); top && top->getPeer() && top->getPeer()->getNativeHandle())
                hostView = (__bridge NSView*) top->getPeer()->getNativeHandle();
        if (! hostView)
            hostView = [NSApp keyWindow].contentView;
        NSEvent* curEvent = [NSApp currentEvent];
        if (! hostView || ! curEvent)
            return false;

        NSMutableArray<NSDraggingItem*>* dragItems = [NSMutableArray array];
        const NSPoint loc = [hostView convertPoint:curEvent.locationInWindow fromView:nil];
        for (int i = 0; i < files.size(); ++i)
        {
            NSString* path = [NSString stringWithUTF8String:files[i].toRawUTF8()];
            if (! path) continue;
            NSURL* url = [NSURL fileURLWithPath:path];
            if (! url) continue;
            NSDraggingItem* item = [[NSDraggingItem alloc] initWithPasteboardWriter:url];
            NSImage* icon = [[NSWorkspace sharedWorkspace] iconForFile:path];
            if (! icon) icon = [NSImage imageNamed:NSImageNameMultipleDocuments];
            [item setDraggingFrame:NSMakeRect (loc.x - 16, loc.y - 16, 32, 32) contents:icon];
            [dragItems addObject:item];
        }
        if ([dragItems count] == 0)
            return false;

        static TorqExternalDragSource* gDragSrc = nil;
        gDragSrc = [[TorqExternalDragSource alloc] init];
        auto cbCopy = std::move (callback);
        gDragSrc.completion = ^{
            clearAllMacMouseGrabs();
            if (cbCopy) cbCopy();
        };
        clearAllMacMouseGrabs();
        [hostView beginDraggingSessionWithItems:dragItems event:curEvent source:gDragSrc];
        return true;
    }
}

std::unique_ptr<ComponentPeer> ComponentPeer::createPlatformPeer (Component& owner, int styleFlags, void*)
{
    if (! desktopGuiActive()) return nullptr;
    return std::make_unique<TorqMacPeer> (owner, styleFlags);
}

void Desktop::refreshPlatformDisplays()
{
    if (! desktopGuiActive()) return;
    @autoreleasepool
    {
        NSArray<NSScreen*>* screens = [NSScreen screens];
        if (! screens || [screens count] == 0) return;
        const CGFloat primaryH = screens[0].frame.size.height;
        disp.displays.clear();
        for (NSUInteger i = 0; i < [screens count]; ++i)
        {
            NSScreen* s = screens[i];
            const NSRect f = s.frame;
            const NSRect v = s.visibleFrame;
            Display d;
            d.totalArea = { static_cast<int> (std::lround (f.origin.x)),
                            static_cast<int> (std::lround (primaryH - (f.origin.y + f.size.height))),
                            static_cast<int> (std::lround (f.size.width)),
                            static_cast<int> (std::lround (f.size.height)) };
            d.userArea = { static_cast<int> (std::lround (v.origin.x)),
                           static_cast<int> (std::lround (primaryH - (v.origin.y + v.size.height))),
                           static_cast<int> (std::lround (v.size.width)),
                           static_cast<int> (std::lround (v.size.height)) };
            d.userBounds = d.userArea;
            d.scale = s.backingScaleFactor > 0.0 ? s.backingScaleFactor : 1.0;
            d.isMain = (i == 0);
            disp.displays.add (d);
        }
    }
}

void PopupMenu::showMenuAsync (const Options& opts, std::function<void (int)> cb) const
{
    if (! desktopGuiActive())
    {
        if (cb) cb (0);
        return;
    }
    @autoreleasepool
    {
        NSMutableArray<TorqMenuTarget*>* localTargets = [NSMutableArray array];
        int chosen = 0;
        NSMenu* menu = buildNSMenu (*this, @"", -1, nullptr, localTargets, &chosen);
        NSView* hostView = nil;
        NSPoint loc = [NSEvent mouseLocation];
        if (! opts.useMousePos && ! opts.targetArea.isEmpty())
        {
            loc = NSMakePoint (opts.targetArea.getX(),
                               primaryScreenHeight() - opts.targetArea.getBottom());
        }
        else if (! opts.useMousePos && opts.targetComp)
        {
            if (auto* top = opts.targetComp->getTopLevelComponent(); top && top->getPeer() && top->getPeer()->getNativeHandle())
            {
                hostView = (__bridge NSView*) top->getPeer()->getNativeHandle();
                const auto pt = opts.targetComp->localPointToGlobal ({ 0, opts.targetComp->getHeight() }) - top->getPosition();
                loc = NSMakePoint (pt.x, pt.y);
            }
        }
        clearAllMacMouseGrabs();
        [menu popUpMenuPositioningItem:nil atLocation:loc inView:hostView];
        clearAllMacMouseGrabs();
        if (cb) cb (chosen);
    }
}

void MenuBarModel::setMacMainMenu (MenuBarModel* model, const PopupMenu* extraAppleMenuItems, const String&)
{
    gMacMenuModel = model;
    gMacExtraAppleMenu = extraAppleMenuItems ? *extraAppleMenuItems : PopupMenu();
    rebuildMacMainMenu();
}

void MenuBarModel::menuItemsChanged()
{
    if (gMacMenuModel != this || ! desktopGuiActive())
        return;
    static std::atomic<bool> rebuildScheduled { false };
    if (rebuildScheduled.exchange (true))
        return;
    dispatch_after (dispatch_time (DISPATCH_TIME_NOW, static_cast<int64_t> (150 * NSEC_PER_MSEC)),
                    dispatch_get_main_queue(), ^{
                        rebuildScheduled.store (false);
                        if (gMacMenuModel != nullptr && gOpenMenuDepth == 0)
                            rebuildMacMainMenu();
                    });
}

void AlertWindow::showMessageBoxAsync (MessageBoxIconType icon, const String& title, const String& msg, const String& btn, Component*, ModalCallbackFunction::Callback* cb)
{
    if (! desktopGuiActive()) { if (cb) { cb->modalStateFinished (0); delete cb; } return; }
    @autoreleasepool
    {
        NSAlert* alert = [[NSAlert alloc] init];
        alert.alertStyle = (icon == MessageBoxIconType::WarningIcon) ? NSAlertStyleWarning : NSAlertStyleInformational;
        alert.messageText = [NSString stringWithUTF8String:title.toRawUTF8()];
        alert.informativeText = [NSString stringWithUTF8String:msg.toRawUTF8()];
        [alert addButtonWithTitle:[NSString stringWithUTF8String:(btn.isNotEmpty() ? btn : String ("OK")).toRawUTF8()]];
        [alert runModal];
    }
    if (cb) { cb->modalStateFinished (0); delete cb; }
}

void AlertWindow::showOkCancelBox (MessageBoxIconType icon, const String& title, const String& msg, const String& okText, const String& cancelText, Component*, ModalCallbackFunction::Callback* cb)
{
    if (! desktopGuiActive()) { if (cb) { cb->modalStateFinished (0); delete cb; } return; }
    int res = 0;
    @autoreleasepool
    {
        NSAlert* alert = [[NSAlert alloc] init];
        alert.alertStyle = (icon == MessageBoxIconType::WarningIcon) ? NSAlertStyleWarning : NSAlertStyleInformational;
        alert.messageText = [NSString stringWithUTF8String:title.toRawUTF8()];
        alert.informativeText = [NSString stringWithUTF8String:msg.toRawUTF8()];
        [alert addButtonWithTitle:[NSString stringWithUTF8String:(okText.isNotEmpty() ? okText : String ("OK")).toRawUTF8()]];
        [alert addButtonWithTitle:[NSString stringWithUTF8String:(cancelText.isNotEmpty() ? cancelText : String ("Cancel")).toRawUTF8()]];
        res = ([alert runModal] == NSAlertFirstButtonReturn) ? 1 : 0;
    }
    if (cb) { cb->modalStateFinished (res); delete cb; }
}

void AlertWindow::showYesNoCancelBox (MessageBoxIconType icon, const String& title, const String& msg, const String& yesText, const String& noText, const String& cancelText, Component*, ModalCallbackFunction::Callback* cb)
{
    if (! desktopGuiActive()) { if (cb) { cb->modalStateFinished (0); delete cb; } return; }
    int res = 0;
    @autoreleasepool
    {
        NSAlert* alert = [[NSAlert alloc] init];
        alert.alertStyle = (icon == MessageBoxIconType::WarningIcon) ? NSAlertStyleWarning : NSAlertStyleInformational;
        alert.messageText = [NSString stringWithUTF8String:title.toRawUTF8()];
        alert.informativeText = [NSString stringWithUTF8String:msg.toRawUTF8()];
        [alert addButtonWithTitle:[NSString stringWithUTF8String:(yesText.isNotEmpty() ? yesText : String ("Yes")).toRawUTF8()]];
        [alert addButtonWithTitle:[NSString stringWithUTF8String:(noText.isNotEmpty() ? noText : String ("No")).toRawUTF8()]];
        [alert addButtonWithTitle:[NSString stringWithUTF8String:(cancelText.isNotEmpty() ? cancelText : String ("Cancel")).toRawUTF8()]];
        const NSModalResponse r = [alert runModal];
        res = (r == NSAlertFirstButtonReturn) ? 1 : ((r == NSAlertSecondButtonReturn) ? 2 : 0);
    }
    if (cb) { cb->modalStateFinished (res); delete cb; }
}

void AlertWindow::showAsync (const MessageBoxOptions& opts, std::function<void (int)> cb)
{
    if (! desktopGuiActive()) { if (cb) cb (0); return; }
    int res = 0;
    @autoreleasepool
    {
        NSAlert* alert = [[NSAlert alloc] init];
        alert.alertStyle = (opts.icon == MessageBoxIconType::WarningIcon) ? NSAlertStyleWarning : NSAlertStyleInformational;
        alert.messageText = [NSString stringWithUTF8String:opts.title.toRawUTF8()];
        alert.informativeText = [NSString stringWithUTF8String:opts.message.toRawUTF8()];
        if (opts.button1.isNotEmpty()) [alert addButtonWithTitle:[NSString stringWithUTF8String:opts.button1.toRawUTF8()]];
        else                           [alert addButtonWithTitle:@"OK"];
        if (opts.button2.isNotEmpty()) [alert addButtonWithTitle:[NSString stringWithUTF8String:opts.button2.toRawUTF8()]];
        if (opts.button3.isNotEmpty()) [alert addButtonWithTitle:[NSString stringWithUTF8String:opts.button3.toRawUTF8()]];
        const int nBtns = opts.button3.isNotEmpty() ? 3 : (opts.button2.isNotEmpty() ? 2 : 1);
        const NSModalResponse r = [alert runModal];
        if (nBtns == 1)      res = 0;
        else if (nBtns == 2) res = (r == NSAlertFirstButtonReturn) ? 1 : 0;
        else                 res = (r == NSAlertFirstButtonReturn) ? 1 : ((r == NSAlertSecondButtonReturn) ? 2 : 0);
    }
    if (cb) cb (res);
}

int TorqApplication::runMain (int argc, char** argv, std::function<std::unique_ptr<TorqApplication>()> factory)
{
    MessageManager::getInstance()->setCurrentThreadAsMessageThread();
    String cmd;
    for (int i = 1; i < argc; ++i)
    {
        const String a (argv[i]);
        if (a.startsWith ("-psn_")) continue; // macOS LaunchServices process serial number
        if (cmd.isNotEmpty()) cmd += " ";
        cmd += a.containsChar (' ') ? a.quoted() : a;
    }
    activeCmdLine() = cmd;

    const bool isWorker = cmd.contains ("torqwave-plugin-scanner");
    auto app = factory();
    if (! app) return 1;
    activeInstance() = app.get();

    if (isWorker)
    {
        @autoreleasepool
        {
            desktopGuiActive() = false;
            [NSApplication sharedApplication];
            [NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
            char cwdBuf[16] {};
            if (::getcwd (cwdBuf, sizeof (cwdBuf)) != nullptr && std::strcmp (cwdBuf, "/") == 0)
            {
                NSString* tmp = NSTemporaryDirectory();
                if (tmp.length > 0)
                    (void) ::chdir (tmp.fileSystemRepresentation);
            }
            app->initialise (cmd);
            MessageManager::getInstance()->runDispatchLoop();
            app->shutdown();
        }
        activeInstance() = nullptr;
        return 0;
    }

    @autoreleasepool
    {
        desktopGuiActive() = true;
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
        TorqAppDelegate* appDelegate = [[TorqAppDelegate alloc] init];
        [NSApp setDelegate:appDelegate];

        tq::MessageLoop::instance().resetQuit();
        app->initialise (cmd);

        NSTimer* pump = [NSTimer timerWithTimeInterval:(1.0 / 60.0)
                                                target:appDelegate
                                              selector:@selector (tickPump:)
                                              userInfo:nil
                                               repeats:YES];
        [[NSRunLoop mainRunLoop] addTimer:pump forMode:NSRunLoopCommonModes];
        appDelegate.pumpTimer = pump;

        [NSApp activateIgnoringOtherApps:YES];
        [NSApp run];

        [pump invalidate];
        appDelegate.pumpTimer = nil;
        [NSApp setDelegate:nil];
        app->shutdown();
        tq::shutdownVst3Modules();
        tq::shutdownVst2Modules();
        desktopGuiActive() = false;
    }

    activeInstance() = nullptr;
    return 0;
}
}
