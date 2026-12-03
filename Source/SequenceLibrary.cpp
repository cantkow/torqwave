#include "SequenceLibrary.h"
#include "SequenceMidi.h"
#include "NoteTools.h"
#include "FactoryPresetData.h"
#include <tq/Deflate.h>
#include "PresetRenames.h"

namespace
{
    /** A factory style's name as it is now, for one saved before 0.22.0 renamed it ("Techno/Dark" or
        the genre alone, "Techno"); any other as it is. */
    torq::String renamedStyle (const torq::String& style)
    {
        for (auto& [before, now] : renamedStyles)
            if (style == before)
                return now;

        return style;
    }

    torq::File& chosenFolder()
    {
        static torq::File chosen;
        return chosen;
    }

    torq::File& chosenSearchesFile()
    {
        static torq::File chosen;
        return chosen;
    }

    bool& transposeSetting()
    {
        static bool on = false;
        return on;
    }

    torq::File& chosenFactoryFolder()
    {
        static torq::File chosen;
        return chosen;
    }

    /** A factory preset's place in factoryRatingsFile: its path below the presets' folder. */
    torq::String factoryKey (const torq::File& file)
    {
        return file.getRelativePathFrom (SequenceLibrary::factoryFolder()).replaceCharacter ('\\', '/');
    }

    std::unique_ptr<torq::XmlElement> factoryRatings()
    {
        auto xml = torq::XmlDocument::parse (SequenceLibrary::factoryRatingsFile());

        if (xml == nullptr || ! xml->hasTagName ("TORQWAVE_PRESET_RATINGS"))
            return std::make_unique<torq::XmlElement> ("TORQWAVE_PRESET_RATINGS");

        // A preset renamed since its rating was made keeps it under its new path (unless that has one).
        for (auto& [before, now] : renamedPresetPaths)
            if (auto* line = xml->getChildByAttribute ("path", before); line != nullptr && xml->getChildByAttribute ("path", now) == nullptr)
                line->setAttribute ("path", now);

        return xml;
    }

    /** Changes a factory preset's line in factoryRatingsFile (dropping it when it says nothing). */
    torq::String rewriteFactory (const torq::File& file, const std::function<void (torq::XmlElement&)>& change)
    {
        if (! file.existsAsFile())
            return file.getFileName() + " is not there.";

        auto xml = factoryRatings();
        const auto key = factoryKey (file);
        auto* line = xml->getChildByAttribute ("path", key);

        if (line == nullptr)
        {
            line = xml->createNewChildElement ("PRESET");
            line->setAttribute ("path", key);
        }

        change (*line);

        if (! line->hasAttribute ("rating") && ! line->hasAttribute ("favourite"))
            xml->removeChildElement (line, true);

        SequenceLibrary::factoryRatingsFile().getParentDirectory().createDirectory();
        return xml->writeTo (SequenceLibrary::factoryRatingsFile()) ? torq::String() : torq::String ("The presets' ratings could not be saved.");
    }

    bool isLibraryXml (const torq::XmlElement& xml)
    {
        return xml.hasTagName ("TORQWAVE_SEQUENCE") || xml.hasTagName ("TORQWAVE_KIT");
    }

    /** A file saved before sequences kept the time they were added keeps its file's creation
        time from now on, so rewriting it doesn't make it the newest. */
    void keepAdded (torq::XmlElement& xml, const torq::File& file)
    {
        if (xml.getStringAttribute ("added").getLargeIntValue() <= 0)
            xml.setAttribute ("added", torq::String (file.getCreationTime().toMilliseconds()));
    }

    /** Reads a sequence or kit, changes its XML, and writes it to `target` (its own file when none). */
    torq::String rewrite (const torq::File& file, const std::function<void (torq::XmlElement&)>& change, const torq::File& target = {})
    {
        const auto xml = torq::XmlDocument::parse (file);

        if (xml == nullptr || ! isLibraryXml (*xml))
            return file.getFileName() + " is not a sequence or a kit.";

        keepAdded (*xml, file);
        change (*xml);
        return SequenceFile::writeXml (*xml, target != torq::File() ? target : file);
    }
}

const std::vector<SequenceLibrary::Role>& SequenceLibrary::roles()
{
    static const std::vector<Role> all {
        { "Drums",   { "Full Grooves", "Kick", "Snare & Clap", "Hats & Tops", "Percussion", "Fills", "Breaks" } },
        { "Bass",    { "Sub", "Synth Bass", "Arp Bass", "Picked & Played" } },
        { "Harmony", { "Progressions", "Keys & Comping", "Stabs", "Strums" } },
        { "Pads",    { "Sustained", "Evolving", "Swells", "Drones" } },
        { "Arps",    { "Up & Down", "16th Sequences", "Plucks", "Gated" } },
        { "Melody",  { "Leads", "Hooks", "Counter-lines", "Bells & Mallets" } },
        { "SFX",     { "Risers", "Downlifters", "Impacts", "Sweeps", "Transitions", "Hits", "UI Sounds", "Stingers" } },
        { "Kits",    {} },
        { "Inbox",   {} },
    };

    return all;
}

