#pragma once

#include <torq/TorqHeader.h>

/** Named presets for instrument plug-ins: the plug-in's whole saved state (getStateInformation),
    so whatever it keeps there comes back, such as the kit a drum sampler has loaded. Many
    instruments don't show the host their own presets (Battery's kits, say, are only in its own
    browser); a preset saved here is how Torqwave, and Ask Torq, can choose one again.

    Kept as one file a preset, in a folder for each plug-in and format (an AU's state and its
    VST3's are not interchangeable). */
namespace InstrumentPresets
{
    inline constexpr const char* extension = ".tqinstrument";

    class Store
    {
    public:
        explicit Store (torq::File folder);

        /** The plug-in's presets' names, sorted, ignoring case. */
        torq::StringArray getNames (const torq::PluginDescription&) const;

        /** The saved state of the named preset (matched ignoring case), or nothing. */
        std::optional<torq::MemoryBlock> load (const torq::PluginDescription&, const torq::String& name) const;

        /** Saves (or replaces) the named preset; false if the name is empty or the file can't be written. */
        bool save (const torq::PluginDescription&, const torq::String& name, const torq::MemoryBlock& state);

        /** Removes the named preset; false if there was none or it can't be removed. */
        bool remove (const torq::PluginDescription&, const torq::String& name);

        torq::File getFolder() const    { return folder; }

    private:
        torq::File folderFor (const torq::PluginDescription&) const;
        torq::File fileFor (const torq::PluginDescription&, const torq::String& name) const;

        torq::File folder;
    };

    /** The user's instrument presets (in the app's data folder, beside the effects' Presets). */
    Store& userStore();
}
