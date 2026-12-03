#pragma once

#include <torq/TorqHeader.h>

/** Menus of plug-ins to add: a submenu a format (Audio Units, then VST3, then any other), each with
    a submenu a maker, the plug-ins sorted by name. Items take ids from firstId (1: one more than
    the plug-in's index in the list given), so a menu can put its own items above them, or list
    the tail of a longer array (from its index firstId - 1) in a second menu. */
namespace PluginMenu
{
    inline torq::String formatTitle (const torq::String& format)
    {
        return format == "AudioUnit" ? torq::String ("Audio Units") : format;
    }

    inline void add (torq::PopupMenu& menu, const torq::Array<torq::PluginDescription>& types, int firstId = 1)
    {
        torq::StringArray formats;

        for (auto& t : types)
            formats.addIfNotAlreadyThere (t.pluginFormatName);

        const auto rank = [] (const torq::String& f)
        {
            return f == "AudioUnit" ? 0 : f == "VST3" ? 1 : f == "CLAP" ? 2 : f == "VST2" ? 3 : 4;
        };
        std::stable_sort (formats.begin(), formats.end(), [&rank] (const torq::String& a, const torq::String& b)
        {
            return rank (a) != rank (b) ? rank (a) < rank (b) : a.compareIgnoreCase (b) < 0;
        });

        for (auto& format : formats)
        {
            std::map<torq::String, std::vector<int>, std::function<bool (const torq::String&, const torq::String&)>> makers (
                [] (const torq::String& a, const torq::String& b) { return a.compareIgnoreCase (b) < 0; });

            for (int i = 0; i < types.size(); ++i)
                if (types.getReference (i).pluginFormatName == format)
                    makers[types.getReference (i).manufacturerName.trim().isEmpty() ? torq::String ("Unknown maker")
                                                                                     : types.getReference (i).manufacturerName.trim()].push_back (i);

            const auto title = formatTitle (format);
            const bool flattenSingleMaker = makers.size() == 1 && makers.begin()->first.equalsIgnoreCase (title);
            torq::PopupMenu byMaker;

            for (auto& [maker, indices] : makers)
            {
                std::sort (indices.begin(), indices.end(), [&types] (int a, int b)
                {
                    return types.getReference (a).name.compareIgnoreCase (types.getReference (b).name) < 0;
                });

                if (flattenSingleMaker)
                {
                    for (auto i : indices)
                        byMaker.addItem (firstId + i, types.getReference (i).name);
                }
                else
                {
                    torq::PopupMenu plugins;

                    for (auto i : indices)
                        plugins.addItem (firstId + i, types.getReference (i).name);

                    byMaker.addSubMenu (maker, plugins);
                }
            }

            menu.addSubMenu (title, byMaker);
        }
    }

    /** The index in types of the plug-in a menu result picked, or -1 for anything else. */
    inline int chosen (const torq::Array<torq::PluginDescription>& types, int result)
    {
        return torq::isPositiveAndBelow (result - 1, types.size()) ? result - 1 : -1;
    }
}