torq::File SequenceLibrary::defaultFolder()
{
    return chosenFolder() != torq::File() ? chosenFolder() : standardFolder();
}

torq::File SequenceLibrary::standardFolder()
{
    return torq::File::getSpecialLocation (torq::File::userMusicDirectory).getChildFile ("Torqwave").getChildFile ("Sequences");
}

void SequenceLibrary::setChosenFolder (const torq::File& folder)
{
    chosenFolder() = folder;
}

torq::File SequenceLibrary::factoryFolder()
{
    if (chosenFactoryFolder() != torq::File())
        return chosenFactoryFolder();

    // One folder for each set of presets shipped, named for its contents.
    static const auto set = []
    {
        torq::uint64 h = 14695981039346656037ull;   // FNV-1a over the zip

        for (int i = 0; i < FactoryPresetData::factorypresets_zipSize; ++i)
            h = (h ^ (torq::uint8) FactoryPresetData::factorypresets_zip[i]) * 1099511628211ull;

        return torq::String::toHexString ((torq::int64) h);
    }();
    return torq::File::getSpecialLocation (torq::File::userApplicationDataDirectory)
        .getChildFile ("Torqwave").getChildFile ("Factory Presets").getChildFile (set);
}

void SequenceLibrary::setFactoryFolder (const torq::File& f)
{
    chosenFactoryFolder() = f;
}

bool SequenceLibrary::isFactory (const torq::File& f)
{
    return f.isAChildOf (factoryFolder());
}

torq::File SequenceLibrary::factoryRatingsFile()
{
    return factoryFolder().getSiblingFile ("Ratings.xml");
}

torq::String SequenceLibrary::unpackPresets (const void* zip, size_t size, const torq::File& into)
{
    const auto done = into.getChildFile (".complete");

    if (done.existsAsFile())
        return {};

    // Another set beside it is the one an earlier version shipped.
    for (const auto& other : into.getParentDirectory().findChildFiles (torq::File::findDirectories, false))
        if (other != into)
            other.deleteRecursively();

    into.deleteRecursively();

    if (! into.createDirectory())
        return "The presets' folder could not be made: " + into.getFullPathName();

    std::string zipError;
    const auto archive = tq::ZipArchive::open ({ reinterpret_cast<const uint8_t*> (zip), size }, &zipError);

    if (! archive || (archive->entries().empty() && size > 0))
        return "The presets the app ships could not be read.";

    if (! archive->extractToDirectory (into.getFullPathName().toStdString(), true, &zipError))
        return "The presets could not be unpacked: " + torq::String (zipError);

    for (const auto& found : torq::RangedDirectoryIterator (into, true, "*", torq::File::findFiles))
        found.getFile().setReadOnly (true);

    return done.create() ? torq::String() : torq::String ("The presets' folder could not be written.");
}

torq::String SequenceLibrary::unpackFactoryPresets()
{
    return unpackPresets (FactoryPresetData::factorypresets_zip, (size_t) FactoryPresetData::factorypresets_zipSize, factoryFolder());
}

SequenceLibrary::SequenceLibrary (torq::File f) : folder (std::move (f)) {}

bool SequenceLibrary::makeFolders() const
{
    if (! folder.createDirectory())
        return false;

    for (auto& role : roles())
    {
        folder.getChildFile (role.name).createDirectory();

        for (auto& sub : role.subRoles)
            folder.getChildFile (role.name).getChildFile (sub).createDirectory();
    }

    return true;
}

torq::File SequenceLibrary::folderFor (const torq::String& role, const torq::String& subRole) const
{
    for (auto& r : roles())
        if (r.name == role)
            return subRole.isNotEmpty() ? folder.getChildFile (r.name).getChildFile (torq::File::createLegalFileName (subRole))
                                        : folder.getChildFile (r.name);

    return folder.getChildFile ("Inbox");
}

torq::File SequenceLibrary::newFileFor (const torq::String& role, const torq::String& subRole, const torq::String& name) const
{
    return newFileIn (folderFor (role, subRole), name);
}

torq::File SequenceLibrary::newFileIn (const torq::File& dir, const torq::String& name, const char* extension)
{
    const auto base = torq::File::createLegalFileName (name.trim().isNotEmpty() ? name.trim() : torq::String ("Sequence"));
    auto file = dir.getChildFile (base + extension);

    if (! file.exists())
        return file;

    // If `base` itself already ends with a revision number ("Foo 2") and the base stem ("Foo")
    // exists in the same folder, continue numbering from that stem ("Foo 3", "Foo 4", ...) rather
    // than producing "Foo 2 2".
    torq::String stem = base;
    int nextNumber = 2;
    const int lastSpace = base.lastIndexOfChar (' ');
    if (lastSpace > 0)
    {
        const auto suffix = base.substring (lastSpace + 1);
        const int parsed = suffix.getIntValue();
        if (parsed >= 2 && torq::String (parsed) == suffix)
        {
            const auto candidateStem = base.substring (0, lastSpace).trimEnd();
            if (candidateStem.isNotEmpty() && dir.getChildFile (candidateStem + extension).exists())
            {
                stem = candidateStem;
                nextNumber = parsed + 1;
            }
        }
    }

    for (int n = nextNumber; file.exists(); ++n)
        file = dir.getChildFile (stem + " " + torq::String (n) + extension);

    return file;
}

