#pragma once

#include "tq/Math.h"
#include "tq/Xml.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace tq
{
    //==========================================================================
    // Synchronization primitives
    class ScopedLock;
    class CriticalSection
    {
    public:
        using ScopedLockType = ScopedLock;
        void enter() const { mu.lock(); }
        bool tryEnter() const { return mu.try_lock(); }
        void exit() const { mu.unlock(); }

    private:
        mutable std::recursive_mutex mu;
    };

    class ScopedLock
    {
    public:
        explicit ScopedLock (const CriticalSection& cs) : lock (cs) { lock.enter(); }
        ~ScopedLock() { lock.exit(); }
        ScopedLock (const ScopedLock&) = delete;
        ScopedLock& operator= (const ScopedLock&) = delete;
    private:
        const CriticalSection& lock;
    };

    class ScopedSpinLock;
    class ScopedTrySpinLock;
    class SpinLock
    {
    public:
        using ScopedLockType    = ScopedSpinLock;
        using ScopedTryLockType = ScopedTrySpinLock;
        void enter() const noexcept
        {
            while (flag.test_and_set (std::memory_order_acquire))
            {
               #if defined(__aarch64__) || defined(_M_ARM64)
                asm volatile ("yield");
               #elif defined(__x86_64__) || defined(_M_X64)
                _mm_pause();
               #endif
            }
        }
        bool tryEnter() const noexcept { return ! flag.test_and_set (std::memory_order_acquire); }
        void exit() const noexcept { flag.clear (std::memory_order_release); }

    private:
        mutable std::atomic_flag flag = ATOMIC_FLAG_INIT;
    };

    class ScopedSpinLock
    {
    public:
        explicit ScopedSpinLock (const SpinLock& s) noexcept : sl (s) { sl.enter(); }
        ~ScopedSpinLock() noexcept { sl.exit(); }
        ScopedSpinLock (const ScopedSpinLock&) = delete;
        ScopedSpinLock& operator= (const ScopedSpinLock&) = delete;
    private:
        const SpinLock& sl;
    };

    class ScopedTrySpinLock
    {
    public:
        explicit ScopedTrySpinLock (const SpinLock& s) noexcept : sl (s), locked (s.tryEnter()) {}
        ~ScopedTrySpinLock() noexcept { if (locked) sl.exit(); }
        [[nodiscard]] bool isLocked() const noexcept { return locked; }
        ScopedTrySpinLock (const ScopedTrySpinLock&) = delete;
        ScopedTrySpinLock& operator= (const ScopedTrySpinLock&) = delete;
    private:
        const SpinLock& sl;
        bool locked = false;
    };

    //==========================================================================
    // Clean-room UTF-8 String & StringArray utilities
    namespace Str
    {
        [[nodiscard]] std::string toLower (std::string_view s);
        [[nodiscard]] std::string toUpper (std::string_view s);
        [[nodiscard]] std::string trim (std::string_view s);
        [[nodiscard]] bool equalsIgnoreCase (std::string_view a, std::string_view b) noexcept;
        [[nodiscard]] bool startsWith (std::string_view s, std::string_view prefix) noexcept;
        [[nodiscard]] bool endsWith (std::string_view s, std::string_view suffix) noexcept;
        [[nodiscard]] bool endsWithIgnoreCase (std::string_view s, std::string_view suffix) noexcept;
        [[nodiscard]] bool containsIgnoreCase (std::string_view haystack, std::string_view needle) noexcept;
        [[nodiscard]] std::string replaceAll (std::string_view s, std::string_view from, std::string_view to);
        [[nodiscard]] std::vector<std::string> split (std::string_view s, char delimiter, bool keepEmpty = false);
        [[nodiscard]] std::vector<std::string> splitLines (std::string_view s);
        [[nodiscard]] std::string join (const std::vector<std::string>& parts, std::string_view sep);
        [[nodiscard]] int64_t toInt64 (std::string_view s, int64_t fallback = 0) noexcept;
        [[nodiscard]] double toDouble (std::string_view s, double fallback = 0.0) noexcept;
    }

    //==========================================================================
    // Clean-room High-Resolution & Wall-Clock Time
    class Time
    {
    public:
        Time() noexcept = default;
        explicit Time (int64_t epochMs) noexcept : msSinceEpoch (epochMs) {}

        [[nodiscard]] static Time getCurrentTime() noexcept;
        [[nodiscard]] static int64_t currentTimeMillis() noexcept;
        [[nodiscard]] static double getMillisecondCounterHiRes() noexcept;
        [[nodiscard]] static uint32_t getMillisecondCounter() noexcept;

        [[nodiscard]] int64_t toMilliseconds() const noexcept { return msSinceEpoch; }
        [[nodiscard]] std::string toISO8601 (bool includeDividerChars = true) const;

    private:
        int64_t msSinceEpoch = 0;
    };

    //==========================================================================
    // Clean-room File & Atomic TemporaryFile
    class File
    {
    public:
        File() = default;
        explicit File (std::filesystem::path p) : path (std::move (p)) {}
        explicit File (std::string_view utf8Path) : path (std::string (utf8Path)) {}
        explicit File (const char* utf8Path) : path (utf8Path ? std::string (utf8Path) : std::string()) {}

        [[nodiscard]] const std::filesystem::path& nativePath() const noexcept { return path; }
        [[nodiscard]] std::string getFullPathName() const;
        [[nodiscard]] std::string getFileName() const;
        [[nodiscard]] std::string getFileNameWithoutExtension() const;
        [[nodiscard]] std::string getFileExtension() const;
        [[nodiscard]] bool hasFileExtension (std::string_view semicolonSeparatedExts) const;

        [[nodiscard]] bool exists() const noexcept;
        [[nodiscard]] bool existsAsFile() const noexcept;
        [[nodiscard]] bool isDirectory() const noexcept;
        [[nodiscard]] int64_t getSize() const noexcept;
        [[nodiscard]] Time getLastModificationTime() const noexcept;

        [[nodiscard]] File getParentDirectory() const;
        [[nodiscard]] File getChildFile (std::string_view rel) const;
        [[nodiscard]] File withFileExtension (std::string_view newExt) const;

        bool createDirectory() const noexcept;
        bool deleteFile() const noexcept;
        bool deleteRecursively() const noexcept;
        bool moveFileTo (const File& target) const noexcept;
        bool copyFileTo (const File& target) const noexcept;

        [[nodiscard]] std::string loadFileAsString() const;
        [[nodiscard]] std::vector<uint8_t> loadFileAsBytes() const;
        bool replaceWithText (std::string_view text) const;
        bool replaceWithData (const void* data, size_t size) const;

        [[nodiscard]] std::vector<File> findChildFiles (bool files, bool dirs, bool recursive = false) const;

        [[nodiscard]] static File getSpecialTempDirectory();
        [[nodiscard]] static File getUserHomeDirectory();
        [[nodiscard]] static File getUserApplicationDataDirectory();
        [[nodiscard]] static File getCurrentExecutableFile();

        bool operator== (const File& o) const noexcept { return path == o.path; }
        bool operator!= (const File& o) const noexcept { return path != o.path; }
        bool operator<  (const File& o) const noexcept { return path < o.path; }

    private:
        std::filesystem::path path;
    };

    /** Atomic temporary file helper (writes sibling temp file and renames atomically into target). */
    class TemporaryFile
    {
    public:
        explicit TemporaryFile (std::string_view suffix = ".tmp");
        explicit TemporaryFile (const File& targetFile, std::string_view suffix = ".tmp");
        ~TemporaryFile();

        TemporaryFile (const TemporaryFile&) = delete;
        TemporaryFile& operator= (const TemporaryFile&) = delete;

        [[nodiscard]] const File& getFile() const noexcept { return tempFile; }
        [[nodiscard]] const File& getTargetFile() const noexcept { return targetFile; }
        bool overwriteTargetFileWithTemporary();

    private:
        File targetFile;
        File tempFile;
        bool moved = false;
    };

    //==========================================================================
    // Clean-room Thread base class
    class Thread
    {
    public:
        explicit Thread (std::string threadName);
        virtual ~Thread();

        Thread (const Thread&) = delete;
        Thread& operator= (const Thread&) = delete;

        void startThread (int priority = 2);
        void signalThreadShouldExit() noexcept { shouldExit.store (true, std::memory_order_release); }
        [[nodiscard]] bool threadShouldExit() const noexcept { return shouldExit.load (std::memory_order_acquire); }
        [[nodiscard]] bool isThreadRunning() const noexcept  { return running.load (std::memory_order_acquire); }
        bool stopThread (int timeOutMilliseconds = 4000);
        bool waitForThreadToExit (int timeOutMilliseconds) const noexcept
        {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds (max (0, timeOutMilliseconds));
            while (running.load (std::memory_order_acquire))
            {
                if (timeOutMilliseconds >= 0 && std::chrono::steady_clock::now() >= deadline)
                    return false;
                std::this_thread::sleep_for (std::chrono::milliseconds (1));
            }
            return true;
        }

        static Thread* getCurrentThread() noexcept;
        static void sleep (int milliseconds);
        static void yield();

    protected:
        virtual void run() = 0;

    private:
        std::string name;
        std::thread worker;
        std::atomic<bool> shouldExit { false };
        std::atomic<bool> running { false };
    };

    //==========================================================================
    // Clean-room XML-backed PropertiesFile
    class PropertiesFile
    {
    public:
        explicit PropertiesFile (File storageFile);
        ~PropertiesFile();

        void setValue (const std::string& key, const std::string& val);
        void setValue (const std::string& key, int val);
        void setValue (const std::string& key, double val);
        void setValue (const std::string& key, bool val);
        void removeValue (const std::string& key);

        [[nodiscard]] std::string getValue (const std::string& key, std::string_view def = {}) const;
        [[nodiscard]] int getIntValue (const std::string& key, int def = 0) const;
        [[nodiscard]] double getDoubleValue (const std::string& key, double def = 0.0) const;
        [[nodiscard]] bool getBoolValue (const std::string& key, bool def = false) const;
        [[nodiscard]] bool containsKey (const std::string& key) const;

        bool saveIfNeeded();
        bool save();

    private:
        File file;
        mutable std::mutex mu;
        std::map<std::string, std::string> values;
        bool dirty = false;

        void load();
    };

    //==========================================================================
    // Clean-room DynamicLibrary & SystemStats
    class DynamicLibrary
    {
    public:
        DynamicLibrary() = default;
        ~DynamicLibrary() { close(); }
        DynamicLibrary (const DynamicLibrary&) = delete;
        DynamicLibrary& operator= (const DynamicLibrary&) = delete;

        bool open (const std::string& path);
        void close();
        [[nodiscard]] void* getFunction (const std::string& symbolName) const;
        [[nodiscard]] bool isOpen() const noexcept { return handle != nullptr; }

    private:
        void* handle = nullptr;
    };

    namespace SystemStats
    {
        [[nodiscard]] int getNumCpus() noexcept;
        [[nodiscard]] std::string getOperatingSystemName();
        [[nodiscard]] std::string getStackBacktrace();
    }
}
