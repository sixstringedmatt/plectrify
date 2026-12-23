#include <JuceHeader.h>
#include <PlectrifyAssets.h>
#include "AppPaths.h"
#include "AppReset.h"
#include "CrashReporter.h"
#include "MainComponent.h"
#include "PluginScanWorker.h"
#include "WindowLookAndFeel.h"
#include "WindowPlacement.h"

/**
    Standalone entry point for the Plectrify guitar-rig host. Creates a single
    resizable window containing the whole app — or, launched by a running
    Plectrify with the scan worker's command line, no window at all: that
    process loads plugins on the app's behalf for as long as the app keeps it
    connected (PluginScanWorker.h), and quits when it lets go.
*/
class PlectrifyApplication : public juce::JUCEApplication
{
public:
    PlectrifyApplication() = default;

    const juce::String getApplicationName() override    { return "Plectrify"; }
    const juce::String getApplicationVersion() override { return JUCE_APPLICATION_VERSION_STRING; }
    // One instance, except for two kinds of process that are not the app:
    // the one a reset relaunches — it starts while the instance that
    // scheduled the reset is still quitting, and the stock check would hand
    // it that instance's window and exit, so it waits for the other to be
    // gone instead (waitForResettingInstance()) — and a plugin-scan worker,
    // which exists precisely because the app is running.
    // The same holds for the relaunch after a Linux update (UpdateInstaller.h).
    bool moreThanOneInstanceAllowed() override          { return isRelaunchAfterReset() || isRelaunchAfterUpdate() || isScanWorker(); }

    void initialise (const juce::String& commandLine) override
    {
        if (isScanWorker())
        {
            startScanWorker (commandLine);
            return;
        }

        // Log and crash handler first, so anything startup does wrong is on
        // record. One rotating file: a crashing launch loop must not fill the
        // user's disk with logs.
        logger.reset (juce::FileLogger::createDefaultAppLogger (
            "Plectrify", "plectrify.log",
            "Plectrify " + getApplicationVersion() + " starting"));
        juce::Logger::setCurrentLogger (logger.get());
        plectrify::installCrashHandler();

        // The old version is still up after half a minute: it did not quit
        // after its update after all, so there is nothing to take over from.
        if (isRelaunchAfterUpdate() && ! waitForResettingInstance())
        {
            juce::Logger::writeToLog ("Update: the previous instance did not quit; not starting a second one");
            quit();
            return;
        }

        if (isRelaunchAfterReset() && ! waitForResettingInstance())
        {
            // The old instance is still up after half a minute (or the lock
            // could not be taken at all). Clearing the data under a running
            // app is exactly what the reset is scheduled to avoid — and so is
            // leaving the marker armed: the user, seeing nothing happen, keeps
            // playing in that instance and saves work the snapshot predates,
            // which the next ordinary launch would then wipe. So the reset is
            // called off, not deferred; the snapshot stays where the Reset
            // card can find it and the user asks again.
            juce::Logger::writeToLog ("Reset: the previous instance did not quit; the reset is cancelled");
            plectrify::reset::cancel (plectrify::appDataDir());
            quit();
            return;
        }

        // Before anything reads the data root — the device setup, the plugin
        // cache, the page's settings — so this launch starts as a fresh
        // installation would (AppReset.h). A no-op on every launch that follows
        // no reset.
        const auto reset = plectrify::reset::performIfScheduled (plectrify::appDataDir(), 20, 250);
        if (reset.ran)
            juce::Logger::writeToLog (reset.leftBehind.isEmpty()
                                          ? juce::String ("Reset: data root cleared")
                                          : "Reset: could not remove " + reset.leftBehind.joinIntoString (", "));

        // What it could not remove is the page's to show, not just the log's:
        // the TONE3000 profile is the likeliest leftover, and an app that
        // looks fresh while their site still knows the account is a reset that
        // lied. The window hands it to the shell, which reports it when the
        // page asks for its backup state.
        mainWindow = std::make_unique<MainWindow> (getApplicationName(), reset.leftBehind);
    }

