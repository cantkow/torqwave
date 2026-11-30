#include "SequenceKit.h"
#include "AudioEngine.h"
#include "NoteTools.h"

namespace SequenceKit
{
double Kit::bars() const noexcept
{
    double most = 0.0;

    for (auto& p : parts)
        most = torq::jmax (most, p.bars());

    return most;
}

std::unique_ptr<torq::XmlElement> toXml (const Kit& kit)
{
    auto xml = std::make_unique<torq::XmlElement> ("TORQWAVE_KIT");
    xml->setAttribute ("version", 1);
    xml->setAttribute ("name", kit.name);
    xml->setAttribute ("key", kit.key);
    xml->setAttribute ("tags", kit.tags.joinIntoString (","));
    xml->setAttribute ("note", kit.note);

    if (kit.style.isNotEmpty())
        xml->setAttribute ("style", kit.style);

    if (kit.rating > 0)
        xml->setAttribute ("rating", kit.rating);

    if (kit.favourite)
        xml->setAttribute ("favourite", true);

    if (kit.added > 0)
        xml->setAttribute ("added", torq::String (kit.added));

    for (auto& part : kit.parts)
        xml->addChildElement (SequenceFile::toXml (part).release());

    return xml;
}

std::optional<Kit> fromXml (const torq::XmlElement& xml)
{
    if (! xml.hasTagName ("TORQWAVE_KIT"))
        return std::nullopt;

    Kit kit;
    kit.name = xml.getStringAttribute ("name");
    kit.key = xml.getStringAttribute ("key");
    kit.tags.addTokens (xml.getStringAttribute ("tags"), ",", {});
    kit.tags.trim();
    kit.tags.removeEmptyStrings();
    kit.note = xml.getStringAttribute ("note");
    kit.style = xml.getStringAttribute ("style").trim();
    kit.rating = torq::jlimit (0, 5, xml.getIntAttribute ("rating"));
    kit.favourite = xml.getBoolAttribute ("favourite");
    kit.added = torq::jmax ((torq::int64) 0, xml.getStringAttribute ("added").getLargeIntValue());

    for (auto* e : xml.getChildWithTagNameIterator ("TORQWAVE_SEQUENCE"))
        if (auto part = SequenceFile::fromXml (*e))
            kit.parts.push_back (std::move (*part));

    return kit;
}

torq::String save (const Kit& kit, const torq::File& file)
{
    auto xml = toXml (kit);

    if (kit.added <= 0 || ! file.existsAsFile())
        xml->setAttribute ("added", torq::String (torq::Time::currentTimeMillis()));

    return SequenceFile::writeXml (*xml, file);
}

std::optional<Kit> load (const torq::File& file, torq::String& error)
{
    const auto xml = torq::XmlDocument::parse (file);
    auto kit = xml != nullptr ? fromXml (*xml) : std::nullopt;

    if (! kit.has_value())
        error = file.getFileName() + " is not a kit.";
    else if (kit->added <= 0)
        kit->added = file.getCreationTime().toMilliseconds();

    return kit;
}

std::optional<Kit> fromFiles (const torq::String& name, const torq::Array<torq::File>& files, torq::String& error)
{
    Kit kit;
    kit.name = name.trim().isNotEmpty() ? name.trim() : torq::String ("Kit");
    torq::StringArray keys;

    for (auto& f : files)
    {
        auto q = SequenceFile::load (f, error);

        if (! q.has_value())
            return std::nullopt;

        // A part's own rating and time belong to it in the library, not to the kit.
        q->rating = 0;
        q->favourite = false;
        q->added = 0;

        // Keys compared as keys: "Em" is "E minor".
        if (const auto scale = NoteTools::parseKey (q->key))
            keys.addIfNotAlreadyThere (scale->name());

        for (auto& tag : q->tags)
            kit.tags.addIfNotAlreadyThere (tag);

        kit.parts.push_back (std::move (*q));
    }

    if (kit.parts.empty())
    {
        error = "A kit needs at least one sequence.";
        return std::nullopt;
    }

    kit.key = keys.size() == 1 ? keys[0] : torq::String();
    return kit;
}

Placed place (SessionState& s, const Kit& kit, torq::int64 position)
{
    Placed placed;
    auto& folder = s.addFolder();

    if (kit.name.isNotEmpty())
        folder.name = kit.name;

    placed.folderId = folder.id;

    for (auto& part : kit.parts)
    {
        auto p = SequenceFile::place (s, part, -1, position, false);

        if (p.clipId == 0)
            continue;

        SessionEdits::setTrackFolder (s, p.trackId, placed.folderId);
        placed.parts.push_back (std::move (p));
    }

    return placed;
}

Placed addToSession (AudioEngine& engine, const Kit& kit, torq::int64 position, std::function<void (const torq::String& errors)> done)
{
    auto next = *engine.session.getState();
    auto placed = place (next, kit, position);

    if (placed.parts.empty())
    {
        if (done != nullptr)
            done (kit.name + " has no parts to add.");

        return {};
    }

    engine.session.apply (std::move (next), "Add Kit " + kit.name);

    std::map<torq::uint32, std::shared_ptr<torq::XmlElement>> chains;

    for (auto& p : placed.parts)
        if (p.effects != nullptr)
            chains[p.trackId] = p.effects;

    if (chains.empty())
    {
        if (done != nullptr)
            done ({});

        return placed;
    }

    engine.session.markEffectsChanged();
    engine.loadTrackEffects (std::move (chains), std::move (done));
    return placed;
}
}
