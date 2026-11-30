#pragma once

#include <torq/TorqHeader.h>

namespace TestUtils
{
    inline int failures = 0;

    /** The app that runs as the plug-in scan worker: the one built with the tests, or the one
        named with --app (a signed or packaged copy). */
    inline torq::File appExecutable { TORQWAVE_APP_EXECUTABLE };

    inline void check (bool ok, const torq::String& what)
    {
        std::cout << (ok ? "PASS  " : "FAIL  ") << what << std::endl;
        failures += ok ? 0 : 1;
    }

    /** Pumps the message loop until the predicate holds or the timeout passes. */
    inline bool runUntil (std::function<bool()> done, int timeoutMs)
    {
        const auto end = torq::Time::getMillisecondCounter() + (torq::uint32) timeoutMs;

        while (! done() && torq::Time::getMillisecondCounter() < end)
            torq::MessageManager::getInstance()->runDispatchLoopUntil (20);

        return done();
    }
}
