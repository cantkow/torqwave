#include "SessionCollect.h"
#include "Sampler.h"

namespace SessionCollect
{
Plan plan (const SessionState& s, const torq::File& audioFolder)
{
    Plan p;
    p.state = s;
    std::map<torq::String, torq::File> placed;   // full path of each file used, and where it goes
    std::set<torq::String> taken;                // names already given in the folder, ignoring case

    const auto place = [&] (torq::File& f)
    {
        if (f == torq::File())
            return;

        if (! f.existsAsFile())
        {
            p.missing.addIfNotAlreadyThere (f.getFullPathName());
            return;
        }

        auto& to = placed[f.getFullPathName()];

        if (to == torq::File())
        {
            auto name = f.getFileName();

            for (int n = 2; taken.count (name.toLowerCase()) > 0; ++n)
                name = f.getFileNameWithoutExtension() + " " + torq::String (n) + f.getFileExtension();

            taken.insert (name.toLowerCase());
            to = audioFolder.getChildFile (name);
            p.copies.emplace_back (f, to);
        }

        f = to;
    };

    for (auto& t : p.state.tracks)
    {
        if (t.isFrozen())
            place (t.frozenFile);

        for (auto& c : t.clips)
        {
            place (c.source);

            for (auto& take : c.takes)
                place (take.source);
        }
    }

    return p;
}

torq::String save (const SessionState& s, const torq::File& sessionFile,
                   const std::function<std::unique_ptr<torq::XmlElement> (torq::uint32 trackId)>& trackEffects,
                   torq::StringArray& missing)
{
    const auto folder = sessionFile.getParentDirectory().getChildFile ("Audio");
    auto p = plan (s, folder);
    missing = p.missing;

    if (! p.copies.empty() && ! folder.createDirectory())
        return "Could not make the folder " + folder.getFullPathName();

    for (auto& [from, to] : p.copies)
        if (from != to && ! from.copyFileTo (to))
            return "Could not copy " + from.getFullPathName() + " to " + to.getFullPathName();

    // The samples its samplers play go with it too, into Audio/Samples, and the copy names those.
    torq::String sampleError;
    std::vector<std::pair<torq::File, torq::File>> samples;

    const auto withSamples = [&] (torq::uint32 trackId)
    {
        auto effects = trackEffects ? trackEffects (trackId) : nullptr;

        if (effects != nullptr && sampleError.isEmpty())
            sampleError = Sampler::collectFiles (*effects, sessionFile.getParentDirectory(), folder.getChildFile ("Samples"), samples, missing);

        return effects;
    };

    const auto error = SessionFile::save (p.state, sessionFile, withSamples);
    return error.isNotEmpty() ? error : sampleError;
}
}
