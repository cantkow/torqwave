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
}
