#include "PluginCatalogue.h"
#include "BuiltInEffects.h"

namespace
{
    void set (torq::var& object, const torq::Identifier& name, const torq::var& value)
    {
        if (auto* o = object.getDynamicObject())
            o->setProperty (name, value);
    }

    torq::var newObject()    { return torq::var (new torq::DynamicObject()); }
}

PluginCatalogue::PluginCatalogue (torq::File storeFile, const torq::var& knowledge)
    : file (std::move (storeFile))
{
    load();

    if (auto* list = knowledge["plugins"].getDynamicObject())
        for (auto& p : list->getProperties())
            if (const auto text = p.value["about"].toString().trim(); text.isNotEmpty())
                shipped[p.name.toString()] = { text, p.value["written"].toString(), {}, torq::Time::fromISO8601 (p.value["reviewed"].toString()), true };
}

PluginCatalogue::~PluginCatalogue()
{
    saveIfNeeded();
}

torq::File PluginCatalogue::defaultFile()
{
    return torq::File::getSpecialLocation (torq::File::userApplicationDataDirectory)
               .getChildFile ("Torqwave").getChildFile ("Plug-in Catalogue.json");
}

//==============================================================================
torq::var PluginCatalogue::parameterFacts (torq::AudioProcessorParameter& p, bool currentValue)
{
    auto entry = newObject();
    set (entry, "name", p.getName (100));

    if (currentValue)
        set (entry, "value", p.getCurrentValueAsText());

    if (const auto label = p.getLabel(); label.isNotEmpty())
        set (entry, "unit", label);

    if (const auto choices = p.getAllValueStrings(); ! choices.isEmpty() && choices.size() <= 64)
    {
        torq::Array<torq::var> c;

        for (auto& s : choices)
            c.add (s);

        set (entry, "choices", c);
    }
    else
    {
        set (entry, "lowest", p.getText (0.0f, 40));
        set (entry, "highest", p.getText (1.0f, 40));
    }

    if (! currentValue)
        set (entry, "default", p.getText (p.getDefaultValue(), 40));

    return entry;
}

int PluginCatalogue::parameterLimit (const torq::PluginDescription& d)
{
    return d.pluginFormatName == BuiltInEffects::formatName ? std::numeric_limits<int>::max() : maxParameters;
}

torq::var PluginCatalogue::factsOf (torq::AudioPluginInstance& plugin)
{
    torq::Array<torq::var> list;
    const auto& parameters = plugin.getParameters();
    const auto limit = parameterLimit (plugin.getPluginDescription());

    for (auto* p : parameters)
        if (list.size() < limit)
            list.add (parameterFacts (*p, false));

    auto result = newObject();
    set (result, "parameters", list);
    set (result, "parameterCount", parameters.size());
    set (result, "inputs", plugin.getTotalNumInputChannels());
    set (result, "outputs", plugin.getTotalNumOutputChannels());
    set (result, "latency", plugin.getLatencySamples());

    // Its presets, as the host sees them; a plug-in with one unnamed program has none to list.
    torq::Array<torq::var> programs;
    const auto programCount = plugin.getNumPrograms();

    for (int i = 0; i < torq::jmin (programCount, maxPrograms); ++i)
        if (const auto name = plugin.getProgramName (i).trim(); name.isNotEmpty())
            programs.add (name);

    if (programCount > 1 || ! programs.isEmpty())
    {
        set (result, "programs", programs);
        set (result, "programCount", programCount);
    }

    return result;
}

//==============================================================================
torq::String PluginCatalogue::factsKey (const torq::PluginDescription& d)
{
    return d.createIdentifierString();
}

torq::String PluginCatalogue::understandingKey (const torq::PluginDescription& d)
{
    return (d.manufacturerName.trim() + "|" + d.name.trim()).toLowerCase();
}

void PluginCatalogue::setFacts (const torq::PluginDescription& d, const torq::var& known)
{
    auto entry = newObject();
    set (entry, "name", d.name);
    set (entry, "maker", d.manufacturerName);
    set (entry, "format", d.pluginFormatName);
    set (entry, "category", d.category);
    set (entry, "version", d.version);
    set (entry, "read", torq::Time::getCurrentTime().toISO8601 (true));
    set (entry, "factsVersion", factsVersion);

    if (auto* from = known.getDynamicObject())
        for (auto& p : from->getProperties())
            set (entry, p.name, p.value);

    {
        const torq::ScopedLock sl (lock);
        facts[factsKey (d)] = entry;
    }

    changed();
}

void PluginCatalogue::setFactsFailed (const torq::PluginDescription& d, const torq::String& reason)
{
    auto failed = newObject();
    set (failed, "error", reason);
    setFacts (d, failed);
}

