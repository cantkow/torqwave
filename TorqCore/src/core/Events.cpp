#include "tq/Events.h"

#include <algorithm>
#include <thread>

#if defined(__APPLE__)
 #include <CoreFoundation/CoreFoundation.h>
#endif

namespace tq
{
MessageLoop& MessageLoop::instance()
{
    static MessageLoop loop;
    return loop;
}

void MessageLoop::callAsync (std::function<void()> fn)
{
    if (! fn) return;
    std::lock_guard<std::mutex> lock (mu);
    queue.push_back (std::move (fn));
}

void MessageLoop::registerTimer (Timer* t, int intervalMs)
{
    if (! t) return;
    const auto now = std::chrono::steady_clock::now();
    std::lock_guard<std::mutex> lock (mu);
    for (auto& e : timers)
    {
        if (e.timer == t)
        {
            e.intervalMs = intervalMs;
            e.nextFire = now + std::chrono::milliseconds (intervalMs);
            return;
        }
    }
    timers.push_back ({ t, intervalMs, now + std::chrono::milliseconds (intervalMs) });
}

void MessageLoop::unregisterTimer (Timer* t)
{
    std::lock_guard<std::mutex> lock (mu);
    timers.erase (std::remove_if (timers.begin(), timers.end(), [t] (const TimerEntry& e) { return e.timer == t; }),
                  timers.end());
}

void MessageLoop::dispatchPending (bool pumpPlatformLoop)
{
   #if defined(__APPLE__)
    if (pumpPlatformLoop)
        CFRunLoopRunInMode (kCFRunLoopDefaultMode, 0.0, true);
   #else
    (void) pumpPlatformLoop;
   #endif
    // Drain async queue
    std::vector<std::function<void()>> batch;
    {
        std::lock_guard<std::mutex> lock (mu);
        batch.swap (queue);
    }
    for (auto& fn : batch)
        if (fn) fn();

    // Fire due timers
    const auto now = std::chrono::steady_clock::now();
    std::vector<Timer*> due;
    {
        std::lock_guard<std::mutex> lock (mu);
        for (auto& e : timers)
        {
            if (now >= e.nextFire)
            {
                due.push_back (e.timer);
                e.nextFire = now + std::chrono::milliseconds (e.intervalMs);
            }
        }
    }
    for (Timer* t : due)
    {
        // Re-check timer is still registered before invoking
        bool stillAlive = false;
        {
            std::lock_guard<std::mutex> lock (mu);
            for (const auto& e : timers)
                if (e.timer == t) { stillAlive = true; break; }
        }
        if (stillAlive)
            t->timerCallback();
    }
}

void MessageLoop::runUntil (int milliseconds)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds (max (0, milliseconds));
    do
    {
        dispatchPending();
        if (quit.load (std::memory_order_relaxed))
            break;
        const auto now = std::chrono::steady_clock::now();
        if (now >= deadline)
            break;
       #if defined(__APPLE__)
        CFRunLoopRunInMode (kCFRunLoopDefaultMode, 0.001, true);
       #else
        std::this_thread::sleep_for (std::chrono::milliseconds (1));
       #endif
    }
    while (true);
}

void MessageLoop::requestQuit() noexcept { quit.store (true, std::memory_order_relaxed); }
void MessageLoop::resetQuit() noexcept   { quit.store (false, std::memory_order_relaxed); }
bool MessageLoop::quitRequested() const noexcept { return quit.load (std::memory_order_relaxed); }

//==============================================================================
void AsyncUpdater::triggerAsyncUpdate()
{
    bool expected = false;
    if (! pending.compare_exchange_strong (expected, true, std::memory_order_acq_rel))
        return;

    std::weak_ptr<std::atomic<bool>> weakAlive = alive;
    MessageLoop::instance().callAsync ([this, weakAlive] {
        if (auto guard = weakAlive.lock())
        {
            if (pending.exchange (false, std::memory_order_acq_rel))
                handleAsyncUpdate();
        }
    });
}

//==============================================================================
void ChangeBroadcaster::addChangeListener (ChangeListener* l)
{
    if (l && std::find (listeners.begin(), listeners.end(), l) == listeners.end())
        listeners.push_back (l);
}

void ChangeBroadcaster::removeChangeListener (ChangeListener* l)
{
    listeners.erase (std::remove (listeners.begin(), listeners.end(), l), listeners.end());
}

void ChangeBroadcaster::sendSynchronousChangeMessage()
{
    auto snapshot = listeners;
    for (ChangeListener* l : snapshot)
        if (l) l->changeListenerCallback (this);
}

void ChangeBroadcaster::sendChangeMessage()
{
    bool expected = false;
    if (! changePending.compare_exchange_strong (expected, true, std::memory_order_acq_rel))
        return;

    std::weak_ptr<std::atomic<bool>> weakAlive = alive;
    MessageLoop::instance().callAsync ([this, weakAlive] {
        if (auto guard = weakAlive.lock())
        {
            if (changePending.exchange (false, std::memory_order_acq_rel))
                sendSynchronousChangeMessage();
        }
    });
}
}
