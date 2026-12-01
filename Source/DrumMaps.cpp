#include "DrumMaps.h"

namespace DrumMaps
{
Store::Store (torq::File f) : folder (std::move (f)) {}

torq::String Store::cleaned (const torq::String& name)
{
    return torq::File::createLegalFileName (name.replace (":", " -").replaceCharacters ("/\\", "  ")).trim().substring (0, 80).trim();
}

torq::File Store::fileFor (const torq::String& name) const
{
    return folder.getChildFile (cleaned (name) + extension);
}

torq::StringArray Store::names() const
{
    torq::StringArray found;

    for (auto& f : folder.findChildFiles (torq::File::findFiles, false, torq::String ("*") + extension))
        found.add (f.getFileNameWithoutExtension());

    found.sortNatural();
    return found;
}

std::vector<DrumSound> Store::load (const torq::String& name) const
{
    if (const auto xml = torq::XmlDocument::parse (fileFor (name)); xml != nullptr && xml->hasTagName ("DRUMMAP"))
        return DrumSound::read (*xml);

    return {};
}

torq::String Store::save (const torq::String& name, const std::vector<DrumSound>& map) const
{
    if (cleaned (name).isEmpty())
        return "The map needs a name.";

    if (! folder.createDirectory())
        return "Couldn't make the folder " + folder.getFullPathName() + ".";

    torq::XmlElement xml ("DRUMMAP");
    xml.setAttribute ("name", cleaned (name));
    DrumSound::write (map, xml);

    const auto file = fileFor (name);
    torq::TemporaryFile temp (file);

    if (! xml.writeTo (temp.getFile()) || ! temp.overwriteTargetFileWithTemporary())
        return "Couldn't write " + file.getFullPathName() + ".";

    return {};
}

bool Store::remove (const torq::String& name) const
{
    const auto file = fileFor (name);
    return file.existsAsFile() && file.deleteFile();
}

Store& userStore()
{
    static Store store (torq::File::getSpecialLocation (torq::File::userApplicationDataDirectory).getChildFile ("Torqwave").getChildFile ("Drum Maps"));
    return store;
}
}