torq::String SequenceLibrary::syncedDisplayName (const torq::String& requestedName, const torq::File& chosenFile)
{
    const auto trimmed = requestedName.trim().isNotEmpty() ? requestedName.trim() : torq::String ("Sequence");
    const auto legal = torq::File::createLegalFileName (trimmed);
    const auto fileStem = chosenFile.getFileNameWithoutExtension();

    if (fileStem == legal)
        return trimmed;

    if (fileStem.startsWith (legal + " "))
        return trimmed + fileStem.substring (legal.length());

    return fileStem.isNotEmpty() ? fileStem : trimmed;
}

std::vector<torq::StringArray> SequenceLibrary::folders() const
{
    std::vector<torq::StringArray> fixed, own;

    for (auto& role : roles())
    {
        fixed.push_back ({ role.name });

        for (auto& sub : role.subRoles)
            fixed.push_back ({ role.name, sub });
    }

    for (const auto& found : torq::RangedDirectoryIterator (folder, true, "*", torq::File::findDirectories))
    {
        torq::StringArray path;
        path.addTokens (found.getFile().getRelativePathFrom (folder), torq::File::getSeparatorString(), {});
        path.removeString (".");
        path.removeEmptyStrings();

        const auto underRole = ! path.isEmpty() && std::any_of (roles().begin(), roles().end(), [&] (auto& r) { return r.name == path[0]; });

        if (underRole && ! isFixed (path))
            own.push_back (path);
    }

    // Parents before children, by name: sorted as joined paths, with the separator lowest.
    std::sort (own.begin(), own.end(), [] (const torq::StringArray& a, const torq::StringArray& b)
    {
        for (int i = 0; i < torq::jmin (a.size(), b.size()); ++i)
            if (a[i] != b[i])
                return a[i].compareNatural (b[i]) < 0;

        return a.size() < b.size();
    });

    fixed.insert (fixed.end(), own.begin(), own.end());
    return fixed;
}

torq::StringArray SequenceLibrary::folderNames() const
{
    torq::StringArray names { "Inbox" };

    for (auto& path : folders())
        if (path[0] != "Inbox" || path.size() > 1)
            names.add (nameOf (path));

    // A folder of the user's goes after its role's fixed ones; keep each under its parent.
    torq::StringArray ordered;

    std::function<void (const torq::String&)> addWithChildren = [&] (const torq::String& n)
    {
        ordered.add (n);

        for (auto& child : names)
            if (! ordered.contains (child) && pathOf (child).size() == pathOf (n).size() + 1 && child.startsWith (n + " > "))
                addWithChildren (child);
    };

    for (auto& n : names)
        if (pathOf (n).size() == 1)
            addWithChildren (n);

    return ordered;
}

torq::StringArray SequenceLibrary::pathOf (const torq::String& folderName)
{
    torq::StringArray path;
    path.addTokens (folderName, ">", {});
    path.trim();
    path.removeEmptyStrings();
    return path;
}

torq::String SequenceLibrary::nameOf (const torq::StringArray& path)
{
    return path.joinIntoString (" > ");
}

torq::File SequenceLibrary::folderAt (const torq::StringArray& path) const
{
    if (path.isEmpty() || ! std::any_of (roles().begin(), roles().end(), [&] (auto& r) { return r.name == path[0]; }))
        return folder.getChildFile ("Inbox");

    auto dir = folder.getChildFile (path[0]);

    for (int i = 1; i < path.size(); ++i)
        dir = dir.getChildFile (torq::File::createLegalFileName (path[i]));

    return dir;
}

bool SequenceLibrary::isFixed (const torq::StringArray& path)
{
    for (auto& role : roles())
        if (path.size() >= 1 && role.name == path[0])
            return path.size() == 1 || (path.size() == 2 && role.subRoles.contains (path[1]));

    return false;
}

