#include <JuceHeader.h>

#include "MainComponent.h"
#include "files/HttpClient.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

class MapaMasterApplication : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override { return JUCE_APPLICATION_NAME_STRING; }
    const juce::String getApplicationVersion() override { return JUCE_APPLICATION_VERSION_STRING; }
    bool moreThanOneInstanceAllowed() override { return false; } // un seul maître (port 9001)

    void initialise (const juce::String& cmd) override
    {
        // Autotest réseau, lancé avec la permission « Réseau local » de l'app :
        //   open -n "MAPA Master.app" --args --selftest-http 192.168.1.34
        // Résultat dans /tmp/mapa_selftest.log, puis l'app se ferme.
        if (cmd.contains ("--selftest-http"))
        {
            const auto ip = cmd.fromFirstOccurrenceOf ("--selftest-http", false, false).trim().upToFirstOccurrenceOf (" ", false, false);
            juce::Thread::launch ([ip, cmd] {
                selfTestHttp (ip, cmd);
                juce::MessageManager::callAsync ([] { quit(); });
            });
            return;
        }
        mainWindow = std::make_unique<MainWindow> (getApplicationName());
    }

    static void selfTestHttp (const juce::String& ip, const juce::String& cmd)
    {
        juce::String out;
        auto line = [&out] (const juce::String& s) { out << s << "\n"; };
        line ("selftest HTTP vers " + ip);
        for (auto host : { juce::String ("192.168.1.1"), ip })
        {
            const double c0 = juce::Time::getMillisecondCounterHiRes();
            const int fd = ::socket (AF_INET, SOCK_STREAM, 0);
            sockaddr_in sa {};
            sa.sin_family = AF_INET;
            sa.sin_port = htons (80);
            inet_pton (AF_INET, host.toRawUTF8(), &sa.sin_addr);
            const int rc = ::connect (fd, (sockaddr*) &sa, sizeof sa);
            const int e = errno;
            ::close (fd);
            line ("connect() brut " + host + ":80 -> " + (rc == 0 ? juce::String ("OK") : juce::String (strerror (e)))
                  + " en " + juce::String (juce::Time::getMillisecondCounterHiRes() - c0, 0) + " ms");
        }
        auto r = HttpClient::get (ip, "/info");
        line ("GET /info -> " + juce::String (r.status) + " " + r.error + " " + r.body);
        r = HttpClient::get (ip, "/files");
        line ("GET /files -> " + juce::String (r.status) + " " + r.error + " " + r.body.substring (0, 300));

        const int testBytes = cmd.contains ("--big") ? 4000000 : 300000;
        juce::MemoryBlock blob ((size_t) testBytes);
        juce::Random rnd (42);
        for (size_t i = 0; i < blob.getSize(); ++i)
            blob[i] = (char) rnd.nextInt (256);
        juce::MemoryInputStream in (blob, false);
        juce::int64 last = 0;
        const double t0 = juce::Time::getMillisecondCounterHiRes();
        r = HttpClient::request (ip, 80, "PUT", "/files/selftest%20mapa.bin", &in, (juce::int64) blob.getSize(),
                                 [&last] (juce::int64 s) { last = s; return true; });
        const double dt = (juce::Time::getMillisecondCounterHiRes() - t0) / 1000.0;
        line ("PUT " + juce::String (testBytes) + " o -> " + juce::String (r.status) + " " + r.error + " " + r.body + " (progression "
              + juce::String (last) + ", " + juce::String (dt, 2) + " s, "
              + juce::String ((double) testBytes / 1.0e6 / juce::jmax (0.001, dt), 2) + " Mo/s)");
        r = HttpClient::get (ip, "/files");
        line ("GET /files -> taille vue : "
              + juce::String (r.body.contains ("\"selftest mapa.bin\",\"size\":" + juce::String (testBytes)) ? "OK" : "ABSENTE"));
        r = HttpClient::request (ip, 80, "DELETE", "/files/selftest%20mapa.bin");
        line ("DELETE -> " + juce::String (r.status) + " " + r.error + " " + r.body);
        juce::File ("/tmp/mapa_selftest.log").replaceWithText (out);
    }
    void shutdown() override { mainWindow = nullptr; }
    void systemRequestedQuit() override { quit(); }

    class MainWindow : public juce::DocumentWindow
    {
    public:
        explicit MainWindow (const juce::String& name)
            : DocumentWindow (name, juce::Colour (0xff1e1e1e), DocumentWindow::allButtons)
        {
            setUsingNativeTitleBar (true);
            setContentOwned (new MainComponent(), true);
            setResizable (true, true);
            setResizeLimits (900, 600, 4000, 3000);
            if (! restoreWindowStateFromString (props().getValue ("window")))
                centreWithSize (getWidth(), getHeight());
            setVisible (true);
        }

        ~MainWindow() override { props().setValue ("window", getWindowStateAsString()); }

        void closeButtonPressed() override { JUCEApplication::getInstance()->systemRequestedQuit(); }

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

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainWindow)
    };

private:
    std::unique_ptr<MainWindow> mainWindow;
};

START_JUCE_APPLICATION (MapaMasterApplication)
