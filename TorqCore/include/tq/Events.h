#pragma once

#include "tq/Math.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

namespace tq
{
    /** Clean-room lock-free single-producer single-consumer FIFO index tracker. */
    class AbstractFifo
    {
    public:
        explicit AbstractFifo (int capacity) noexcept : totalSize (max (1, capacity)) {}

        void reset() noexcept
        {
            readPos.store (0, std::memory_order_relaxed);
            writePos.store (0, std::memory_order_relaxed);
        }

        [[nodiscard]] int getTotalSize() const noexcept { return totalSize; }

        [[nodiscard]] int getNumReady() const noexcept
        {
            const int w = writePos.load (std::memory_order_acquire);
            const int r = readPos.load (std::memory_order_acquire);
            return w >= r ? (w - r) : (totalSize - r + w);
        }

        [[nodiscard]] int getFreeSpace() const noexcept
        {
            return totalSize - getNumReady() - 1;
        }

        void prepareToWrite (int numToWrite, int& start1, int& size1, int& start2, int& size2) const noexcept
        {
            const int freeSp = getFreeSpace();
            const int count = clamp (0, freeSp, numToWrite);
            const int w = writePos.load (std::memory_order_relaxed);
            start1 = w;
            size1 = min (count, totalSize - w);
            start2 = 0;
            size2 = count - size1;
        }

        void finishedWrite (int numWritten) noexcept
        {
            const int w = writePos.load (std::memory_order_relaxed);
            writePos.store ((w + numWritten) % totalSize, std::memory_order_release);
        }

        void prepareToRead (int numWanted, int& start1, int& size1, int& start2, int& size2) const noexcept
        {
            const int ready = getNumReady();
            const int count = clamp (0, ready, numWanted);
            const int r = readPos.load (std::memory_order_relaxed);
            start1 = r;
            size1 = min (count, totalSize - r);
            start2 = 0;
            size2 = count - size1;
        }

        void finishedRead (int numRead) noexcept
        {
            const int r = readPos.load (std::memory_order_relaxed);
            readPos.store ((r + numRead) % totalSize, std::memory_order_release);
        }

    private:
        int totalSize = 1;
        std::atomic<int> readPos { 0 };
        std::atomic<int> writePos { 0 };
    };

    //==========================================================================
    /** Clean-room waitable synchronization event. */
    class WaitableEvent
    {
    public:
        explicit WaitableEvent (bool manualResetMode = false) noexcept : manualReset (manualResetMode) {}

        void signal()
        {
            {
                std::lock_guard<std::mutex> lock (mu);
                signaled = true;
            }
            if (manualReset) cv.notify_all();
            else             cv.notify_one();
        }

        void reset()
        {
            std::lock_guard<std::mutex> lock (mu);
            signaled = false;
        }

        bool wait (int timeoutMs = -1)
        {
            std::unique_lock<std::mutex> lock (mu);
            if (timeoutMs < 0)
            {
                cv.wait (lock, [this] { return signaled; });
            }
            else
            {
                if (! cv.wait_for (lock, std::chrono::milliseconds (timeoutMs), [this] { return signaled; }))
                    return false;
            }
            if (! manualReset)
                signaled = false;
            return true;
        }

    private:
        bool manualReset = false;
        bool signaled = false;
        std::mutex mu;
        std::condition_variable cv;
    };

    //==========================================================================
    class Timer;

    /** Clean-room message-thread dispatch loop (callAsync + timers + headless pumping). */
    class MessageLoop
    {
    public:
        static MessageLoop& instance();

        void callAsync (std::function<void()> fn);
        void dispatchPending();
        void runUntil (int milliseconds);
        void requestQuit() noexcept;
        void resetQuit() noexcept;
        [[nodiscard]] bool quitRequested() const noexcept;

        void registerTimer (Timer* t, int intervalMs);
        void unregisterTimer (Timer* t);

    private:
        MessageLoop() = default;

        struct TimerEntry
        {
            Timer* timer = nullptr;
            int intervalMs = 100;
            std::chrono::steady_clock::time_point nextFire;
        };

        std::mutex mu;
        std::vector<std::function<void()>> queue;
        std::vector<TimerEntry> timers;
        std::atomic<bool> quit { false };
    };

    /** Clean-room periodic message-thread timer. */
    class Timer
    {
    public:
        virtual ~Timer() { stopTimer(); }

        void startTimer (int intervalMs)
        {
            running = true;
            MessageLoop::instance().registerTimer (this, max (1, intervalMs));
        }

        void startTimerHz (int hz)
        {
            startTimer (max (1, 1000 / max (1, hz)));
        }

        void stopTimer()
        {
            if (running)
            {
                running = false;
                MessageLoop::instance().unregisterTimer (this);
            }
        }

        [[nodiscard]] bool isTimerRunning() const noexcept { return running; }
        virtual void timerCallback() = 0;

    private:
        bool running = false;
    };

    /** Clean-room coalesced asynchronous updater. */
    class AsyncUpdater
    {
    public:
        virtual ~AsyncUpdater() { cancelPendingUpdate(); }

        void triggerAsyncUpdate();
        void cancelPendingUpdate() noexcept { pending.store (false, std::memory_order_relaxed); }
        [[nodiscard]] bool isUpdatePending() const noexcept { return pending.load (std::memory_order_relaxed); }

        virtual void handleAsyncUpdate() = 0;

    private:
        std::atomic<bool> pending { false };
        std::shared_ptr<std::atomic<bool>> alive { std::make_shared<std::atomic<bool>> (true) };
    };

    //==========================================================================
    class ChangeBroadcaster;

    class ChangeListener
    {
    public:
        virtual ~ChangeListener() = default;
        virtual void changeListenerCallback (ChangeBroadcaster* source) = 0;
    };

    class ChangeBroadcaster
    {
    public:
        virtual ~ChangeBroadcaster() = default;

        void addChangeListener (ChangeListener* l);
        void removeChangeListener (ChangeListener* l);
        void sendChangeMessage();
        void sendSynchronousChangeMessage();

    private:
        std::vector<ChangeListener*> listeners;
        std::shared_ptr<std::atomic<bool>> alive { std::make_shared<std::atomic<bool>> (true) };
    };
}