torq::File SequenceLibrary::moveInto (const torq::File& sequence, const torq::StringArray& path, bool copy, torq::String& error) const
{
    const auto dir = folderAt (path);

    if (sequence.getParentDirectory() == dir && ! copy)
        return sequence;

    const auto isKit = sequence.hasFileExtension (SequenceFile::kitExtension);
    const auto xml = torq::XmlDocument::parse (sequence);

    if (xml == nullptr || ! xml->hasTagName (isKit ? "TORQWAVE_KIT" : "TORQWAVE_SEQUENCE"))
    {
        error = sequence.getFileName() + (isKit ? " is not a kit." : " is not a sequence.");
        return {};
    }

    if (! dir.isDirectory() && ! dir.createDirectory())
    {
        error = "The folder " + dir.getFileName() + " could not be made.";
        return {};
    }

    const auto target = newFileIn (dir, sequence.getFileNameWithoutExtension(), isKit ? SequenceFile::kitExtension : SequenceFile::extension);

    error = rewrite (sequence, [&path, isKit] (torq::XmlElement& x)
    {
        if (isKit)
            return;

        SequenceFile::Sequence q;
        setRoleFrom (q, path);
        x.setAttribute ("role", q.role);
        x.setAttribute ("subRole", q.subRole);
    }, target);

    if (error.isNotEmpty())
        return {};

    if (! copy && ! sequence.deleteFile())
    {
        target.deleteFile();
        error = sequence.getFileName() + " could not be moved.";
        return {};
    }

    return target;
}

void SequenceLibrary::setRoleFrom (SequenceFile::Sequence& q, const torq::StringArray& path)
{
    const auto known = ! path.isEmpty() && std::any_of (roles().begin(), roles().end(), [&] (auto& r) { return r.name == path[0]; });
    q.role = known ? path[0] : torq::String ("Inbox");
    q.subRole = known && path.size() > 1 ? path[1] : torq::String();
}

torq::String SequenceLibrary::makeFolder (const torq::StringArray& parent, const torq::String& name) const
{
    const auto legal = torq::File::createLegalFileName (name.trim());

    if (legal.isEmpty())
        return "A folder needs a name.";

    const auto dir = folderAt (parent).getChildFile (legal);

    if (dir.exists())
        return "There is already a folder called " + legal + " there.";

    return dir.createDirectory() ? torq::String() : "The folder " + legal + " could not be made.";
}

std::vector<SequenceLibrary::Entry> SequenceLibrary::scan() const
{
    std::vector<Entry> entries;
    const auto wildcard = torq::String ("*") + SequenceFile::extension + ";*" + SequenceFile::kitExtension;
    const auto factory = folder == factoryFolder() || isFactory (folder);
    const auto ratings = factory ? factoryRatings() : nullptr;

    for (const auto& found : torq::RangedDirectoryIterator (folder, true, wildcard, torq::File::findFiles))
    {
        const auto file = found.getFile();
        const auto xml = torq::XmlDocument::parse (file);

        if (xml == nullptr)
            continue;

        Entry e;
        e.file = file;

        if (const auto q = SequenceFile::fromXml (*xml))
        {
            e.name = q->name;
            e.key = q->key;
            e.tags = q->tags;
            e.bars = q->bars();
            e.hasInstrument = SequenceFile::instrumentOf (*q).isNotEmpty();
            e.rating = q->rating;
            e.favourite = q->favourite;
            e.added = q->added;
            e.style = q->style;
            e.description = q->note;
            e.energy = q->energy;
            e.character = q->character;
            e.tempo = q->writtenTempo;
        }
        else if (const auto kit = SequenceKit::fromXml (*xml))
        {
            e.isKit = true;
            e.name = kit->name;
            e.key = kit->key;
            e.tags = kit->tags;
            e.bars = kit->bars();
            e.parts = (int) kit->parts.size();
            e.hasInstrument = std::any_of (kit->parts.begin(), kit->parts.end(), [] (auto& p) { return SequenceFile::instrumentOf (p).isNotEmpty(); });
            e.rating = kit->rating;
            e.favourite = kit->favourite;
            e.added = kit->added;
            e.style = kit->style;
            e.description = kit->note;
            e.tempo = kit->parts.empty() ? 0.0 : kit->parts.front().writtenTempo;
        }
        else
        {
            continue;
        }

        if (e.name.isEmpty())
            e.name = file.getFileNameWithoutExtension();

        if (e.added <= 0)
            e.added = file.getCreationTime().toMilliseconds();

        if (factory)
        {
            e.factory = true;

            if (auto* line = ratings->getChildByAttribute ("path", factoryKey (file)))
            {
                e.rating = torq::jlimit (0, 5, line->getIntAttribute ("rating"));
                e.favourite = line->getBoolAttribute ("favourite");
            }
        }

        e.path.addTokens (file.getParentDirectory().getRelativePathFrom (folder), torq::File::getSeparatorString(), {});
        e.path.removeString (".");
        e.path.removeEmptyStrings();
        entries.push_back (std::move (e));
    }

    sort (entries, Sort::name);
    return entries;
}

bool SequenceLibrary::matches (const Entry& e, const torq::String& search)
{
    const auto text = (e.name + " " + e.key + " " + e.tags.joinIntoString (" ") + " " + e.path.joinIntoString (" ") + " "
                       + e.style.replaceCharacter ('/', ' ') + " " + e.description).toLowerCase();
    torq::StringArray words;
    words.addTokens (search.toLowerCase(), " ", "\"");
    words.removeEmptyStrings();

    for (auto& w : words)
        if (! text.contains (w))
            return false;

    return true;
}

torq::StringArray SequenceLibrary::sortNames()
{
    return { "Name", "Bars", "Rating", "Newest", "Tempo", "Key", "Energy" };
}

