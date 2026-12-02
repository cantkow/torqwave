#pragma once

#include "torq/TorqCore.h"
#include "tq/CoreTypes.h"
#include "tq/Events.h"
#include "tq/Ipc.h"

#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace torq
{
    class File;

    using CriticalSection = tq::CriticalSection;
    using ScopedLock      = tq::ScopedLock;
    using SpinLock        = tq::SpinLock;
    using WaitableEvent   = tq::WaitableEvent;
    using AbstractFifo    = tq::AbstractFifo;

    class ScopedTryLock
    {
    public:
        explicit ScopedTryLock (const CriticalSection& cs) : lock (cs), locked (cs.tryEnter()) {}
        ~ScopedTryLock() { if (locked) lock.exit(); }
        [[nodiscard]] bool isLocked() const noexcept { return locked; }
        ScopedTryLock (const ScopedTryLock&) = delete;
        ScopedTryLock& operator= (const ScopedTryLock&) = delete;
    private:
        const CriticalSection& lock;
        bool locked = false;
    };

    /** Clean-room Thread base class accepting torq::String name. */
    class Thread : public tq::Thread
    {
    public:
        enum class Priority { highest = 4, high = 3, normal = 2, low = 1, background = 0 };
        using ThreadID = void*;

        explicit Thread (const String& threadName) : tq::Thread (threadName.toStdString()) {}
        static ThreadID getCurrentThreadId() noexcept
        {
            static thread_local int marker = 0;
            return static_cast<void*> (&marker);
        }
        using tq::Thread::startThread;
        void startThread (Priority p) { tq::Thread::startThread (static_cast<int> (p)); }
        static void launch (std::function<void()> fn)
        {
            if (fn) std::thread (std::move (fn)).detach();
        }
        static void launch (Priority, std::function<void()> fn)
        {
            launch (std::move (fn));
        }
        bool wait (int timeOutMs) const
        {
            if (timeOutMs < 0) timeOutMs = 10;
            return waitEvt.wait (timeOutMs);
        }
        void notify() const { waitEvt.signal(); }
        void signalThreadShouldExit() noexcept { tq::Thread::signalThreadShouldExit(); waitEvt.signal(); }
    private:
        mutable tq::WaitableEvent waitEvt { false };
    };

    //==========================================================================
    // ThreadPool & ThreadPoolJob
    class ThreadPoolJob
    {
    public:
        enum JobStatus { jobHasFinished = 0, jobNeedsRunningAgain };
        explicit ThreadPoolJob (const String& name) : jobName (name) {}
        virtual ~ThreadPoolJob() = default;
        virtual JobStatus runJob() = 0;
        [[nodiscard]] bool shouldExit() const noexcept { return exitFlag.load (std::memory_order_acquire); }
        void signalJobShouldExit() noexcept { exitFlag.store (true, std::memory_order_release); }
        [[nodiscard]] const String& getJobName() const noexcept { return jobName; }
        [[nodiscard]] static ThreadPoolJob* getCurrentThreadPoolJob() noexcept { return currentJobSlot(); }
    private:
        friend class ThreadPool;
        static ThreadPoolJob*& currentJobSlot() noexcept
        {
            static thread_local ThreadPoolJob* current = nullptr;
            return current;
        }
        String jobName;
        std::atomic<bool> exitFlag { false };
    };

    struct ThreadPoolOptions
    {
        String threadName;
        int numberOfThreads = jmax (1, tq::SystemStats::getNumCpus());
        [[nodiscard]] ThreadPoolOptions withThreadName (const String& n) const
        {
            auto o = *this; o.threadName = n; return o;
        }
        [[nodiscard]] ThreadPoolOptions withNumberOfThreads (int n) const
        {
            auto o = *this; o.numberOfThreads = jmax (1, n); return o;
        }
    };

    class ThreadPool
    {
    public:
        explicit ThreadPool (const ThreadPoolOptions& opts = {}) { start (opts.numberOfThreads); }
        explicit ThreadPool (int numThreads) { start (jmax (1, numThreads)); }
        ~ThreadPool() { shutdown(); }

        void addJob (std::function<void()> fn)
        {
            {
                std::lock_guard<std::mutex> lock (mu);
                tasks.push_back ({ std::move (fn), nullptr, false });
            }
            cv.notify_one();
        }
        void addJob (ThreadPoolJob* job, bool deleteJobWhenFinished)
        {
            if (! job) return;
            {
                std::lock_guard<std::mutex> lock (mu);
                tasks.push_back ({ {}, job, deleteJobWhenFinished });
            }
            cv.notify_one();
        }
        void removeAllJobs (bool interruptRunning, int)
        {
            std::lock_guard<std::mutex> lock (mu);
            for (auto& t : tasks)
            {
                if (t.job && interruptRunning) t.job->signalJobShouldExit();
                if (t.job && t.deleteWhenDone) delete t.job;
            }
            tasks.clear();
            if (interruptRunning)
                for (auto* j : activeJobs)
                    if (j) j->signalJobShouldExit();
        }
        [[nodiscard]] int getNumJobs() const
        {
            std::lock_guard<std::mutex> lock (mu);
            return static_cast<int> (tasks.size()) + activeCount.load();
        }

    private:
        struct Task { std::function<void()> fn; ThreadPoolJob* job = nullptr; bool deleteWhenDone = false; };
        mutable std::mutex mu;
        std::condition_variable cv;
        std::deque<Task> tasks;
        std::vector<ThreadPoolJob*> activeJobs;
        std::vector<std::thread> workers;
        std::atomic<bool> stop { false };
        std::atomic<int> activeCount { 0 };

        void start (int n)
        {
            for (int i = 0; i < n; ++i)
            {
                workers.emplace_back ([this] {
                    for (;;)
                    {
                        Task task;
                        {
                            std::unique_lock<std::mutex> lock (mu);
                            cv.wait (lock, [this] { return stop.load() || ! tasks.empty(); });
                            if (stop.load() && tasks.empty()) return;
                            task = std::move (tasks.front());
                            tasks.pop_front();
                            if (task.job) activeJobs.push_back (task.job);
                        }
                        ++activeCount;
                        if (task.fn)
                        {
                            task.fn();
                        }
                        else if (task.job)
                        {
                            ThreadPoolJob::currentJobSlot() = task.job;
                            while (! stop.load() && ! task.job->shouldExit()
                                   && task.job->runJob() == ThreadPoolJob::jobNeedsRunningAgain) {}
                            ThreadPoolJob::currentJobSlot() = nullptr;
                            {
                                std::lock_guard<std::mutex> lock (mu);
                                activeJobs.erase (std::remove (activeJobs.begin(), activeJobs.end(), task.job), activeJobs.end());
                            }
                            if (task.deleteWhenDone) delete task.job;
                        }
                        --activeCount;
                    }
                });
            }
        }
        void shutdown()
        {
            {
                std::lock_guard<std::mutex> lock (mu);
                stop.store (true);
                for (auto* j : activeJobs)
                    if (j) j->signalJobShouldExit();
            }
            cv.notify_all();
            for (auto& w : workers) if (w.joinable()) w.join();
            workers.clear();
        }
    };

    //==========================================================================
    // TimeSliceClient & TimeSliceThread
    class TimeSliceClient
    {
    public:
        virtual ~TimeSliceClient() = default;
        virtual int useTimeSlice() = 0;
    };

    class TimeSliceThread : public Thread
    {
    public:
        explicit TimeSliceThread (const String& name) : Thread (name) {}
        ~TimeSliceThread() override { stopThread (2000); }

        void addTimeSliceClient (TimeSliceClient* c)
        {
            if (! c) return;
            std::lock_guard<std::mutex> lock (mu);
            if (std::find (clients.begin(), clients.end(), c) == clients.end())
                clients.push_back (c);
            notify();
        }
        void removeTimeSliceClient (TimeSliceClient* c)
        {
            std::lock_guard<std::mutex> lock (mu);
            clients.erase (std::remove (clients.begin(), clients.end(), c), clients.end());
        }
        void moveToFrontOfQueue (TimeSliceClient* c)
        {
            std::lock_guard<std::mutex> lock (mu);
            auto it = std::find (clients.begin(), clients.end(), c);
            if (it != clients.end()) { clients.erase (it); clients.insert (clients.begin(), c); }
        }

    protected:
        void run() override
        {
            while (! threadShouldExit())
            {
                int nextWait = 250;
                std::vector<TimeSliceClient*> snap;
                {
                    std::lock_guard<std::mutex> lock (mu);
                    snap = clients;
                }
                for (auto* c : snap)
                {
                    if (threadShouldExit()) break;
                    const int r = c->useTimeSlice();
                    if (r >= 0) nextWait = jmin (nextWait, r);
                }
                if (nextWait > 0) wait (nextWait);
            }
        }

    private:
        std::mutex mu;
        std::vector<TimeSliceClient*> clients;
    };

    //==========================================================================
    // ChildProcess (OS process spawn + stdout/stderr pipe, zero third-party)
    class ChildProcess
    {
    public:
        enum StreamFlags { wantStdOut = 1, wantStdErr = 2 };

        ChildProcess();
        ~ChildProcess();
        ChildProcess (const ChildProcess&) = delete;
        ChildProcess& operator= (const ChildProcess&) = delete;

        bool start (const String& commandLine, int streamFlags = wantStdOut | wantStdErr);
        bool start (const StringArray& arguments, int streamFlags = wantStdOut | wantStdErr);
        [[nodiscard]] bool isRunning() const;
        int readProcessOutput (void* destBuffer, int numBytesToRead);
        [[nodiscard]] String readAllProcessOutput();
        bool waitForProcessToFinish (int timeoutMs) const;
        [[nodiscard]] uint32 getExitCode() const;
        bool kill();

    private:
        struct Impl;
        std::unique_ptr<Impl> impl;
    };

    //==========================================================================
    // ChildProcessWorker & ChildProcessCoordinator (backed by clean-room tq::IpcChannel + tq::ChildProcess)
    class ChildProcessWorker
    {
    public:
        ChildProcessWorker() = default;
        virtual ~ChildProcessWorker()
        {
            stopping.store (true);
            channel.close();
            if (readerThread.joinable()) readerThread.join();
        }

        bool initialiseFromCommandLine (const String& commandLine, const String& commandLineUniqueID)
        {
            const String marker = "--" + commandLineUniqueID + "=";
            const int idx = commandLine.indexOf (marker);
            if (idx < 0) return false;
            String rest = commandLine.substring (idx + marker.length()).trim();
            const int sp = rest.indexOfChar (' ');
            const String endpoint = (sp >= 0 ? rest.substring (0, sp) : rest).unquoted();
            if (endpoint.isEmpty() || ! channel.connect (endpoint.toStdString()))
                return false;

            handleConnectionMade();
            stopping.store (false);
            readerThread = std::thread ([this] {
                std::vector<uint8_t> payload;
                while (! stopping.load())
                {
                    if (! channel.receiveMessage (payload, 250))
                    {
                        if (! channel.isConnected()) break;
                        continue;
                    }
                    MemoryBlock mb (payload.data(), payload.size());
                    handleMessageFromCoordinator (mb);
                }
                if (! stopping.load())
                    handleConnectionLost();
            });
            return true;
        }

        bool sendMessageToCoordinator (const MemoryBlock& message)
        {
            return channel.sendMessage (std::span<const uint8_t> (
                static_cast<const uint8_t*> (message.getData()), message.getSize()));
        }

        virtual void handleMessageFromCoordinator (const MemoryBlock&) = 0;
        virtual void handleConnectionMade() {}
        virtual void handleConnectionLost() {}

    private:
        tq::IpcChannel channel;
        std::atomic<bool> stopping { false };
        std::thread readerThread;
    };

    class ChildProcessCoordinator
    {
    public:
        ChildProcessCoordinator() = default;
        virtual ~ChildProcessCoordinator() { killWorkerProcess(); }

        bool launchWorkerProcess (const File& executableToLaunch,
                                  const String& commandLineUniqueID,
                                  int timeoutMs = 0,
                                  int streamFlags = 0);

        void killWorkerProcess()
        {
            stopping.store (true);
            channel.close();
            proc.kill();
            if (readerThread.joinable()) readerThread.join();
        }

        bool sendMessageToWorker (const MemoryBlock& message)
        {
            return channel.sendMessage (std::span<const uint8_t> (
                static_cast<const uint8_t*> (message.getData()), message.getSize()));
        }

        virtual void handleMessageFromWorker (const MemoryBlock&) = 0;
        virtual void handleConnectionLost() {}

    protected:
        tq::IpcChannel channel;
        tq::ChildProcess proc;
        std::atomic<bool> stopping { false };
        std::thread readerThread;
    };
}