bool PluginCatalogue::hasCurrentFacts (const torq::PluginDescription& d) const
{
    const torq::ScopedLock sl (lock);
    const auto f = facts.find (factsKey (d));
    return f != facts.end() && f->second["version"].toString() == d.version && (int) f->second["factsVersion"] >= factsVersion;
}

torq::var PluginCatalogue::getFacts (const torq::PluginDescription& d) const
{
    const torq::ScopedLock sl (lock);
    const auto f = facts.find (factsKey (d));
    return f != facts.end() ? f->second : torq::var();
}

//==============================================================================
std::optional<PluginCatalogue::Understanding> PluginCatalogue::getUnderstanding (const torq::PluginDescription& d) const
{
    const torq::ScopedLock sl (lock);
    const auto key = understandingKey (d);

    if (const auto u = understandings.find (key); u != understandings.end())
        return u->second;

    if (const auto s = shipped.find (key); s != shipped.end())
        return s->second;

    return std::nullopt;
}

void PluginCatalogue::setUnderstanding (const torq::PluginDescription& d, Understanding u)
{
    {
        const torq::ScopedLock sl (lock);

        if (u.text.trim().isEmpty())
            understandings.erase (understandingKey (d));
        else
            understandings[understandingKey (d)] = std::move (u);
    }

    changed();
}

torq::String PluginCatalogue::summaryOf (const torq::PluginDescription& d) const
{
    const auto u = getUnderstanding (d);

    if (! u)
        return {};

    // The first sentence: up to a full stop followed by a space or the end, within 300 characters.
    const auto text = u->text.trim().replaceCharacters ("\r\n", "  ");

    for (int i = 0; i < torq::jmin (text.length(), 300); ++i)
        if (text[i] == '.' && (i + 1 == text.length() || text[i + 1] == ' '))
            return text.substring (0, i + 1);

    return text.length() <= 300 ? text : text.substring (0, 300).trimEnd() + "...";
}

bool PluginCatalogue::needsUnderstanding (const torq::PluginDescription& d) const
{
    return ! getUnderstanding (d).has_value();
}

void PluginCatalogue::forget (const torq::PluginDescription& d)
{
    {
        const torq::ScopedLock sl (lock);
        understandings.erase (understandingKey (d));

        for (auto f = facts.begin(); f != facts.end();)
        {
            if (understandingKey (d) == (f->second["maker"].toString().trim() + "|" + f->second["name"].toString().trim()).toLowerCase())
                f = facts.erase (f);
            else
                ++f;
        }
    }

    changed();
}

int PluginCatalogue::getNumFacts() const
{
    const torq::ScopedLock sl (lock);
    return (int) std::count_if (facts.begin(), facts.end(), [] (auto& f) { return ! f.second.hasProperty ("error"); });
}

int PluginCatalogue::getNumUnderstood() const
{
    const torq::ScopedLock sl (lock);
    return (int) understandings.size();
}

//==============================================================================
void PluginCatalogue::load()
{
    const auto parsed = torq::JSON::parse (file);

    if (auto* f = parsed["facts"].getDynamicObject())
        for (auto& p : f->getProperties())
            facts[p.name.toString()] = p.value;

    if (auto* u = parsed["understanding"].getDynamicObject())
        for (auto& p : u->getProperties())
            understandings[p.name.toString()] = { p.value["text"].toString(), p.value["model"].toString(), p.value["version"].toString(),
                                                  torq::Time::fromISO8601 (p.value["when"].toString()) };
}

bool PluginCatalogue::saveIfNeeded()
{
    auto root = newObject();
    auto factsObject = newObject(), understandingObject = newObject();

    {
        const torq::ScopedLock sl (lock);

        if (! dirty)
            return true;

        dirty = false;

        for (auto& [key, value] : facts)
            set (factsObject, key, value);

        for (auto& [key, u] : understandings)
        {
            auto entry = newObject();
            set (entry, "text", u.text);
            set (entry, "model", u.model);
            set (entry, "version", u.version);
            set (entry, "when", u.when.toISO8601 (true));
            set (understandingObject, key, entry);
        }
    }

    set (root, "version", 1);
    set (root, "facts", factsObject);
    set (root, "understanding", understandingObject);

    file.getParentDirectory().createDirectory();
    torq::TemporaryFile temp (file);

    if (temp.getFile().replaceWithText (torq::JSON::toString (root, true)) && temp.overwriteTargetFileWithTemporary())
        return true;

    const torq::ScopedLock sl (lock);
    dirty = true;   // tried again next time
    return false;
}

void PluginCatalogue::changed()
{
    {
        const torq::ScopedLock sl (lock);
        dirty = true;
    }

    if (onChange != nullptr)
        onChange();
}
