#include "Resume.h"

namespace Resume
{
namespace
{
    constexpr int formatVersion = 1;

    torq::File noteIn (const torq::File& folder)   { return folder.getChildFile ("Left Off.xml"); }
    torq::File copyBeingWritten (const torq::File& folder)   { return folder.getChildFile ("Session Being Written.tqsession"); }
    torq::File markIn (const torq::File& folder)   { return folder.getChildFile ("Reopening"); }

    torq::String int64Text (torq::int64 v)         { return torq::String (v); }

    void writePlace (torq::XmlElement& place, const SessionPlace& p)
    {
        place.setAttribute ("cursor", int64Text (p.cursor));
        place.setAttribute ("selectionStart", int64Text (p.selection.getStart()));
        place.setAttribute ("selectionEnd", int64Text (p.selection.getEnd()));
        place.setAttribute ("viewStart", p.viewStart);
        place.setAttribute ("framesPerPixel", p.framesPerPixel);
        place.setAttribute ("scrollY", p.scrollY);
        place.setAttribute ("selectedTrack", p.selectedTrack);
    }

    SessionPlace readPlace (const torq::XmlElement* place)
    {
        SessionPlace p;

        if (place == nullptr)
            return p;

        const auto start = place->getStringAttribute ("selectionStart").getLargeIntValue();
        p.cursor = torq::jmax ((torq::int64) 0, place->getStringAttribute ("cursor").getLargeIntValue());
        p.selection = { start, torq::jmax (start, place->getStringAttribute ("selectionEnd").getLargeIntValue()) };
        p.viewStart = torq::jmax (0.0, place->getDoubleAttribute ("viewStart"));
        p.framesPerPixel = torq::jmax (0.0, place->getDoubleAttribute ("framesPerPixel"));
        p.scrollY = torq::jmax (0, place->getIntAttribute ("scrollY"));
        p.selectedTrack = place->getIntAttribute ("selectedTrack", -1);
        return p;
    }

    /** A project named in the note: the file when it is there; otherwise it is said, and given to keep. */
    torq::File readProject (const torq::XmlElement& e, torq::StringArray& missing, torq::File& waiting)
    {
        const auto path = e.getStringAttribute ("project");

        if (! torq::File::isAbsolutePath (path))
            return {};

        if (torq::File (path).existsAsFile())
            return torq::File (path);

        missing.add (path);
        waiting = torq::File (path);
        return {};
    }