    void shutdown() override
    {
        mainWindow = nullptr;
        scanWorker = nullptr;

        juce::Logger::writeToLog (isScanWorker() ? "Plectrify scan worker exiting"
                                                 : "Plectrify shut down cleanly");
        juce::Logger::setCurrentLogger (nullptr);
        logger = nullptr;
    }

    void systemRequestedQuit() override
    {
        quit();
    }

    // Top-level document window that owns the MainComponent.
    class MainWindow : public juce::DocumentWindow
    {
    public:
        MainWindow (juce::String name, const juce::StringArray& resetLeftBehind)
            : juce::DocumentWindow (name,
                                    juce::Colour (0xff020305),
                                    juce::DocumentWindow::allButtons)
        {
            // macOS draws its own window: title bar, traffic lights, rounded
            // corners, the system shadow, Spaces, tabbing and real full screen.
            // A borderless window forfeits all of it — AppKit will not even
            // full-screen one, which left the maximise control dead — so the
            // custom chrome is Windows-only. WindowLookAndFeel is still set on
            // both, but on macOS only its frame colour is ever consulted; the
            // title bar it can draw is never asked for.
            //
            // Linux takes the native decoration too: the window manager's
            // frame is what tiling, snapping, workspaces and Wayland's
            // server-side decorations all hang off, and a borderless X11
            // window opts out of every one of them.
           #if (JUCE_MAC || JUCE_LINUX) && ! defined (PLECTRIFY_OWN_CHROME)
            setUsingNativeTitleBar (true);
           #else
            setUsingNativeTitleBar (false);
           #endif

            // Paint the chrome in the page's theme from the first frame, rather
            // than in a fixed one until the page has loaded and pushed its own.
            windowLookAndFeel.setTheme (WindowLookAndFeel::Theme::fromSettingsFile (
                plectrify::appDataDir().getChildFile ("settings.json")));
            setBackgroundColour (windowLookAndFeel.getWindowBackgroundColour());
            setLookAndFeel (&windowLookAndFeel);

            // Both no-op under a native title bar.
            setTitleBarHeight (titleBarPixels);
            setTitleBarTextCentred (false);

            const auto appIcon = juce::ImageCache::getFromMemory (
                PlectrifyAssets::PlectrifyIconSmall_png,
                PlectrifyAssets::PlectrifyIconSmall_pngSize);
            if (appIcon.isValid())
                setIcon (appIcon);

            auto* content = new MainComponent();
            content->reportResetLeftovers (resetLeftBehind);
            content->isWindowFullscreen = [this] { return fullscreen; };
            content->onSetFullscreen = [this] (bool on)
            {
                setFullscreen (on);
                savePlacement();   // now, not at exit: a pedalboard gets its power pulled
            };
            content->onWindowThemeChanged = [this] (const WindowLookAndFeel::Theme& theme) { setChromeTheme (theme); };
            setContentOwned (content, true);

            setResizable (true, false);
            setResizeLimits (760, 480, 32768, 32768);
            restorePlacement();
        }

        ~MainWindow() override
        {
            // First, while the peer still exists: on Linux whether the window
            // is maximised is a question for the window manager. Every way out
            // of the app passes through here — the close button, a system quit
            // and the reset relaunch alike.
            savePlacement();
            setLookAndFeel (nullptr);
        }

        void moved() override
        {
            juce::DocumentWindow::moved();
            trackRestoredBounds();
        }

        void resized() override
        {
            juce::DocumentWindow::resized();
            trackRestoredBounds();
        }

        // The whole display, no title bar and no border. Not JUCE's kiosk mode
        // where the chrome is our own (Windows): JUCE leaves kiosk mode the
        // moment another window is activated, and a plugin's editor is one.
        juce::BorderSize<int> getBorderThickness() const override
        {
            return fullscreen ? juce::BorderSize<int>() : juce::DocumentWindow::getBorderThickness();
        }

