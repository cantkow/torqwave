#include "InstrumentPresets.h"

namespace InstrumentPresets
{
    Store::Store (torq::File f) : folder (std::move (f)) {}

    torq::File Store::folderFor (const torq::PluginDescription& d) const
    {
        return folder.getChildFile (torq::File::createLegalFileName (d.manufacturerName + " " + d.name + " (" + d.pluginFormatName + ")"));
    }

    torq::File Store::fileFor (const torq::PluginDescription& d, const torq::String& name) const
    {
        // A name differing only in case is the same preset.
        for (auto& f : folderFor (d).findChildFiles (torq::File::findFiles, false, torq::String ("*") + extension))
            if (auto xml = torq::XmlDocument::parse (f); xml != nullptr && xml->getStringAttribute ("name").equalsIgnoreCase (name.trim()))
                return f;

        return folderFor (d).getChildFile (torq::File::createLegalFileName (name.trim()) + extension);
    }

    torq::StringArray Store::getNames (const torq::PluginDescription& d) const
    {
        torq::StringArray names;

        for (auto& f : folderFor (d).findChildFiles (torq::File::findFiles, false, torq::String ("*") + extension))
            if (auto xml = torq::XmlDocument::parse (f); xml != nullptr && xml->hasTagName ("INSTRUMENTPRESET"))
                names.addIfNotAlreadyThere (xml->getStringAttribute ("name"), true);

        names.removeEmptyStrings();
        names.sortNatural();
        return names;
    }

    std::optional<torq::MemoryBlock> Store::load (const torq::PluginDescription& d, const torq::String& name) const
    {
        const auto file = fileFor (d, name);
        const auto xml = torq::XmlDocument::parse (file);

        if (xml == nullptr || ! xml->hasTagName ("INSTRUMENTPRESET") || ! xml->getStringAttribute ("name").equalsIgnoreCase (name.trim()))
            return std::nullopt;

        torq::MemoryBlock state;

        if (auto* s = xml->getChildByName ("STATE"); s == nullptr || ! state.fromBase64Encoding (s->getAllSubText()))
            return std::nullopt;

        return state;
    }

    bool Store::save (const torq::PluginDescription& d, const torq::String& name, const torq::MemoryBlock& state)
    {
        if (name.trim().isEmpty())
            return false;

        torq::XmlElement xml ("INSTRUMENTPRESET");
        xml.setAttribute ("name", name.trim());
        xml.setAttribute ("plugin", d.name);
        xml.setAttribute ("maker", d.manufacturerName);
        xml.setAttribute ("format", d.pluginFormatName);
        xml.createNewChildElement ("STATE")->addTextElement (state.toBase64Encoding());

        const auto file = fileFor (d, name);
        return file.getParentDirectory().createDirectory() && xml.writeTo (file);
    }

    bool Store::remove (const torq::PluginDescription& d, const torq::String& name)
    {
        const auto file = fileFor (d, name);
        return file.existsAsFile() && file.deleteFile();
    }

    Store& userStore()
    {
        static Store store (torq::File::getSpecialLocation (torq::File::userApplicationDataDirectory)
                                .getChildFile ("Torqwave").getChildFile ("Instrument Presets"));
        return store;
    }
}
