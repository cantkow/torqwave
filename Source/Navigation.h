#pragma once

#include <torq/TorqHeader.h>
#include "Session.h"

/** Moving the cursor between edges: the file's or session's start and end, the selection's ends
    and, in a session, the clips' starts and ends. */
namespace Navigation
{
    /** The nearest stop after from (or before it, going backwards), or none. */
    std::optional<torq::int64> nextEdge (const std::vector<torq::int64>& stops, torq::int64 from, bool forwards);

    /** A file's edges: its start and end, and the selection's ends when there is a selection. */
    std::vector<torq::int64> fileEdges (torq::int64 length, torq::Range<torq::int64> selection);

    /** A session's edges: its start and end, every clip's start and end on the tracks shown in the
        lanes, and the time selection's ends when there is one. */
    std::vector<torq::int64> sessionEdges (const SessionState&, torq::Range<torq::int64> timeSelection);
}
