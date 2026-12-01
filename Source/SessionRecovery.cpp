#include "SessionRecovery.h"
#include "PreviousName.h"

namespace SessionRecovery
{
namespace
{
    torq::File sessionIn (const torq::File& folder)   { return folder.getChildFile ("Recovered.tqsession"); }
    torq::File noteIn (const torq::File& folder)      { return folder.getChildFile ("Recovered.xml"); }
}

torq::String write (const SessionState& state, const torq::File& original,
                    const std::function<std::unique_ptr<torq::XmlElement> (torq::uint32)>& trackEffects,
                    const torq::File& folder)
{
    if (! folder.createDirectory())
        return "Couldn't make " + folder.getFullPathName() + ".";

    if (const auto error = SessionFile::save (state, sessionIn (folder), trackEffects); error.isNotEmpty())
        return error;

    torq::XmlElement note ("TORQWAVE_RECOVERY");
    note.setAttribute ("original", original.getFullPathName());
    note.setAttribute ("written", torq::String (torq::Time::getCurrentTime().toMilliseconds()));
    return note.writeTo (noteIn (folder)) ? torq::String() : "Couldn't write " + noteIn (folder).getFullPathName() + ".";
}

std::optional<Copy> find (const torq::File& folder)
{
    if (! sessionIn (folder).existsAsFile())
        return std::nullopt;

    Copy copy { sessionIn (folder), {}, sessionIn (folder).getLastModificationTime() };

    // Without the note (it is written after the session), the copy is still worth offering.
    if (const auto note = torq::XmlDocument::parse (noteIn (folder)); note != nullptr && PreviousName::hasTag (*note, "TORQWAVE_RECOVERY"))
    {
        if (const auto path = note->getStringAttribute ("original"); torq::File::isAbsolutePath (path))
            copy.original = torq::File (path);

        copy.written = torq::Time (note->getStringAttribute ("written").getLargeIntValue());
    }

    return copy;
}

void clear (const torq::File& folder)
{
    sessionIn (folder).deleteFile();
    noteIn (folder).deleteFile();
}
}
