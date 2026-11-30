#pragma once

#include <torq/TorqHeader.h>
#include "PreviousName.h"

/** File > Open Recent: the last files and sessions opened, newest first, kept in the settings
    between launches. */
namespace RecentFiles
{
    inline constexpr int maxFiles = 10;
    inline constexpr const char* settingsKey = "recentFiles";

    /** Reads the list kept in the settings. */
    inline void restore (torq::RecentlyOpenedFilesList& list, torq::PropertiesFile& settings)
    {
        list.setMaxNumberOfItems (maxFiles);
        list.restoreFromString (settings.getValue (settingsKey));
    }

    /** Puts a file at the top of the list (moving it there when it is already on it) and keeps
        the list in the settings. */
    inline void note (torq::RecentlyOpenedFilesList& list, const torq::File& file, torq::PropertiesFile& settings)
    {
        list.setMaxNumberOfItems (maxFiles);
        list.addFile (file);
        settings.setValue (settingsKey, list.toString());
    }

    inline void clear (torq::RecentlyOpenedFilesList& list, torq::PropertiesFile& settings)
    {
        list.clear();
        settings.setValue (settingsKey, list.toString());
    }

    /** The Open Recent submenu: an item for each file shown (those known to be there), with the
        id baseId plus its place in the list, then Clear Menu (baseId + maxFiles). */
    inline torq::PopupMenu createMenu (torq::RecentlyOpenedFilesList& list, int baseId, const std::function<bool (const torq::File&)>& shown)
    {
        torq::PopupMenu menu;

        for (int i = 0; i < list.getNumFiles(); ++i)
            if (const auto f = list.getFile (i); shown (f))
                menu.addItem (baseId + i, f.getFileName());

        if (list.getNumFiles() > 0)
        {
            menu.addSeparator();
            menu.addItem (baseId + maxFiles, "Clear Menu");
        }

        return menu;
    }

    inline bool isSession (const torq::File& file)        { return file.hasFileExtension ("tqsession") || file.hasFileExtension (PreviousName::sessionExtension); }

    /** File > Open's file patterns: the audio ones given, then sessions and projects (the
        project extension given), new names and old. */
    inline torq::String openPatterns (torq::String audio, const torq::String& projectExtension)
    {
        for (const auto& extension : { torq::String ("tqsession"), torq::String (PreviousName::sessionExtension), projectExtension,
                                       torq::String (PreviousName::projectExtension) })
            audio << (audio.isEmpty() ? "" : ";") << "*." << extension;

        return audio;
    }
}
