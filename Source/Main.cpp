// Before JUCE's headers: letting the copy already running come to the front.
#if defined (_WIN32)
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #define WIN32_LEAN_AND_MEAN
 #include <windows.h>
#endif

#include <torq/TorqHeader.h>
#include "MainComponent.h"
#include "PluginScanner.h"
#include "AudioFileIO.h"
#include "Theme.h"

class TorqwaveApplication final : public torq::TorqApplication
{
public:
    const torq::String getApplicationName() override       { return TORQ_APPLICATION_NAME_STRING; }
    const torq::String getApplicationVersion() override    { return TORQ_APPLICATION_VERSION_STRING; }

    // The plug-in scanner runs as a second copy of this executable. On Windows this answers that other
    // second copies should hand their files to the running one, but TorqCore does not consult it yet
    // (no single-instance lock or forwarding exists), so on Windows and Linux a second launch starts a
    // second full instance. macOS sends files to the running app itself through LaunchServices.
    bool moreThanOneInstanceAllowed() override
    {
       #if TORQ_WINDOWS
        if (getCommandLineParameters().contains (scannerProcessUID))
            return true;

        AllowSetForegroundWindow (ASFW_ANY);   // so the running copy can come to the front
        return false;
       #else
        return true;
       #endif
    }

    void initialise (const torq::String& commandLine) override
    {
       #if ! TORQ_IOS
        auto worker = std::make_unique<ScannerWorker>();

        if (worker->initialiseFromCommandLine (commandLine, scannerProcessUID))
        {
            scannerWorker = std::move (worker);
            return;
        }
       #endif

        // ~/Library/Logs/Torqwave/Torqwave.log on macOS, %APPDATA%/Torqwave/Torqwave.log on Windows
        logger.reset (torq::FileLogger::createDefaultAppLogger ("Torqwave", "Torqwave.log",
                                                               getApplicationName() + " " + getApplicationVersion()));
        torq::Logger::setCurrentLogger (logger.get());

        // A crash writes where it happened to the log, under the lines that led up to it, so a
        // report can carry both.
        torq::SystemStats::setApplicationCrashHandler ([] (void*)
        {
            torq::Logger::writeToLog ("Crashed. The stack:\n" + torq::SystemStats::getStackBacktrace());
        });

        torq::LookAndFeel::setDefaultLookAndFeel (&theme);

        mainWindow = std::make_unique<MainWindow> (getApplicationName());
       #if TORQ_IOS
        if (commandLine.contains ("--ios-qa-suite") || commandLine.contains ("--ios-session-qa"))
        {
            torq::StringArray args;
            args.addTokens (commandLine, true);
            for (int i = 0; i + 1 < args.size(); ++i)
            {
                if (args[i].unquoted() == "--ios-qa-suite")
                {
                    mainWindow->getMainComponent().runIosQaSuite (torq::File (args[i + 1].unquoted()));
                    return;
                }
                if (args[i].unquoted() == "--ios-session-qa")
                {
                    mainWindow->getMainComponent().runIosSessionQa (torq::File (args[i + 1].unquoted()));
                    return;
                }
            }
        }
       #endif
        anotherInstanceStarted (commandLine);
    }

    void shutdown() override
    {
        mainWindow = nullptr;
        torq::LookAndFeel::setDefaultLookAndFeel (nullptr);
        torq::Logger::setCurrentLogger (nullptr);
        scannerWorker = nullptr;
    }

    void systemRequestedQuit() override
    {
        if (mainWindow != nullptr)
            mainWindow->getMainComponent().confirmQuit ([] { quit(); });
        else
            quit();
    }
    // Files opened from Finder or the Dock arrive here on macOS, as do any named on the command line
    // (on Windows, files opened from Explorer).
    // Each opens beside the files already open, the last one showing.
    void anotherInstanceStarted (const torq::String& commandLine) override
    {
        if (mainWindow == nullptr)
            return;

        mainWindow->getMainComponent().openDocuments (AudioFileIO::filesIn (commandLine));

       #if TORQ_WINDOWS
        // Started again from Explorer or the Start menu: this window comes forward, restored if minimised
        // (not at start-up, when it shows once loading is done).
        if (mainWindow->isVisible())
        {
            if (mainWindow->isMinimised())
                mainWindow->setMinimised (false);

            mainWindow->toFront (true);
        }
       #endif
    }

private:
    class MainWindow final : public torq::DocumentWindow
    {
    public:
        explicit MainWindow (const torq::String& name)
            : DocumentWindow (name, Theme::base, DocumentWindow::allButtons)
        {
            setUsingNativeTitleBar (true);
            auto* content = new MainComponent();
            content->onTitleChanged = [this] (const torq::String& title) { setName (title); };
            setContentOwned (content, true);
           #if ! TORQ_MAC
            setMenuBar (content);   // the Mac's menus are at the top of the screen
           #endif
            setResizable (true, true);
           #if TORQ_IOS
            setResizeLimits (320, 320, 10000, 10000);
            if (const auto* disp = torq::Desktop::getInstance().getDisplays().getPrimaryDisplay())
                setBounds (disp->userArea);
            else
                setSize (1366, 1024);
           #else
            setResizeLimits (800, 480, 10000, 10000);
            centreWithSize (getWidth(), getHeight());
            content->rememberPlace (*this, "Main");
           #endif

            // The window shows once loading is done; until then the loading screen stands where it will be.
            content->showLoadingScreen (getBounds(), [this]
            {
                setVisible (true);
                toFront (true);
            });
        }

        MainComponent& getMainComponent()   { return *static_cast<MainComponent*> (getContentComponent()); }

        void closeButtonPressed() override
        {
            torq::TorqApplication::getInstance()->systemRequestedQuit();
        }
    };

    std::unique_ptr<torq::FileLogger> logger;
    Theme::LookAndFeel theme;   // before the window, so it outlives it
    std::unique_ptr<MainWindow> mainWindow;
    std::unique_ptr<ScannerWorker> scannerWorker;
};

START_TORQ_APPLICATION (TorqwaveApplication)