        void setFullscreen (bool on)
        {
            if (on == fullscreen)
                return;

            if (isUsingNativeTitleBar())
            {
                fullscreen = on;
                juce::Desktop::getInstance().setKioskModeComponent (on ? this : nullptr, false);
                return;
            }

            if (on)
            {
                wasMaximised = plectrify::WindowPlacement::isMaximised (*this);
                if (wasMaximised)
                    setFullScreen (false);   // JUCE's name for maximised

                const auto* display = juce::Desktop::getInstance().getDisplays().getDisplayForRect (getScreenBounds());
                if (display == nullptr)
                    return;
                fullscreen = true;
                showTitleBar (false);
                setBounds (display->totalArea);
                toFront (true);
            }
            else
            {
                // Kept aside: bringing the title bar back lays the window out,
                // which would record the full-screen size as the one to return to.
                const auto target = restoredBounds;
                fullscreen = false;
                showTitleBar (true);
                setBounds (target);
                if (wasMaximised)
                    setFullScreen (true);
            }
        }

        void closeButtonPressed() override
        {
            juce::JUCEApplication::getInstance()->systemRequestedQuit();
        }

        void activeWindowStatusChanged() override
        {
            juce::DocumentWindow::activeWindowStatusChanged();

            // DocumentWindow disables custom title-bar buttons when JUCE
            // considers the window inactive. WebView2 owns a native child
            // window and may briefly move focus there after startup, which
            // made all three controls look muted and suppressed their hover
            // feedback. Keep standard window controls available; the custom
            // title-bar palette is intentionally independent of child focus.
            // No-ops on macOS, where the buttons are AppKit's and absent here.
            if (auto* button = getMinimiseButton())
                button->setEnabled (true);

            if (auto* button = getMaximiseButton())
                button->setEnabled (true);

            if (auto* button = getCloseButton())
                button->setEnabled (true);
        }

    private:
        static juce::File placementFile()
        {
            return plectrify::appDataDir().getChildFile ("window.json");
        }

        /** Opens the window where it was left (WindowPlacement::place checks
            the saved rectangle against the displays attached now), or centred
            at the content's own size on a first launch. */
        void restorePlacement()
        {
            namespace wp = plectrify::WindowPlacement;

            const auto stored = juce::JSON::parse (placementFile());
            const auto saved = wp::fromVar (stored);

            const auto* primary = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay();
            const auto fallback = juce::Rectangle<int> (getWidth(), getHeight())
                                      .withCentre (primary != nullptr
                                                       ? primary->userBounds.toNearestInt().getCentre()
                                                       : juce::Point<int> (getWidth() / 2, getHeight() / 2));

            restoredBounds = wp::place (saved, wp::attachedDisplays(), fallback);
            setBounds (restoredBounds);

            setVisible (true);

            // After the bounds, so un-maximising comes back to them.
            if (saved.maximised)
                wp::maximiseOnceShown (*this);

            // From here on, moves and resizes are the user's.
            placementReady = true;

            // `--fullscreen` on a shortcut asks for it whatever was saved.
            if ((bool) stored["fullscreen"]
                || juce::JUCEApplication::getCommandLineParameterArray().contains ("--fullscreen"))
            {
                // Once the window is really up: the display it is on, and on
                // Linux the window manager's idea of it, are not settled yet.
                juce::Timer::callAfterDelay (300, [safe = juce::Component::SafePointer<MainWindow> (this),
                                                   maximised = saved.maximised]
                {
                    if (safe == nullptr)
                        return;
                    safe->setFullscreen (true);
                    safe->wasMaximised = maximised;
                });
            }
        }

        /** Remembers the un-maximised rectangle. While maximised the window's
            own bounds are the screen's, which is not a size to come back to,
            so that state rides the saved flag instead. */
        void trackRestoredBounds()
        {
            if (! placementReady || fullscreen || isMinimised() || plectrify::WindowPlacement::isMaximised (*this))
                return;

            if (getWidth() >= plectrify::WindowPlacement::Bounds::minimumSize
                && getHeight() >= plectrify::WindowPlacement::Bounds::minimumSize)
                restoredBounds = plectrify::WindowPlacement::restorableBounds (*this);
        }

        void savePlacement()
        {
            if (! placementReady)
                return;

            plectrify::WindowPlacement::Bounds bounds;
            bounds.x = restoredBounds.getX();
            bounds.y = restoredBounds.getY();
            bounds.width = restoredBounds.getWidth();
            bounds.height = restoredBounds.getHeight();
            bounds.maximised = fullscreen ? wasMaximised : plectrify::WindowPlacement::isMaximised (*this);

            const auto file = placementFile();
            file.getParentDirectory().createDirectory();
            auto placement = plectrify::WindowPlacement::toVar (bounds);
            placement.getDynamicObject()->setProperty ("fullscreen", fullscreen);
            file.replaceWithText (juce::JSON::toString (placement));
        }

