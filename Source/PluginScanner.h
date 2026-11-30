#pragma once

#include <torq/TorqHeader.h>

/** Command-line token that makes the app start as a plug-in scanning worker instead of the editor. */
inline constexpr const char* scannerProcessUID = "torqwave-plugin-scanner";

//==============================================================================
/** Runs inside the worker process: receives (format, file) requests, loads the plug-in, checks
    that each type in it works (created at 48 kHz, 16 blocks of noise or a note played through it,
    every output sample finite, its state read and restored) and sends back the descriptions of
    the ones that do as XML, with the reasons for the ones that don't.

    A plug-in that crashes takes down only this process, which exits at once instead of leaving
    a crash report for macOS to show. */
class ScannerWorker final : private torq::ChildProcessWorker,
                            private torq::AsyncUpdater
{
public:
    ScannerWorker();

    /** Starts the worker if the command line asks for one; hides it from the Dock. */
    bool initialiseFromCommandLine (const torq::String& commandLine, const torq::String& uid);

    /** Empty when the plug-in works, otherwise why it doesn't. */
    static torq::String check (torq::AudioPluginFormat&, const torq::PluginDescription&);
    static torq::String check (torq::AudioPluginInstance&);

private:
    void handleMessageFromCoordinator (const torq::MemoryBlock&) override;
    void handleConnectionMade() override;
    void handleConnectionLost() override;
    void handleAsyncUpdate() override;

    /** Finds the types in a plug-in file and checks each. */
    torq::XmlElement scan (torq::AudioPluginFormat&, const torq::String& identifier);
    void scanAudioUnit (torq::AudioPluginFormat&, const torq::String& identifier);

    /** Opens one plug-in type and replies with its facts for the plug-in catalogue. */
    void describe (torq::AudioPluginFormat&, const torq::PluginDescription&);
    void reply (const torq::XmlElement&);
    static torq::String missingCodeReason (const torq::String& formatName, const torq::String& identifier);

    bool waitingForAudioUnit = false;   // a plug-in being created asynchronously; guarded by mutex
    std::mutex mutex;
    std::queue<torq::MemoryBlock> pending;
    torq::AudioPluginFormatManager formatManager;
};

//==============================================================================
/** Plugs into KnownPluginList so every scan request goes to a worker process (one per scanning
    thread, so several plug-ins can be checked at once).
    A crash, a hang (past the timeout) or a failed check makes the scan report failure, and the
    list then marks that file as not working instead of the editor going down with it. Each
    failure is written to the log with its reason; nothing is asked. */
class OutOfProcessScanner final : public torq::KnownPluginList::CustomScanner
{
    class Coordinator;   // one worker process

public:
    /** By default the worker is this app itself, started with the scanner token. A plug-in that
        takes longer than timeoutMs to load and play counts as hung. */
    explicit OutOfProcessScanner (const torq::File& workerExecutable = {}, int timeoutMs = perPluginTimeoutMs);
    ~OutOfProcessScanner() override;

    bool findPluginTypesFor (torq::AudioPluginFormat&, torq::OwnedArray<torq::PluginDescription>&,
                             const torq::String& fileOrIdentifier) override;
    void scanFinished() override;

    /** Files checked so far that work, and that don't. */
    int getNumWorking() const noexcept             { return working.load(); }
    int getNumNotWorking() const noexcept          { return notWorking.load(); }

    /** How long one plug-in may take to load before it counts as hung, by default. */
    static constexpr int perPluginTimeoutMs = 60000;

    /** Reads plug-ins' facts for the plug-in catalogue (PluginCatalogue::factsOf) in a worker
        process, so one that crashes or hangs takes only the worker with it. One worker serves
        one plug-in after another and is replaced after a failure. Use from one thread. */
    class Describer
    {
    public:
        explicit Describer (const torq::File& workerExecutable = {}, int timeoutMs = perPluginTimeoutMs);
        ~Describer();

        /** The facts, or void with the reason it failed (or nothing when shouldExit stopped it). */
        torq::var describe (const torq::PluginDescription&, torq::String& reason, const std::function<bool()>& shouldExit);

    private:
        const torq::File workerExecutable;
        const int timeoutMs;
        std::unique_ptr<Coordinator> coordinator;
    };

private:
    const torq::File workerExecutable;
    const int timeoutMs;
    std::mutex coordinatorsLock;
    std::map<std::thread::id, std::unique_ptr<Coordinator>> coordinators;
    std::atomic<int> working { 0 }, notWorking { 0 };
};

//==============================================================================
/** Scans every plug-in format's default locations (the system's Audio Unit registry, the VST3
    folders) through a fresh out-of-process scanner that it gives the list, checking several
    plug-ins at once, each in its own worker. Plug-ins that fail are marked not working and
    logged, and the scan carries on. Deleting it stops the scan after the plug-ins being checked. */
class PluginScan final
{
public:
    /** With retryNotWorking, plug-ins marked not working are tried again. The worker is this
        app unless another executable is given. */
    PluginScan (torq::AudioPluginFormatManager&, torq::KnownPluginList&, bool retryNotWorking,
                const torq::File& workerExecutable = {});
    ~PluginScan();

    static constexpr int numThreads = 4;

    bool isFinished() const noexcept               { return jobsLeft.load() == 0; }
    double getProgress() const;
    int getNumWorking() const noexcept             { return scanner->getNumWorking(); }
    int getNumNotWorking() const noexcept          { return scanner->getNumNotWorking(); }
    torq::String getCurrentName() const;

private:
    class Job;

    torq::KnownPluginList& list;
    OutOfProcessScanner* scanner = nullptr;   // owned by the list
    std::vector<torq::AudioPluginFormat*> scannedFormats;
    std::vector<std::unique_ptr<torq::PluginDirectoryScanner>> formatScanners;   // one per format, in the same order
    std::atomic<int> jobsLeft { numThreads };
    mutable std::mutex nameLock;
    torq::String currentName;

    torq::ThreadPool pool { torq::ThreadPoolOptions{}.withNumberOfThreads (numThreads) };
};
