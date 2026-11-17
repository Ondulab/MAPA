#include <JuceHeader.h>

#include "MainComponent.h"
#include "core/UiProbe.h"
class MapaMasterApplication : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override { return JUCE_APPLICATION_NAME_STRING; }
    const juce::String getApplicationVersion() override { return JUCE_APPLICATION_VERSION_STRING; }
    bool moreThanOneInstanceAllowed() override { return false; } // un seul maître (port 9001)

    void initialise (const juce::String& commandLine) override
    {
        mainWindow = std::make_unique<MainWindow> (getApplicationName());
        UiProbe::startIfRequested (commandLine); // tests sans souris : --ui-probe PORT (tools/ui_test/probe.py)
    }

    void shutdown() override { mainWindow = nullptr; }

    /** ⌘Q et la fermeture de la fenêtre passent par la même confirmation si une lecture est en cours. */
    void systemRequestedQuit() override
    {
        if (mainWindow != nullptr) mainWindow->requestQuit();
        else quit();
    }

    class MainWindow : public juce::DocumentWindow
    {
    public:
        explicit MainWindow (const juce::String& name)
            : DocumentWindow (name, MapaTheme::kBg, DocumentWindow::allButtons)
        {
            setUsingNativeTitleBar (true);
            main = new MainComponent();
            setContentOwned (main, true);
            setResizable (true, true);
            setResizeLimits (900, 600, 4000, 3000);
            if (! restoreWindowStateFromString (props().getValue ("window")))
                centreWithSize (getWidth(), getHeight());
            setVisible (true);
        }

        ~MainWindow() override { props().setValue ("window", getWindowStateAsString()); }

        void closeButtonPressed() override { requestQuit(); }

        void requestQuit()
        {
            if (main != nullptr) main->requestQuit ([] { JUCEApplication::getInstance()->quit(); });
            else JUCEApplication::getInstance()->quit();
        }

        // ⌘W ne quitte plus l'application : seules les fenêtres secondaires (Effets) se ferment ainsi.

    private:
        static juce::PropertiesFile& props()
        {
            static juce::PropertiesFile f ([] {
                juce::PropertiesFile::Options o;
                o.applicationName = "MAPA Master";
                o.folderName = "MAPA";
                o.filenameSuffix = ".settings";
                o.osxLibrarySubFolder = "Application Support";
                return o;
            }());
            return f;
        }

        MainComponent* main = nullptr;
        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainWindow)
    };

private:
    std::unique_ptr<MainWindow> mainWindow;
};

START_JUCE_APPLICATION (MapaMasterApplication)