        void showTitleBar (bool shouldShow)
        {
            for (auto* button : { getMinimiseButton(), getMaximiseButton(), getCloseButton() })
                if (button != nullptr)
                    button->setVisible (shouldShow);
            setTitleBarHeight (shouldShow ? titleBarPixels : 0);
        }

        // Repaints the JUCE-drawn chrome in the UI's theme. The window
        // controls are children of this window, so one repaint covers them.
        // On macOS this leaves only the frame colour behind the web view: the
        // title bar there is AppKit's and follows the system appearance.
        void setChromeTheme (const WindowLookAndFeel::Theme& theme)
        {
            if (theme == windowLookAndFeel.getTheme())
                return;

            windowLookAndFeel.setTheme (theme);
            setBackgroundColour (windowLookAndFeel.getWindowBackgroundColour());
            repaint();
        }

        WindowLookAndFeel windowLookAndFeel;

        // The window's un-maximised rectangle, and whether the constructor has
        // placed it yet (layout passes before that are nobody's choice).
        juce::Rectangle<int> restoredBounds;
        bool placementReady = false;
        bool fullscreen = false;
        bool wasMaximised = false;   // before going fullscreen
        static constexpr int titleBarPixels = 34;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainWindow)
    };

private:
    static bool isRelaunchAfterReset()
    {
        return getCommandLineParameterArray().contains (plectrify::reset::relaunchFlag);
    }

    static bool isRelaunchAfterUpdate()
    {
        return getCommandLineParameterArray().contains (plectrify::update::linuxRelaunchFlag);
    }

    static bool isScanWorker()
    {
        return plectrify::scanworker::isWorkerCommandLine (getCommandLineParameters());
    }

    /** The whole of a worker's start-up. Its own log, plectrify-scan.log
        beside the app's, so the app's keeps one header per launch of the
        app — and because the last "Scanning …" line in here names the file
        a worker that died was loading. No crash handler: the worker's deaths
        are expected and handled by the app (PluginScanWorker.h), and a dump
        per crashing plugin per scan would fill crashes/ with other people's
        bugs. None of the app's own start-up either — no reset, no instance
        lock, no window — since this process must never read or write the
        data root as an app would. */
    void startScanWorker (const juce::String& commandLine)
    {
        logger.reset (juce::FileLogger::createDefaultAppLogger (
            "Plectrify", "plectrify-scan.log",
            "Plectrify " + getApplicationVersion() + " scan worker starting"));
        juce::Logger::setCurrentLogger (logger.get());

        scanWorker = std::make_unique<PluginScanWorker>();

        // No coordinator to talk to (it has gone already, or the command line
        // was somebody's experiment): nothing to do here.
        if (! scanWorker->start (commandLine))
            quit();
    }

    /** Blocks until the instance that scheduled the reset has exited, by taking
        the very lock JUCE's single-instance check holds for a running app
        ("juceAppLock_" + the app name, juce_ApplicationBase.cpp). That lock is
        released when the old process finishes shutting down, which is the
        moment its last write to the data root is behind it. Kept for this
        process's lifetime, so a launch after this one still finds an instance
        running and steps aside exactly as it would for any other. */
    bool waitForResettingInstance()
    {
        instanceLock = std::make_unique<juce::InterProcessLock> ("juceAppLock_" + getApplicationName());
        return instanceLock->enter (30000);
    }

    std::unique_ptr<juce::FileLogger> logger;
    // Only ever set on a relaunch after a reset; see waitForResettingInstance().
    std::unique_ptr<juce::InterProcessLock> instanceLock;
    // Exactly one of these exists: the app has a window, a worker has this.
    std::unique_ptr<MainWindow> mainWindow;
    std::unique_ptr<PluginScanWorker> scanWorker;
};

START_JUCE_APPLICATION (PlectrifyApplication)