void SequenceLibrary::sort (std::vector<Entry>& entries, Sort by, int nearEnergy)
{
    // A key's place: its root from C, then its scale; none after every key.
    const auto keyOrder = [] (const Entry& e)
    {
        const auto k = NoteTools::parseKey (e.key);
        return k.has_value() ? k->root * 100 + NoteTools::modes().indexOf (k->mode) : 100000;
    };

    std::stable_sort (entries.begin(), entries.end(), [by, nearEnergy, keyOrder] (const Entry& a, const Entry& b)
    {
        if (const auto pa = a.path.joinIntoString ("/"), pb = b.path.joinIntoString ("/"); pa != pb)
            return pa.compareNatural (pb) < 0;

        if (nearEnergy > 0)
        {
            const auto da = a.energy > 0 ? std::abs (a.energy - nearEnergy) : 10, db = b.energy > 0 ? std::abs (b.energy - nearEnergy) : 10;

            if (da != db)
                return da < db;
        }

        switch (by)
        {
            case Sort::bars:   if (! torq::exactlyEqual (a.bars, b.bars)) return a.bars < b.bars; break;
            case Sort::rating: if (a.rating != b.rating) return a.rating > b.rating; break;
            case Sort::newest: if (a.added != b.added) return a.added > b.added; break;
            case Sort::tempo:  if (! torq::exactlyEqual (a.tempo, b.tempo)) return a.tempo < b.tempo; break;
            case Sort::key:    if (keyOrder (a) != keyOrder (b)) return keyOrder (a) < keyOrder (b); break;
            case Sort::energy: if (a.energy != b.energy) return (a.energy > 0 ? a.energy : 10) < (b.energy > 0 ? b.energy : 10); break;
            case Sort::name:   break;
        }

        return a.name.compareNatural (b.name) < 0;
    });
}

torq::StringArray SequenceLibrary::groupNames()
{
    return { "Role", "Style", "Key", "Energy" };
}

torq::StringArray SequenceLibrary::groupPath (const Entry& e, Group by)
{
    if (by == Group::role)
        return e.path;

    // Under Presets the role is the second folder.
    const auto role = e.path[0] == factoryName ? e.path[1] : e.path[0];
    torq::String group;

    switch (by)
    {
        case Group::style:  group = e.style.isNotEmpty() ? SequenceFile::styleName (e.style) : torq::String ("No Style"); break;
        case Group::key:    group = NoteTools::parseKey (e.key).has_value() ? NoteTools::parseKey (e.key)->name() : torq::String ("No Key"); break;
        case Group::energy: group = e.energy > 0 ? "Energy " + torq::String (e.energy) : torq::String ("No Energy"); break;
        case Group::role:   break;
    }

    return { group, role };
}

bool SequenceLibrary::Filters::isEmpty() const
{
    return *this == Filters {};
}

bool SequenceLibrary::Filters::operator== (const Filters& o) const
{
    return search == o.search && style == o.style && key == o.key && role == o.role && energy == o.energy && bars == o.bars
        && character == o.character && source == o.source && favourites == o.favourites && fitsSession == o.fitsSession && nearEnergy == o.nearEnergy;
}

std::unique_ptr<torq::XmlElement> SequenceLibrary::Filters::toXml() const
{
    auto xml = std::make_unique<torq::XmlElement> ("FILTERS");
    xml->setAttribute ("search", search);
    xml->setAttribute ("style", style);
    xml->setAttribute ("key", key);
    xml->setAttribute ("role", role);
    xml->setAttribute ("energy", energy);
    xml->setAttribute ("bars", bars);
    xml->setAttribute ("character", character.joinIntoString (","));
    xml->setAttribute ("source", (int) source);
    xml->setAttribute ("favourites", favourites);
    xml->setAttribute ("fitsSession", fitsSession);
    xml->setAttribute ("nearEnergy", nearEnergy);
    return xml;
}

SequenceLibrary::Filters SequenceLibrary::Filters::fromXml (const torq::XmlElement& xml)
{
    Filters f;
    f.search = xml.getStringAttribute ("search");
    f.style = xml.getStringAttribute ("style");
    f.key = xml.getStringAttribute ("key");
    f.role = xml.getStringAttribute ("role");
    f.energy = torq::jlimit (0, 5, xml.getIntAttribute ("energy"));
    f.bars = torq::jlimit (0, 64, xml.getIntAttribute ("bars"));
    f.character.addTokens (xml.getStringAttribute ("character"), ",", {});
    f.character.removeEmptyStrings();
    f.source = (Source) torq::jlimit (0, 2, xml.getIntAttribute ("source"));
    f.favourites = xml.getBoolAttribute ("favourites");
    f.fitsSession = xml.getBoolAttribute ("fitsSession");
    f.nearEnergy = torq::jlimit (0, 5, xml.getIntAttribute ("nearEnergy"));
    return f;
}

