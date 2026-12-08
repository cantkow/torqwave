// Before JUCE's headers, whose torq::Point would clash with the Mac's own Point.
#if defined (__APPLE__)
 #include <CoreFoundation/CoreFoundation.h>
#elif defined (_WIN32)
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #define WIN32_LEAN_AND_MEAN
 #include <windows.h>
 #include <process.h>
#endif

#include "PluginScanner.h"
#include "ClapHost.h"
#include "PluginCatalogue.h"

#include <csignal>
#include <cstdlib>

#if ! defined (_WIN32)
 #include <unistd.h>
#endif

namespace
{
    constexpr double checkRate = 48000.0;
    constexpr int checkBlock = 512, checkBlocks = 16;

    /** A plug-in that crashes the worker ends it quietly: the coordinator sees the connection
        drop and marks the plug-in as not working. */
    void exitOnCrash (int)
    {
        std::_Exit (70);
    }

   #if defined (_WIN32)
    /** Windows reports a crash as a structured exception, not a signal, and would show its
        "stopped working" dialog for it. */
    LONG WINAPI exitOnException (EXCEPTION_POINTERS*)
    {
        std::_Exit (70);
    }
   #endif

    int thisProcessId()
    {
       #if defined (_WIN32)
        return (int) _getpid();
       #else
        return (int) getpid();
       #endif
    }

   #if TORQ_MAC

    /** Releases a Core Foundation object when it goes. */
    template <typename Ref>
    struct Owned
    {
        explicit Owned (Ref r) : ref (r) {}
        ~Owned()                          { if (ref != nullptr) CFRelease (ref); }
        Owned (const Owned&) = delete;
        Owned& operator= (const Owned&) = delete;
        Ref ref;
    };

    /** True when the bundle's executable has code for the processor this copy of Torqwave runs on
        (the app is universal: Apple silicon runs its arm64 half, an Intel Mac its x86_64 half). */
    bool hasCodeForThisMac (const torq::File& bundleFile)
    {
        const auto path = bundleFile.getFullPathName();
        const Owned<CFURLRef> url (CFURLCreateFromFileSystemRepresentation (nullptr, (const UInt8*) path.toRawUTF8(),
                                                                           (CFIndex) path.getNumBytesAsUTF8(), true));
        const Owned<CFBundleRef> bundle (url.ref != nullptr ? CFBundleCreate (nullptr, url.ref) : nullptr);

        if (bundle.ref == nullptr)
            return true;

        const Owned<CFArrayRef> archs (CFBundleCopyExecutableArchitectures (bundle.ref));

        if (archs.ref == nullptr)
            return true;

       #if TORQ_ARM
        const SInt32 wanted = kCFBundleExecutableArchitectureARM64;
       #else
        const SInt32 wanted = kCFBundleExecutableArchitectureX86_64;
       #endif

        for (CFIndex i = 0; i < CFArrayGetCount (archs.ref); ++i)
        {
            SInt32 arch = 0;

            if (CFNumberGetValue ((CFNumberRef) CFArrayGetValueAtIndex (archs.ref, i), kCFNumberSInt32Type, &arch) && arch == wanted)
                return true;
        }

        return false;
    }

    /** A Core Foundation string as a JUCE one (empty when it isn't a string). */
    torq::String toString (CFTypeRef value)
    {
        if (value == nullptr || CFGetTypeID (value) != CFStringGetTypeID())
            return {};

        char text[256] = {};
        CFStringGetCString ((CFStringRef) value, text, (CFIndex) sizeof (text), kCFStringEncodingUTF8);
        return torq::String::fromUTF8 (text);
    }