    std::unique_ptr<torq::XmlElement> parse (const torq::File& folder)
    {
        auto xml = torq::XmlDocument::parse (noteIn (folder));

        if (xml == nullptr || ! xml->hasTagName ("TORQWAVE_LEFT_OFF") || xml->getIntAttribute ("version", 0) > formatVersion)
            return nullptr;

        return xml;
    }
}

State gather (const OpenFiles& files, const FilePlace& activePlace, const AudioEngine& engine, bool multitrack,
              const SessionPlace& sessionPlace, const torq::File& project, const Waiting& waiting)
{
    State s;
    s.open.multitrack = multitrack;
    s.open.session = engine.session.getFile();
    s.sessionCopy = engine.session.isDirty();
    s.open.rack = engine.createRackXml();
    s.sessionPlace = sessionPlace;
    s.project = project;

    for (int i = 0; i < files.size(); ++i)
    {
        const auto& doc = files.documentAt (i);

        if (doc.getFile() == torq::File() || files.linkAt (i) != nullptr)
            continue;

        if (i == files.getActiveIndex())
            s.open.active = (int) s.open.files.size();

        s.open.files.push_back ({ doc.getFile(), doc.getVideo(), i == files.getActiveIndex() ? activePlace : files.placeAt (i), nullptr });
    }

    s.open.active = torq::jlimit (0, torq::jmax (0, (int) s.open.files.size() - 1), s.open.active);

    for (auto& f : waiting.files)
        if (files.indexOf (f.file) < 0)
            s.waiting.files.push_back (f);

    if (s.open.session == torq::File() && ! s.sessionCopy)
    {
        s.waiting.session = waiting.session;
        s.waiting.sessionPlace = waiting.sessionPlace;
    }

    if (project == torq::File())
        s.waiting.project = waiting.project;

    return s;
}

std::unique_ptr<torq::XmlElement> toXml (const State& state)
{
    auto xml = std::make_unique<torq::XmlElement> ("TORQWAVE_LEFT_OFF");
    xml->setAttribute ("version", formatVersion);
    xml->setAttribute ("project", state.project.getFullPathName());

    // Every path in full: the note is not beside the files.
    if (state.sessionCopy)
    {
        // The session is in its copy. Its own file is only where it would be saved, so it is
        // named apart from the files to open, which have to be there.
        auto open = state.open;
        open.session = torq::File();
        xml->setAttribute ("sessionCopy", true);
        xml->setAttribute ("sessionFile", state.open.session.getFullPathName());
        xml->addChildElement (Project::toXml (open, {}).release());
    }
    else
    {
        xml->addChildElement (Project::toXml (state.open, {}).release());
    }

    writePlace (*xml->createNewChildElement ("SESSION_PLACE"), state.sessionPlace);

    if (! state.waiting.isEmpty())
    {
        Project::State kept;
        kept.files = state.waiting.files;
        kept.session = state.waiting.session;
        auto* waiting = xml->createNewChildElement ("WAITING");
        waiting->setAttribute ("project", state.waiting.project.getFullPathName());
        waiting->addChildElement (Project::toXml (kept, {}).release());
        writePlace (*waiting->createNewChildElement ("SESSION_PLACE"), state.waiting.sessionPlace);
    }

    return xml;
}

torq::File sessionCopy (const torq::File& folder)
{
    return folder.getChildFile ("Unsaved Session.tqsession");
}

bool isKept (const torq::File& folder)
{
    return parse (folder) != nullptr;
}

torq::String write (const State& state, const torq::File& folder)
{
    if (! folder.createDirectory())
        return "Couldn't make " + folder.getFullPathName() + ".";

    return toXml (state)->writeTo (noteIn (folder)) ? torq::String() : "Couldn't write " + noteIn (folder).getFullPathName() + ".";
}

void clear (const torq::File& folder)
{
    noteIn (folder).deleteFile();
    sessionCopy (folder).deleteFile();
    copyBeingWritten (folder).deleteFile();
}

Loaded load (const torq::File& folder, const BackgroundLoad::Loader& loader, const std::function<bool()>& keepGoing)
{
    Loaded out;
    const auto xml = parse (folder);

    if (xml == nullptr)
        return out;

    out.found = true;

    auto& state = out.state;

    if (auto* open = xml->getChildByName ("TORQWAVE_PROJECT"))
    {
        auto read = Project::fromXml (*open, {});
        state.open = std::move (read.state);
        out.missing = std::move (read.missing);
        state.waiting.files = std::move (read.missingFiles);
        state.waiting.session = read.missingSession;
    }

    // A session kept in a copy: the copy is the session, whether or not its own file is there.
    if (xml->getBoolAttribute ("sessionCopy"))
    {
        const auto path = xml->getStringAttribute ("sessionFile");
        const auto own = torq::File::isAbsolutePath (path) ? torq::File (path) : torq::File();

        if (sessionCopy (folder).existsAsFile())
        {
            state.sessionCopy = true;
            state.open.session = own;
        }
        else if (own.existsAsFile())
        {
            out.missing.add ("The changes to " + own.getFileName() + " that were not saved (their copy is no longer there; it was opened as last saved)");
            state.open.session = own;
        }
        else if (own != torq::File())
        {
            out.missing.add (own.getFullPathName());
            state.waiting.session = own;
        }
        else
        {
            out.missing.add ("The session that was never saved (its copy is no longer there)");
        }
    }

    state.sessionPlace = readPlace (xml->getChildByName ("SESSION_PLACE"));
    state.project = readProject (*xml, out.missing, state.waiting.project);

    // A session that is waiting keeps the place noted for it.
    if (state.waiting.session != torq::File())
        state.waiting.sessionPlace = state.sessionPlace;

    // What was waiting: back, it is opened after the others; still away, it goes on waiting.
    if (auto* waiting = xml->getChildByName ("WAITING"))
    {
        if (auto* kept = waiting->getChildByName ("TORQWAVE_PROJECT"))
        {
            auto read = Project::fromXml (*kept, {});
            out.missing.addArray (read.missing);

            for (auto& f : read.state.files)
                state.open.files.push_back (f);

            for (auto& f : read.missingFiles)
                state.waiting.files.push_back (f);

            if (state.open.session == torq::File() && state.waiting.session == torq::File() && ! state.sessionCopy)
            {
                const auto place = readPlace (waiting->getChildByName ("SESSION_PLACE"));

                if (read.state.session != torq::File())
                {
                    state.open.session = read.state.session;
                    state.sessionPlace = place;
                }
                else if (read.missingSession != torq::File())
                {
                    state.waiting.session = read.missingSession;
                    state.waiting.sessionPlace = place;
                }
            }
        }

        if (state.project == torq::File() && state.waiting.project == torq::File())
            state.project = readProject (*waiting, out.missing, state.waiting.project);
    }

    // Read each; one that can't be read is said, and waits with the others.
    std::vector<Project::OpenFile> readable;
    auto active = 0;

    for (size_t i = 0; i < state.open.files.size(); ++i)
    {
        const auto& f = state.open.files[i];
        AudioFileIO::Loaded loaded;

        if (keepGoing != nullptr && ! keepGoing())
            loaded.error = "Stopped before it was read.";
        else
            loaded = loader (f.file);

        if (loaded.snapshot == nullptr)
        {
            out.missing.add (f.file.getFileName() + ": " + (loaded.error.isNotEmpty() ? loaded.error : torq::String ("It is no longer there.")));
            state.waiting.files.push_back (f);
            continue;
        }

        // The one shown, or the one before it when that can't be read.
        if ((int) i <= state.open.active)
            active = (int) readable.size();

        readable.push_back (f);
        out.audio.push_back (std::move (loaded));
    }

    state.open.files = std::move (readable);
    state.open.active = active;
    return out;
}

FilePlace restoreFiles (Loaded& loaded, OpenFiles& files, AudioEngine& engine)
{
    auto restored = Project::restoreFiles (loaded.state.open, files, engine, &loaded.audio);
    loaded.missing.addArray (restored.missing);
    return restored.place;
}

//==============================================================================
Keeper::Keeper (torq::File f) : folder (std::move (f))
{
}

torq::String Keeper::note (const State& state, const SessionWriter& writeSession, bool sessionChanged)
{
    if (state.isEmpty())
    {
        if (mayClear && last != "none")
        {
            clear (folder);
            last = "none";
            copyWritten = false;
        }

        return {};
    }

    // Something is open: what was kept before is replaced, and from here on tracks what is open.
    mayClear = true;

    // The session first, so the note never speaks of a copy that isn't there.
    if (state.sessionCopy && (sessionChanged || ! copyWritten))
    {
        if (writeSession == nullptr)
            return "The session's unsaved changes could not be kept: nothing was given to write them.";

        if (! folder.createDirectory())
            return "Couldn't make " + folder.getFullPathName() + ".";

        const auto part = copyBeingWritten (folder);

        if (const auto error = writeSession (part); error.isNotEmpty())
        {
            part.deleteFile();
            return error;
        }

        if (! part.moveFileTo (sessionCopy (folder)))
        {
            part.deleteFile();
            return "Couldn't write " + sessionCopy (folder).getFullPathName() + ".";
        }

        copyWritten = true;
    }

    const auto text = toXml (state)->toString();

    if (text != last)
    {
        if (const auto error = write (state, folder); error.isNotEmpty())
            return error;

        last = text;
    }

    // A session saved or closed since: its copy goes once the note no longer speaks of it.
    if (! state.sessionCopy)
    {
        sessionCopy (folder).deleteFile();
        copyWritten = false;
    }

    return {};
}

//==============================================================================
void markStarted (const torq::File& folder)
{
    folder.createDirectory();
    markIn (folder).replaceWithText ("Torqwave was reopening what was open.");
}

void markFinished (const torq::File& folder)
{
    markIn (folder).deleteFile();
}

bool wasInterrupted (const torq::File& folder)
{
    return markIn (folder).existsAsFile();
}
}