torq::String SequenceLibrary::Filters::describe() const
{
    torq::StringArray parts;

    if (search.isNotEmpty())
        parts.add ("\"" + search + "\"");

    if (role.isNotEmpty())
        parts.add (role);

    if (style.isNotEmpty())
        parts.add (SequenceFile::styleName (style));

    if (key.isNotEmpty())
        parts.add (key);

    if (energy > 0)
        parts.add ("Energy " + torq::String (energy));

    if (nearEnergy > 0)
        parts.add ("nearest energy " + torq::String (nearEnergy));

    if (bars > 0)
        parts.add (torq::String (bars) + (bars == 1 ? " bar" : " bars"));

    parts.addArray (character);

    if (source != Source::both)
        parts.add (source == Source::presets ? "Presets" : "Mine");

    if (favourites)
        parts.add ("Favourites");

    if (fitsSession)
        parts.add ("Fits the Session");

    return parts.joinIntoString (torq::String::fromUTF8 (" \xc2\xb7 "));
}

bool SequenceLibrary::passes (const Entry& e, const Filters& f, const torq::String& sessionKey)
{
    const auto role = e.path[0] == factoryName ? e.path[1] : e.path[0];

    if (f.search.trim().isNotEmpty() && ! matches (e, f.search.trim()))
        return false;

    if (f.role.isNotEmpty() && role != f.role)
        return false;

    // A style, or a whole genre; a factory preset also by the name its style had before 0.22.0, so a
    // search saved then still finds it (your own sequences keep whatever style you gave them).
    const auto styleIs = [&e] (const torq::String& s)
    {
        return e.style == s || (s.indexOfChar ('/') < 0 && SequenceFile::splitStyle (e.style).first == s);
    };

    if (f.style.isNotEmpty() && ! styleIs (f.style) && ! (e.factory && styleIs (renamedStyle (f.style))))
        return false;

    if (f.key.isNotEmpty() && (! NoteTools::parseKey (e.key).has_value() || NoteTools::parseKey (e.key) != NoteTools::parseKey (f.key)))
        return false;

    if (f.energy > 0 && e.energy != f.energy)
        return false;

    if (f.bars > 0 && ! torq::exactlyEqual (e.bars, (double) f.bars))
        return false;

    for (auto& c : f.character)
        if (! e.character.contains (c))
            return false;

    if ((f.source == Filters::Source::presets && ! e.factory) || (f.source == Filters::Source::mine && e.factory))
        return false;

    if (f.favourites && ! e.favourite)
        return false;

    return ! f.fitsSession || fitsKey (e, sessionKey);
}

torq::StringArray SequenceLibrary::stylesIn (const std::vector<Entry>& entries)
{
    torq::StringArray styles;

    for (auto& e : entries)
        if (e.style.isNotEmpty())
            styles.addIfNotAlreadyThere (e.style);

    styles.sortNatural();
    return styles;
}

torq::StringArray SequenceLibrary::keysIn (const std::vector<Entry>& entries)
{
    std::vector<NoteTools::Scale> keys;

    for (auto& e : entries)
        if (const auto k = NoteTools::parseKey (e.key); k.has_value() && std::find (keys.begin(), keys.end(), *k) == keys.end())
            keys.push_back (*k);

    std::sort (keys.begin(), keys.end(), [] (auto& a, auto& b)
    {
        return a.root != b.root ? a.root < b.root : NoteTools::modes().indexOf (a.mode) < NoteTools::modes().indexOf (b.mode);
    });

    torq::StringArray names;

    for (auto& k : keys)
        names.add (k.name());

    return names;
}

SequenceLibrary::Filters SequenceLibrary::similarTo (const Entry& e)
{
    Filters f;
    f.role = e.path[0] == factoryName ? e.path[1] : e.path[0];
    f.style = e.style;
    f.key = e.key;
    f.nearEnergy = e.energy;
    return f;
}

torq::File SequenceLibrary::searchesFile()
{
    if (chosenSearchesFile() != torq::File())
        return chosenSearchesFile();

    return torq::File::getSpecialLocation (torq::File::userApplicationDataDirectory).getChildFile ("Torqwave").getChildFile ("Sequence Searches.xml");
}

void SequenceLibrary::setSearchesFile (const torq::File& f)
{
    chosenSearchesFile() = f;
}

std::vector<std::pair<torq::String, SequenceLibrary::Filters>> SequenceLibrary::savedSearches()
{
    std::vector<std::pair<torq::String, Filters>> all;

    if (const auto xml = torq::XmlDocument::parse (searchesFile()); xml != nullptr && xml->hasTagName ("TORQWAVE_SEQUENCE_SEARCHES"))
        for (auto* e : xml->getChildWithTagNameIterator ("SEARCH"))
            if (auto* filters = e->getChildByName ("FILTERS"); filters != nullptr && e->getStringAttribute ("name").isNotEmpty())
                all.push_back ({ e->getStringAttribute ("name"), Filters::fromXml (*filters) });

    return all;
}