    /** The bundle a plug-in comes from: the file itself, or for an Audio Unit
        ("AudioUnit:Effects/aufx,dely,appl") the installed component that registers it. */
    torq::File bundleFor (const torq::String& formatName, const torq::String& identifier)
    {
        if (formatName != "AudioUnit")
        {
            const auto path = identifier.containsChar ('|') ? identifier.upToLastOccurrenceOf ("|", false, false) : identifier;
            return torq::File::isAbsolutePath (path) ? torq::File (path) : torq::File();
        }

        const auto codes = torq::StringArray::fromTokens (identifier.fromLastOccurrenceOf ("/", false, false), ",", {});

        if (codes.size() != 3)
            return {};

        const auto home = torq::File::getSpecialLocation (torq::File::userHomeDirectory);

        for (auto& dir : { torq::File ("/Library/Audio/Plug-Ins/Components"), home.getChildFile ("Library/Audio/Plug-Ins/Components") })
        {
            for (auto& component : dir.findChildFiles (torq::File::findDirectories, false, "*.component"))
            {
                const auto path = component.getFullPathName();
                const Owned<CFURLRef> url (CFURLCreateFromFileSystemRepresentation (nullptr, (const UInt8*) path.toRawUTF8(),
                                                                                   (CFIndex) path.getNumBytesAsUTF8(), true));
                const Owned<CFBundleRef> bundle (url.ref != nullptr ? CFBundleCreate (nullptr, url.ref) : nullptr);

                if (bundle.ref == nullptr)
                    continue;

                // Info.plist: AudioComponents, an array of { type, subtype, manufacturer, ... }.
                const auto components = (CFArrayRef) CFBundleGetValueForInfoDictionaryKey (bundle.ref, CFSTR ("AudioComponents"));

                if (components == nullptr || CFGetTypeID (components) != CFArrayGetTypeID())
                    continue;

                for (CFIndex i = 0; i < CFArrayGetCount (components); ++i)
                {
                    const auto entry = (CFDictionaryRef) CFArrayGetValueAtIndex (components, i);

                    if (CFGetTypeID (entry) != CFDictionaryGetTypeID())
                        continue;

                    // Codes are four characters, padded with spaces ("UVI ").
                    const auto matches = [&] (CFStringRef key, const torq::String& code)
                    {
                        return toString (CFDictionaryGetValue (entry, key)).paddedRight (' ', 4) == code.paddedRight (' ', 4);
                    };

                    if (matches (CFSTR ("type"), codes[0]) && matches (CFSTR ("subtype"), codes[1]) && matches (CFSTR ("manufacturer"), codes[2]))
                        return component;
                }
            }
        }

        return {};
    }
   #else
    /** True when the plug-in's code is for this processor: on Windows, an x64 DLL (a .vst3 file,
        or in a bundle folder the one under Contents/x86_64-win). A 32-bit plug-in can't load here. */
    bool hasCodeForThisMac (const torq::File& bundleFile)
    {
       #if defined (_WIN32)
        auto binary = bundleFile;

        if (bundleFile.isDirectory())
        {
            const auto contents = bundleFile.getChildFile ("Contents");
            binary = contents.getChildFile ("x86_64-win").getChildFile (bundleFile.getFileName());

            if (! binary.existsAsFile())
                return ! contents.getChildFile ("x86-win").isDirectory();
        }

        torq::FileInputStream in (binary);

        if (! in.openedOk() || in.readShort() != 0x5a4d)   // "MZ"
            return true;

        in.setPosition (0x3c);
        const auto peOffset = (torq::int64) (torq::uint32) in.readInt();
        in.setPosition (peOffset);

        if (in.readInt() != 0x00004550)                    // the PE signature
            return true;

        return (torq::uint16) in.readShort() == 0x8664;    // IMAGE_FILE_MACHINE_AMD64
       #else
        torq::ignoreUnused (bundleFile);
        return true;
       #endif
    }

    /** The plug-in file itself (Audio Units are Mac only). */
    torq::File bundleFor (const torq::String& formatName, const torq::String& identifier)
    {
        if (formatName == "AudioUnit")
            return {};

        const auto path = identifier.containsChar ('|') ? identifier.upToLastOccurrenceOf ("|", false, false) : identifier;
        return torq::File::isAbsolutePath (path) ? torq::File (path) : torq::File();
    }
   #endif

