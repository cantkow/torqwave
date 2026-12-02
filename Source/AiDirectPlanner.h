#pragma once

#include "AiWorkspace.h"

namespace Ai::DirectPlanner
{
    struct Result
    {
        bool handled = false;           // true if all clauses matched and executed without fatal error
        bool partial = false;           // true if at least one clause succeeded and others were unmatched
        torq::String answer;            // concise summary of actions planned
        torq::StringArray unmatched;    // clauses that require an LLM
    };

    /** Deterministic offline natural-language command planner. Parses direct single or compound
        commands and executes every matched action strictly through workspace.run(...). */
    Result run (Workspace& workspace, const torq::String& request);
}