namespace
{
    torq::String writeSearches (const std::vector<std::pair<torq::String, SequenceLibrary::Filters>>& all)
    {
        torq::XmlElement xml ("TORQWAVE_SEQUENCE_SEARCHES");

        for (auto& [name, filters] : all)
        {
            auto* e = xml.createNewChildElement ("SEARCH");
            e->setAttribute ("name", name);
            e->addChildElement (filters.toXml().release());
        }

        SequenceLibrary::searchesFile().getParentDirectory().createDirectory();
        return xml.writeTo (SequenceLibrary::searchesFile()) ? torq::String() : torq::String ("The saved searches could not be written.");
    }
}

torq::String SequenceLibrary::saveSearch (const torq::String& name, const Filters& filters)
{
    if (name.trim().isEmpty())
        return "A saved search needs a name.";

    auto all = savedSearches();
    const auto same = std::find_if (all.begin(), all.end(), [&name] (auto& s) { return s.first == name.trim(); });

    if (same != all.end())
        same->second = filters;
    else
        all.push_back ({ name.trim(), filters });

    return writeSearches (all);
}

torq::String SequenceLibrary::removeSearch (const torq::String& name)
{
    auto all = savedSearches();
    all.erase (std::remove_if (all.begin(), all.end(), [&name] (auto& s) { return s.first == name; }), all.end());
    return writeSearches (all);
}

bool SequenceLibrary::transposesDrops()
{
    return transposeSetting();
}

void SequenceLibrary::setTransposesDrops (bool on)
{
    transposeSetting() = on;
}

SequenceLibrary::Properties SequenceLibrary::propertiesOf (const Entry& e)
{
    return { e.style, e.key, e.description, e.energy, e.character, e.tags };
}

torq::String SequenceLibrary::setProperties (const torq::File& file, const Properties& p)
{
    if (isFactory (file))
        return "A preset can't be changed: copy it to your library first.";

    return rewrite (file, [&p] (torq::XmlElement& x)
    {
        const auto set = [&x] (const char* name, const torq::String& value)
        {
            if (value.trim().isNotEmpty())
                x.setAttribute (name, value.trim());
            else
                x.removeAttribute (name);
        };

        set ("style", p.style);
        x.setAttribute ("key", p.key.trim());
        x.setAttribute ("note", p.description.trim());
        x.setAttribute ("tags", p.tags.joinIntoString (","));

        if (x.hasTagName ("TORQWAVE_SEQUENCE"))
        {
            if (p.energy > 0)
                x.setAttribute ("energy", torq::jlimit (1, 5, p.energy));
            else
                x.removeAttribute ("energy");

            set ("character", p.character.joinIntoString (","));
        }
    });
}

bool SequenceLibrary::fitsKey (const Entry& e, const torq::String& sessionKey)
{
    const auto session = NoteTools::parseKey (sessionKey);

    if (! session.has_value() || e.key.trim().isEmpty())
        return true;

    const auto own = NoteTools::parseKey (e.key);
    return own.has_value() && *own == *session;
}

torq::String SequenceLibrary::setRating (const torq::File& file, int rating)
{
    const auto change = [rating] (torq::XmlElement& x)
    {
        if (rating > 0)
            x.setAttribute ("rating", torq::jlimit (1, 5, rating));
        else
            x.removeAttribute ("rating");
    };

    return isFactory (file) ? rewriteFactory (file, change) : rewrite (file, change);
}

torq::String SequenceLibrary::setFavourite (const torq::File& file, bool favourite)
{
    const auto change = [favourite] (torq::XmlElement& x)
    {
        if (favourite)
            x.setAttribute ("favourite", true);
        else
            x.removeAttribute ("favourite");
    };

    return isFactory (file) ? rewriteFactory (file, change) : rewrite (file, change);
}

torq::File SequenceLibrary::rename (const torq::File& file, const torq::String& name, torq::String& error)
{
    const auto legal = torq::File::createLegalFileName (name.trim());

    if (legal.isEmpty())
    {
        error = "It needs a name.";
        return {};
    }

    const auto target = file.getSiblingFile (legal + file.getFileExtension());

    if (target.exists() && target != file)
    {
        error = "There is already one called " + legal + " there.";
        return {};
    }

    if (error = rewrite (file, [&legal] (torq::XmlElement& x) { x.setAttribute ("name", legal); }, target); error.isNotEmpty())
        return {};

    if (target != file)
        file.deleteFile();

    return target;
}

torq::File SequenceLibrary::saveKit (const torq::String& name, const torq::Array<torq::File>& sequences, torq::String& error) const
{
    auto kit = SequenceKit::fromFiles (name, sequences, error);

    if (! kit.has_value())
        return {};

    const auto file = newFileIn (folderFor ("Kits", {}), kit->name, SequenceKit::extension);
    kit->name = syncedDisplayName (kit->name, file);

    if (error = SequenceKit::save (*kit, file); error.isNotEmpty())
        return {};

    return file;
}