    /** Why a plug-in with no code for this machine can't load. */
    torq::String noCodeReason()
    {
       #if defined (_WIN32)
        return "it has no 64-bit code (it is built only for 32-bit Windows)";
       #elif TORQ_ARM
        return "it has no code for Apple silicon (it is built only for Intel Macs)";
       #else
        return "it has no code for Intel Macs (it is built only for Apple silicon)";
       #endif
    }
}

//==============================================================================
ScannerWorker::ScannerWorker()
{
    torq::addDefaultFormatsToManager (formatManager);
    formatManager.addFormat (ClapHost::createFormat());
}

bool ScannerWorker::initialiseFromCommandLine (const torq::String& commandLine, const torq::String& uid)
{
    if (! ChildProcessWorker::initialiseFromCommandLine (commandLine, uid))
        return false;

   #if TORQ_MAC
    torq::Process::setDockIconVisible (false);
   #endif

   #if defined (_WIN32)
    SetErrorMode (SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    SetUnhandledExceptionFilter (exitOnException);

    for (auto sig : { SIGSEGV, SIGILL, SIGFPE, SIGABRT })
        std::signal (sig, exitOnCrash);
   #else
    for (auto sig : { SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT, SIGTRAP })
        std::signal (sig, exitOnCrash);
   #endif

    return true;
}

torq::String ScannerWorker::check (torq::AudioPluginFormat& format, const torq::PluginDescription& description)
{
    torq::String error;
    auto instance = format.createInstanceFromDescription (description, checkRate, checkBlock, error);

    if (instance == nullptr)
        return error.isNotEmpty() ? error : torq::String ("it could not be created");

    return check (*instance);
}

torq::String ScannerWorker::check (torq::AudioPluginInstance& instance)
{
    instance.enableAllBuses();
    const auto inputs = instance.getTotalNumInputChannels();
    const auto outputs = instance.getTotalNumOutputChannels();
    instance.prepareToPlay (checkRate, checkBlock);

    torq::AudioBuffer<float> buffer (torq::jmax (1, inputs, outputs), checkBlock);
    torq::MidiBuffer midi;
    torq::Random random (1);

    for (int block = 0; block < checkBlocks; ++block)
    {
        buffer.clear();

        for (int ch = 0; ch < inputs; ++ch)
            for (int i = 0; i < checkBlock; ++i)
                buffer.setSample (ch, i, (random.nextFloat() - 0.5f) * 0.2f);

        midi.clear();

        if (block == 0)
            midi.addEvent (torq::MidiMessage::noteOn (1, 60, 0.8f), 0);
        else if (block == checkBlocks / 2)
            midi.addEvent (torq::MidiMessage::noteOff (1, 60), 0);

        instance.processBlock (buffer, midi);

        for (int ch = 0; ch < outputs; ++ch)
            for (int i = 0; i < checkBlock; ++i)
                if (! std::isfinite (buffer.getSample (ch, i)))
                    return "it played invalid samples (not a number, or infinite)";
    }

    torq::MemoryBlock state;
    instance.getStateInformation (state);

    if (! state.isEmpty())
        instance.setStateInformation (state.getData(), (int) state.getSize());

    instance.releaseResources();
    return {};
}

void ScannerWorker::handleMessageFromCoordinator (const torq::MemoryBlock& message)
{
    if (message.isEmpty())
        return;

    // Requests arrive on the IPC thread and are handled from the message thread.
    {
        const std::lock_guard<std::mutex> lock (mutex);
        pending.push (message);
    }

    triggerAsyncUpdate();
}

void ScannerWorker::handleConnectionMade()
{
    // Sent before any request is answered: the coordinator ends this process by its id.
    torq::XmlElement hello ("WORKER");
    hello.setAttribute ("pid", thisProcessId());
    reply (hello);
}

void ScannerWorker::handleConnectionLost()
{
    // The coordinator closed the pipe: it is done, or it gave up on a plug-in that hung. This
    // runs on the connection's thread, so it ends the worker even when a plug-in holds the
    // message thread, rather than leaving it running on its own.
    std::_Exit (0);
}

void ScannerWorker::handleAsyncUpdate()
{
    for (;;)
    {
        torq::MemoryBlock request;

        {
            const std::lock_guard<std::mutex> lock (mutex);

            if (pending.empty() || waitingForAudioUnit)
                return;

            request = std::move (pending.front());
            pending.pop();
        }

        torq::MemoryInputStream in (request, false);
        const auto formatName = in.readString();
        const auto identifier = in.readString();

        // A third part, a plug-in's description, asks for its facts instead of a scan.
        const auto wanted = in.isExhausted() ? nullptr : torq::parseXML (in.readString());
        bool handled = false;

        for (auto* format : formatManager.getFormats())
        {
            if (format->getName() != formatName)
                continue;

            handled = true;
            torq::PluginDescription description;

            if (wanted != nullptr && description.loadFromXml (*wanted))
                describe (*format, description);
            else if (formatName == "AudioUnit")
                scanAudioUnit (*format, identifier);
            else
                reply (scan (*format, identifier));
        }

        if (! handled)
        {
            torq::XmlElement xml (wanted != nullptr ? "FACTS" : "LIST");
            xml.setAttribute ("reason", "this build can't open " + formatName + " plug-ins");
            reply (xml);
        }
    }
}

void ScannerWorker::reply (const torq::XmlElement& xml)
{
    const auto text = xml.toString();
    sendMessageToCoordinator ({ text.toRawUTF8(), text.getNumBytesAsUTF8() });
}

torq::String ScannerWorker::missingCodeReason (const torq::String& formatName, const torq::String& identifier)
{
    if (const auto bundle = bundleFor (formatName, identifier); bundle.exists() && ! hasCodeForThisMac (bundle))
        return noCodeReason();

    return {};
}

torq::XmlElement ScannerWorker::scan (torq::AudioPluginFormat& format, const torq::String& identifier)
{
    torq::XmlElement xml ("LIST");
    torq::OwnedArray<torq::PluginDescription> found;
    format.findAllTypesForFile (found, identifier);

    if (found.isEmpty())
        if (const auto reason = missingCodeReason (format.getName(), identifier); reason.isNotEmpty())
            xml.setAttribute ("reason", reason);

    for (auto* description : found)
    {
        if (const auto problem = check (format, *description); problem.isNotEmpty())
        {
            auto* failed = xml.createNewChildElement ("NOTWORKING");
            failed->setAttribute ("name", description->name);
            failed->setAttribute ("reason", problem);
        }
        else
        {
            xml.addChildElement (description->createXml().release());
        }
    }

    return xml;
}

void ScannerWorker::scanAudioUnit (torq::AudioPluginFormat& format, const torq::String& identifier)
{
    // Many Audio Units can only be created while the message thread is free, so each one is
    // created the way a host does it, asynchronously, and checked when it arrives. One
    // identifier is one component, so one type. Requests wait until it is done.
    {
        const std::lock_guard<std::mutex> lock (mutex);
        waitingForAudioUnit = true;
    }

    torq::PluginDescription wanted;
    wanted.fileOrIdentifier = identifier;
    wanted.pluginFormatName = format.getName();

    format.createPluginInstanceAsync (wanted, checkRate, checkBlock,
                                      [this, identifier, formatName = format.getName()] (std::unique_ptr<torq::AudioPluginInstance> instance,
                                                                                        const torq::String& error)
    {
        torq::XmlElement xml ("LIST");

        if (instance == nullptr)
        {
            const auto missing = missingCodeReason (formatName, identifier);
            xml.setAttribute ("reason", missing.isNotEmpty() ? missing : error.isNotEmpty() ? error : torq::String ("it could not be created"));
        }
        else
        {
            const auto description = instance->getPluginDescription();

            if (const auto problem = check (*instance); problem.isNotEmpty())
            {
                auto* failed = xml.createNewChildElement ("NOTWORKING");
                failed->setAttribute ("name", description.name);
                failed->setAttribute ("reason", problem);
            }
            else
            {
                xml.addChildElement (description.createXml().release());
            }
        }

        instance = nullptr;
        reply (xml);

        {
            const std::lock_guard<std::mutex> lock (mutex);
            waitingForAudioUnit = false;
        }

        triggerAsyncUpdate();
    });
}

void ScannerWorker::describe (torq::AudioPluginFormat& format, const torq::PluginDescription& description)
{
    // Created the way a host does it, asynchronously, as Audio Units need; requests wait.
    {
        const std::lock_guard<std::mutex> lock (mutex);
        waitingForAudioUnit = true;
    }

    format.createPluginInstanceAsync (description, checkRate, checkBlock,
                                      [this, formatName = format.getName(), identifier = description.fileOrIdentifier]
                                      (std::unique_ptr<torq::AudioPluginInstance> instance, const torq::String& error)
    {
        torq::XmlElement xml ("FACTS");

        if (instance == nullptr)
        {
            const auto missing = missingCodeReason (formatName, identifier);
            xml.setAttribute ("reason", missing.isNotEmpty() ? missing : error.isNotEmpty() ? error : torq::String ("it could not be created"));
        }
        else
        {
            xml.addTextElement (torq::JSON::toString (PluginCatalogue::factsOf (*instance), true));
        }

        instance = nullptr;
        reply (xml);

        {
            const std::lock_guard<std::mutex> lock (mutex);
            waitingForAudioUnit = false;
        }

        triggerAsyncUpdate();
    });
}

//==============================================================================
class OutOfProcessScanner::Coordinator final : private torq::ChildProcessCoordinator
{
public:
    explicit Coordinator (const torq::File& executable)
    {
       #if TORQ_IOS
        torq::ignoreUnused (executable);
        torq::addDefaultFormatsToManager (iosFormats);
        launched = true;
       #else
        launched = launchWorkerProcess (executable, scannerProcessUID, 0, 0);
       #endif
    }

    ~Coordinator() override
    {
       #if ! TORQ_IOS
        // A plug-in that hangs holds the worker's message thread, where JUCE's quit message
        // would arrive, so the worker is ended directly. It is still this process's unreaped
        // child here, so the id can't belong to anything else. (On Windows, JUCE's handle to the
        // child keeps its id from being reused.)
        if (const auto pid = workerPid.load(); pid > 0)
        {
           #if defined (_WIN32)
            if (const auto process = OpenProcess (PROCESS_TERMINATE, FALSE, (DWORD) pid))
            {
                TerminateProcess (process, 1);
                CloseHandle (process);
            }
           #else
            ::kill (pid, SIGKILL);
           #endif
        }

        killWorkerProcess();
       #endif
    }

    enum class Result { ok, failed, cancelled };

    /** On failure, reason says why; problems lists types found but not working. */
    Result scan (const torq::String& formatName, const torq::String& identifier, int timeout,
                 torq::OwnedArray<torq::PluginDescription>& results, torq::StringArray& problems,
                 torq::String& reason, const std::function<bool()>& shouldExit)
    {
       #if TORQ_IOS
        torq::ignoreUnused (timeout, problems);
        if (shouldExit && shouldExit())
            return Result::cancelled;

        for (auto* format : iosFormats.getFormats())
        {
            if (format->getName() != formatName)
                continue;
            format->findAllTypesForFile (results, identifier);
            if (! results.isEmpty())
                return Result::ok;
            reason = "no AUv3 plug-in was found for " + identifier;
            return Result::failed;
        }
        reason = "this build can't open " + formatName + " plug-ins";
        return Result::failed;
       #else
        if (! launched)
        {
            reason = "the scanner process did not start";
            return Result::failed;
        }

        if (const auto sent = ask ({ formatName, identifier }, timeout, reason, shouldExit, "load and run", "while loading or playing"); sent != Result::ok)
            return sent;

        std::unique_lock<std::mutex> lock (mutex);

        if (reply != nullptr)
        {
            for (auto* item : reply->getChildIterator())
            {
                if (item->hasTagName ("NOTWORKING"))
                {
                    problems.add (item->getStringAttribute ("name") + ": " + item->getStringAttribute ("reason"));
                    continue;
                }

                auto description = std::make_unique<torq::PluginDescription>();

                if (description->loadFromXml (*item))
                    results.add (description.release());
            }
        }

        if (results.isEmpty())
        {
            reason = ! problems.isEmpty() ? problems.joinIntoString ("; ")
                   : reply != nullptr && reply->hasAttribute ("reason") ? reply->getStringAttribute ("reason")
                   : torq::String ("no plug-in was found in it");
            return Result::failed;
        }

        return Result::ok;
       #endif
    }

    /** A plug-in's facts, read by the worker; void with the reason on failure. */
    Result describe (const torq::PluginDescription& d, int timeout, torq::var& facts, torq::String& reason, const std::function<bool()>& shouldExit)
    {
       #if TORQ_IOS
        for (auto* format : iosFormats.getFormats())
        {
            if (format->getName() != d.pluginFormatName)
                continue;

            auto doneMutex = std::make_shared<std::mutex>();
            auto doneCv = std::make_shared<std::condition_variable>();
            auto finished = std::make_shared<bool> (false);
            auto outFacts = std::make_shared<torq::var>();
            auto outErr = std::make_shared<torq::String>();

            format->createPluginInstanceAsync (d, checkRate, checkBlock,
                [doneMutex, doneCv, finished, outFacts, outErr] (std::unique_ptr<torq::AudioPluginInstance> inst, const torq::String& err)
                {
                    if (inst != nullptr)
                        *outFacts = PluginCatalogue::factsOf (*inst);
                    else
                        *outErr = err.isNotEmpty() ? err : torq::String ("it could not be created");
                    inst = nullptr;
                    {
                        std::lock_guard<std::mutex> lk (*doneMutex);
                        *finished = true;
                    }
                    doneCv->notify_all();
                });

            const auto deadline = torq::Time::getMillisecondCounter() + (torq::uint32) timeout;
            std::unique_lock<std::mutex> lk (*doneMutex);
            while (! *finished)
            {
                if (shouldExit && shouldExit())
                    return Result::cancelled;
                if (torq::Time::getMillisecondCounter() > deadline)
                {
                    reason = "it took too long to open";
                    return Result::failed;
                }
                doneCv->wait_for (lk, std::chrono::milliseconds (50));
            }
            if (! outFacts->isObject())
            {
                reason = outErr->isNotEmpty() ? *outErr : torq::String ("its facts couldn't be read");
                return Result::failed;
            }
            facts = *outFacts;
            return Result::ok;
        }
        reason = "this build can't open " + d.pluginFormatName + " plug-ins";
        return Result::failed;
       #else
        if (! launched)
        {
            reason = "the scanner process did not start";
            return Result::failed;
        }

        if (const auto sent = ask ({ d.pluginFormatName, d.fileOrIdentifier, d.createXml()->toString() }, timeout, reason, shouldExit, "open", "while opening");
            sent != Result::ok)
            return sent;

        std::unique_lock<std::mutex> lock (mutex);

        if (reply == nullptr || ! reply->hasTagName ("FACTS"))
        {
            reason = "the scanner process answered something else";
            return Result::failed;
        }

        if (reply->hasAttribute ("reason"))
        {
            reason = reply->getStringAttribute ("reason");
            return Result::failed;
        }

        facts = torq::JSON::parse (reply->getAllSubText());

        if (! facts.isObject())
        {
            reason = "its facts couldn't be read";
            return Result::failed;
        }

        return Result::ok;
       #endif
    }

private:
    /** Sends a request and waits for its reply, the worker's end or the timeout. */
    Result ask (const torq::StringArray& parts, int timeout, torq::String& reason, const std::function<bool()>& shouldExit,
                const torq::String& doing, const torq::String& whileDoing)
    {
        {
            const std::lock_guard<std::mutex> lock (mutex);
            reply.reset();
            gotReply = false;
        }

        torq::MemoryBlock request;
        {
            torq::MemoryOutputStream out (request, false);

            for (auto& part : parts)
                out.writeString (part);
        }

        if (! sendMessageToWorker (request))
        {
            reason = "the scanner process did not respond";
            return Result::failed;
        }

        const auto deadline = torq::Time::getMillisecondCounter() + (torq::uint32) timeout;
        std::unique_lock<std::mutex> lock (mutex);

        while (! gotReply && ! connectionLost)
        {
            if (shouldExit())
                return Result::cancelled;

            if (torq::Time::getMillisecondCounter() > deadline)
            {
                reason = "it took longer than " + (timeout % 1000 == 0 ? torq::String (timeout / 1000) : torq::String (timeout / 1000.0, 1))
                         + " s to " + doing;
                return Result::failed;
            }

            condition.wait_for (lock, std::chrono::milliseconds (50));
        }

        if (! gotReply)
        {
            reason = "it crashed " + whileDoing;
            return Result::failed;
        }

        return Result::ok;
    }

    void handleMessageFromWorker (const torq::MemoryBlock& message) override
    {
        auto xml = torq::parseXML (message.toString());

        if (xml != nullptr && xml->hasTagName ("WORKER"))
        {
            workerPid = xml->getIntAttribute ("pid");
            return;
        }

        const std::lock_guard<std::mutex> lock (mutex);
        reply = std::move (xml);
        gotReply = true;
        condition.notify_all();
    }

    void handleConnectionLost() override
    {
        const std::lock_guard<std::mutex> lock (mutex);
        connectionLost = true;
        condition.notify_all();
    }

   #if TORQ_IOS
    torq::AudioPluginFormatManager iosFormats;
   #endif
    bool launched = false;
    std::atomic<int> workerPid { 0 };
    std::mutex mutex;
    std::condition_variable condition;
    std::unique_ptr<torq::XmlElement> reply;
    bool gotReply = false;
    bool connectionLost = false;
};

//==============================================================================
OutOfProcessScanner::OutOfProcessScanner (const torq::File& executable, int timeout)
    : workerExecutable (executable == torq::File() ? torq::File::getSpecialLocation (torq::File::currentExecutableFile) : executable),
      timeoutMs (timeout)
{
}

OutOfProcessScanner::~OutOfProcessScanner() = default;

bool OutOfProcessScanner::findPluginTypesFor (torq::AudioPluginFormat& format,
                                              torq::OwnedArray<torq::PluginDescription>& result,
                                              const torq::String& fileOrIdentifier)
{
    Coordinator* coordinator = nullptr;

    {
        const std::lock_guard<std::mutex> lock (coordinatorsLock);
        auto& mine = coordinators[std::this_thread::get_id()];

        if (mine == nullptr)
            mine = std::make_unique<Coordinator> (workerExecutable);

        coordinator = mine.get();
    }

    torq::StringArray problems;
    torq::String reason;
    const auto outcome = coordinator->scan (format.getName(), fileOrIdentifier, timeoutMs, result, problems, reason,
                                            [this] { return shouldExit(); });

    if (outcome != Coordinator::Result::ok)
    {
        // The worker may have crashed, hung, or still be busy with this plug-in; start a fresh
        // one for the next file, so a late reply can't be taken for the next one's.
        {
            const std::lock_guard<std::mutex> lock (coordinatorsLock);
            coordinators.erase (std::this_thread::get_id());
        }

        if (outcome == Coordinator::Result::cancelled)
            return true;

        torq::Logger::writeToLog ("Plug-in not working (" + format.getName() + "): " + fileOrIdentifier + ": " + reason);
        ++notWorking;
        return false;
    }

    ++working;

    for (auto& problem : problems)
        torq::Logger::writeToLog ("Plug-in type not working (" + format.getName() + "): " + fileOrIdentifier + ": " + problem);

    return true;
}

void OutOfProcessScanner::scanFinished()
{
    const std::lock_guard<std::mutex> lock (coordinatorsLock);
    coordinators.clear();
}

//==============================================================================
OutOfProcessScanner::Describer::Describer (const torq::File& executable, int timeout)
    : workerExecutable (executable == torq::File() ? torq::File::getSpecialLocation (torq::File::currentExecutableFile) : executable),
      timeoutMs (timeout)
{
}

OutOfProcessScanner::Describer::~Describer() = default;

torq::var OutOfProcessScanner::Describer::describe (const torq::PluginDescription& d, torq::String& reason, const std::function<bool()>& shouldExit)
{
    if (coordinator == nullptr)
        coordinator = std::make_unique<Coordinator> (workerExecutable);

    torq::var facts;
    const auto outcome = coordinator->describe (d, timeoutMs, facts, reason, shouldExit);

    // After a crash, a hang or a cancel, a fresh worker for the next one, so a late reply can't
    // be taken for the next plug-in's.
    if (outcome != Coordinator::Result::ok)
    {
        coordinator = nullptr;
        return {};
    }

    return facts;
}

//==============================================================================
class PluginScan::Job final : public torq::ThreadPoolJob
{
public:
    explicit Job (PluginScan& s) : ThreadPoolJob ("Plug-in scan"), scan (s) {}

    JobStatus runJob() override
    {
        // Every job works through each format's list in turn; the scanner hands each file to
        // only one of them.
        for (size_t f = 0; f < scan.formatScanners.size(); ++f)
        {
            auto& format = *scan.scannedFormats[f];
            auto& formatScanner = scan.formatScanners[f];
            torq::String name;

            while (! shouldExit())
            {
                {
                    const std::lock_guard<std::mutex> lock (scan.nameLock);
                    scan.currentName = format.getName() + ": "
                                       + format.getNameOfPluginFromIdentifier (formatScanner->getNextPluginFileThatWillBeScanned());
                }

                if (! formatScanner->scanNextFile (true, name))
                    break;
            }
        }

        --scan.jobsLeft;
        return jobHasFinished;
    }

private:
    PluginScan& scan;
};

PluginScan::PluginScan (torq::AudioPluginFormatManager& formats, torq::KnownPluginList& l, bool retryNotWorking,
                        const torq::File& workerExecutable)
    : list (l)
{
    auto custom = std::make_unique<OutOfProcessScanner> (workerExecutable);
    scanner = custom.get();
    list.setCustomScanner (std::move (custom));

    if (retryNotWorking)
        list.clearBlacklistedFiles();

    // No dead man's pedal: plug-ins are only ever loaded in the workers during a scan.
    for (auto* format : formats.getFormats())
    {
        // The built-in effects have nothing to scan; they are added to the list directly.
        if (! format->canScanForPlugins())
            continue;

        scannedFormats.push_back (format);
        formatScanners.push_back (std::make_unique<torq::PluginDirectoryScanner> (list, *format, format->getDefaultLocationsToSearch(),
                                                                                 true, torq::File(), true));
    }

    for (int i = 0; i < numThreads; ++i)
        pool.addJob (new Job (*this), true);
}

PluginScan::~PluginScan()
{
    // Each worker gives up on the plug-in it is waiting for as soon as its job is told to stop.
    pool.removeAllJobs (true, OutOfProcessScanner::perPluginTimeoutMs + 5000);
    scanner->scanFinished();
}

double PluginScan::getProgress() const
{
    if (formatScanners.empty() || isFinished())
        return 1.0;

    double total = 0.0;

    for (auto& s : formatScanners)
        total += torq::jlimit (0.0, 1.0, (double) s->getProgress());

    return total / (double) formatScanners.size();
}

torq::String PluginScan::getCurrentName() const
{
    const std::lock_guard<std::mutex> lock (nameLock);
    return currentName;
}
