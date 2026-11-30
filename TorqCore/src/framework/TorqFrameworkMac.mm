#include "torq/TorqHeader.h"

#import <AppKit/AppKit.h>
#import <Foundation/Foundation.h>
#include <sys/sysctl.h>
#include <unistd.h>

namespace torq
{
void Process::setDockIconVisible (bool visible)
{
    @autoreleasepool
    {
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:(visible ? NSApplicationActivationPolicyRegular
                                            : NSApplicationActivationPolicyAccessory)];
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

void FileChooser::launchAsync (int flags, std::function<void (const FileChooser&)> callback, FilePreviewComponent*)
{
    results.clear();
    @autoreleasepool
    {
        const bool isSave = (flags & FileBrowserComponent::saveMode) != 0;
        const bool canFiles = (flags & FileBrowserComponent::canSelectFiles) != 0;
        const bool canDirs  = (flags & FileBrowserComponent::canSelectDirectories) != 0;
        const bool multi    = (flags & FileBrowserComponent::canSelectMultipleItems) != 0;

        if (isSave)
        {
            NSSavePanel* panel = [NSSavePanel savePanel];
            if (dialogTitle.isNotEmpty())
                [panel setTitle:[NSString stringWithUTF8String:dialogTitle.toRawUTF8()]];
            if (initialFile.exists())
            {
                const auto dir = initialFile.isDirectory() ? initialFile : initialFile.getParentDirectory();
                [panel setDirectoryURL:[NSURL fileURLWithPath:[NSString stringWithUTF8String:dir.getFullPathName().toRawUTF8()]]];
                if (! initialFile.isDirectory())
                    [panel setNameFieldStringValue:[NSString stringWithUTF8String:initialFile.getFileName().toRawUTF8()]];
            }
            if ([panel runModal] == NSModalResponseOK && [panel URL])
                results.emplace_back (String::fromUTF8 ([[[panel URL] path] UTF8String]));
        }
        else
        {
            NSOpenPanel* panel = [NSOpenPanel openPanel];
            [panel setCanChooseFiles:(canFiles || ! canDirs)];
            [panel setCanChooseDirectories:canDirs];
            [panel setAllowsMultipleSelection:multi];
            if (dialogTitle.isNotEmpty())
                [panel setTitle:[NSString stringWithUTF8String:dialogTitle.toRawUTF8()]];
            if (initialFile.exists())
            {
                const auto dir = initialFile.isDirectory() ? initialFile : initialFile.getParentDirectory();
                [panel setDirectoryURL:[NSURL fileURLWithPath:[NSString stringWithUTF8String:dir.getFullPathName().toRawUTF8()]]];
            }
            if ([panel runModal] == NSModalResponseOK)
            {
                for (NSURL* u in [panel URLs])
                    if ([u path]) results.emplace_back (String::fromUTF8 ([[u path] UTF8String]));
            }
        }
    }
    if (callback) callback (*this);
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
}
