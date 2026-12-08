#pragma once

#include <torq/TorqHeader.h>

/** Words that differ between the systems Torqwave runs on, for text the user reads. */
namespace Platform
{
    /** The system's file browser: "Finder" on macOS, "Files" on iPadOS, "Explorer" on Windows. */
    inline torq::String fileManager()
    {
       #if TORQ_MAC
        return "Finder";
       #elif TORQ_IOS
        return "Files";
       #elif TORQ_WINDOWS
        return "Explorer";
       #else
        return "File Manager";
       #endif
    }

    /** The menu item that shows a file where it is kept. */
    inline torq::String showInFileManager()     { return "Show in " + fileManager(); }

    /** The system, as a name in a sentence. */
    inline torq::String systemName()
    {
       #if TORQ_MAC
        return "macOS";
       #elif TORQ_IOS
        return "iPadOS";
       #elif TORQ_WINDOWS
        return "Windows";
       #else
        return "the system";
       #endif
    }

    /** The plug-in formats Torqwave hosts here, as a phrase. */
    inline torq::String pluginFormats()
    {
       #if TORQ_MAC
        return "VST3, CLAP, Audio Unit, VST2 and LV2";
       #elif TORQ_IOS
        return "Audio Unit (AUv3)";
       #elif TORQ_WINDOWS
        return "VST3, CLAP and VST2";
       #else
        return "VST3, CLAP, VST2 and LV2";
       #endif
    }

    /** Text naming keys the Mac's way ("Cmd-K", "Option-drag"), with this system's names for them:
        on Windows and Linux the command key is Ctrl and Option is Alt. */
    inline torq::String keys (const torq::String& text)
    {
       #if TORQ_APPLE
        return text;
       #else
        return text.replace ("Cmd", "Ctrl").replace ("Option", "Alt");
       #endif
    }
}
