#include "Session.h"

const MixScene::Strip* MixScene::find (torq::uint32 trackId) const
{
    const auto found = std::find_if (strips.begin(), strips.end(), [trackId] (auto& s) { return s.trackId == trackId; });
    return found != strips.end() ? &*found : nullptr;
}

MixScene::Strip MixScene::stripOf (const SessionTrack& t)
{
    return { t.id, t.gainDb, t.pan, t.surroundPan, t.mute, t.solo, t.invertPolarity, t.sends };
}

const MixScene* SessionState::findScene (torq::uint32 id) const
{
    const auto found = std::find_if (scenes.begin(), scenes.end(), [id] (auto& sc) { return sc.id == id; });
    return found != scenes.end() ? &*found : nullptr;
}

namespace SessionEdits
{
namespace
{
    MixScene* findScene (SessionState& s, torq::uint32 id)
    {
        const auto found = std::find_if (s.scenes.begin(), s.scenes.end(), [id] (auto& sc) { return sc.id == id; });
        return found != s.scenes.end() ? &*found : nullptr;
    }

    std::vector<MixScene::Strip> mixOf (const SessionState& s)
    {
        std::vector<MixScene::Strip> strips;

        for (auto& t : s.tracks)
            strips.push_back (MixScene::stripOf (t));

        return strips;
    }
}

torq::uint32 storeScene (SessionState& s, const torq::String& name)
{
    MixScene scene;
    scene.id = s.nextId++;
    scene.name = name.trim().isNotEmpty() ? name.trim() : "Scene " + torq::String ((int) s.scenes.size() + 1);
    scene.strips = mixOf (s);
    s.scenes.push_back (std::move (scene));
    return s.scenes.back().id;
}

bool updateScene (SessionState& s, torq::uint32 id)
{
    auto* scene = findScene (s, id);

    if (scene == nullptr)
        return false;

    auto strips = mixOf (s);

    if (strips == scene->strips)
        return false;

    scene->strips = std::move (strips);
    return true;
}

bool recallScene (SessionState& s, torq::uint32 id)
{
    const auto* scene = s.findScene (id);

    if (scene == nullptr)
        return false;

    const auto before = mixOf (s);

    // First pass: apply strip levels/pan/mute/solo/polarity and clear existing sends on recalled
    // strips so restored bus-to-bus sends never falsely conflict with pre-recall sends.
    for (auto& t : s.tracks)
    {
        const auto* strip = scene->find (t.id);

        if (strip == nullptr)
            continue;

        t.gainDb = strip->gainDb;
        t.pan = strip->pan;
        t.surroundPan = strip->surroundPan;
        t.mute = strip->mute;
        t.solo = strip->solo;
        t.invertPolarity = strip->invertPolarity;
        t.sends.clear();
    }

    // Second pass: restore sends to buses still present, enforcing acyclicity through setSend
    // (for example, if a bus's outputBusId was rerouted since the scene was stored).
    for (auto& t : s.tracks)
    {
        const auto* strip = scene->find (t.id);

        if (strip == nullptr || t.isMaster || t.isControl() || t.isPattern)
            continue;

        for (auto& send : strip->sends)
            SessionEdits::setSend (s, t.id, send);
    }

    return mixOf (s) != before;
}

bool renameScene (SessionState& s, torq::uint32 id, const torq::String& name)
{
    auto* scene = findScene (s, id);

    if (scene == nullptr || name.trim().isEmpty() || scene->name == name.trim())
        return false;

    scene->name = name.trim();
    return true;
}

bool removeScene (SessionState& s, torq::uint32 id)
{
    const auto before = s.scenes.size();
    s.scenes.erase (std::remove_if (s.scenes.begin(), s.scenes.end(), [id] (auto& sc) { return sc.id == id; }), s.scenes.end());
    return s.scenes.size() != before;
}
}