torq::Array<torq::File> SequenceLibrary::sequencesIn (const torq::StringArray& path) const
{
    const auto dir = folderAt (path);
    torq::Array<torq::File> files;

    for (const auto& found : torq::RangedDirectoryIterator (dir, true, torq::String ("*") + SequenceFile::extension, torq::File::findFiles))
        files.add (found.getFile());

    std::sort (files.begin(), files.end(), [&dir] (const torq::File& a, const torq::File& b)
    {
        return a.getRelativePathFrom (dir).compareNatural (b.getRelativePathFrom (dir)) < 0;
    });

    return files;
}

torq::Array<torq::File> SequenceLibrary::importMidi (const torq::Array<torq::File>& files, const torq::StringArray& path,
                                                     std::shared_ptr<const torq::XmlElement> voice, torq::StringArray& errors) const
{
    torq::Array<torq::File> made;
    const auto dir = folderAt (path);

    for (auto& f : files)
    {
        auto imported = SequenceMidi::importFile (f);

        if (imported.error.isNotEmpty())
        {
            errors.add (imported.error);
            continue;
        }

        for (auto& q : imported.sequences)
        {
            q.voice = voice;
            setRoleFrom (q, path);
            const auto target = newFileIn (dir, q.name);
            q.name = syncedDisplayName (q.name, target);

            if (const auto error = SequenceFile::save (q, target); error.isNotEmpty())
                errors.add (error);
            else
                made.add (target);
        }
    }

    return made;
}

torq::String SequenceLibrary::savePack (const torq::StringArray& path, const torq::File& pack, int& count) const
{
    const auto dir = folderAt (path);
    const auto wildcard = torq::String ("*") + SequenceFile::extension + ";*" + SequenceFile::kitExtension;
    tq::ZipArchive::Builder zip;
    count = 0;

    for (const auto& found : torq::RangedDirectoryIterator (dir, true, wildcard, torq::File::findFiles))
    {
        const auto stored = found.getFile().getRelativePathFrom (folder).replaceCharacter ('\\', '/');
        torq::MemoryBlock bytes;
        if (! found.getFile().loadFileAsData (bytes))
            continue;
        zip.addEntry (stored.toStdString(),
                      { static_cast<const uint8_t*> (bytes.getData()), bytes.getSize() }, true);
        ++count;
    }

    if (count == 0)
        return "There are no sequences or kits in " + nameOf (path) + " to pack.";

    const auto built = zip.build();
    torq::TemporaryFile temp (pack);

    {
        torq::FileOutputStream out (temp.getFile());

        if (! out.openedOk() || ! out.write (built.data(), built.size()))
            return "Couldn't write " + pack.getFullPathName() + ".";
    }

    if (! temp.overwriteTargetFileWithTemporary())
        return "Couldn't write " + pack.getFullPathName() + ".";

    return {};
}

torq::Array<torq::File> SequenceLibrary::openPack (const torq::File& pack, torq::StringArray& errors) const
{
    torq::Array<torq::File> made;
    const auto zip = tq::ZipArchive::openFile (pack.getFullPathName().toStdString());

    if (! zip || zip->entries().empty())
    {
        errors.add (pack.getFileName() + " is not a pack.");
        return made;
    }

    constexpr torq::int64 largest = 64 * 1024 * 1024;   // no sequence is near this; anything bigger is not one

    for (size_t i = 0; i < zip->entries().size(); ++i)
    {
        const auto& entry = zip->entries()[i];
        const auto stored = torq::String::fromUTF8 (entry.name.c_str()).replaceCharacter ('\\', '/');
        const auto fileName = stored.fromLastOccurrenceOf ("/", false, false);
        const auto isKit = fileName.endsWithIgnoreCase (SequenceFile::kitExtension);

        if (entry.isSymbolicLink || ! (isKit || fileName.endsWithIgnoreCase (SequenceFile::extension)))
            continue;

        if ((torq::int64) entry.uncompressedSize > largest)
        {
            errors.add (stored + " is too large to be a sequence.");
            continue;
        }

        const auto bytes = zip->extract (i);
        const auto xml = bytes ? torq::XmlDocument::parse (torq::String::fromUTF8 (reinterpret_cast<const char*> (bytes->data()), (int) bytes->size()))
                               : nullptr;
        const auto q = xml != nullptr && ! isKit ? SequenceFile::fromXml (*xml) : std::nullopt;

        if (xml == nullptr || (isKit ? ! xml->hasTagName ("TORQWAVE_KIT") : ! q.has_value()))
        {
            errors.add (stored + (isKit ? " is not a kit." : " is not a sequence."));
            continue;
        }

        const auto dir = isKit ? folderFor ("Kits", {}) : folderFor (q->role, q->role == "Inbox" ? torq::String() : q->subRole);
        const auto base = fileName.upToLastOccurrenceOf (".", false, false);
        const auto target = newFileIn (dir, base, isKit ? SequenceFile::kitExtension : SequenceFile::extension);

        if (const auto error = SequenceFile::writeXml (*xml, target); error.isNotEmpty())
            errors.add (error);
        else
            made.add (target);
    }

    return made;
}
