#pragma once
#include <JuceHeader.h>
#include "nodes/SerialFlasher.h"
#include "nodes/SerialWifi.h"

/** Oiseau branché en USB, indépendamment de la découverte Wi-Fi : installation du firmware (carte vierge
 *  ou réinstallation) par le bootloader ROM, puis affectation à un réseau Wi-Fi par la console USB.
 *  Un seul travail série à la fois, hors thread UI. */
class UsbPanel : public juce::Component, private juce::Thread
{
public:
    explicit UsbPanel (const juce::File& defaultBuildDir);
    ~UsbPanel() override;
    void resized() override;
    void paint (juce::Graphics&) override;
    std::function<void (const juce::String&)> onLog;

private:
    enum class Job { read, save, flash };

    void refreshPorts();
    void chooseBuildDir();
    bool loadBuildDir (const juce::File&, juce::String& error);
    /** Firmware intégré à l'app (défaut) ; le dossier build choisi par « Choisir… » reste un réglage développeur. */
    bool loadEmbedded (juce::String& error);
    void confirmFlash();
    void start (Job);
    void run() override;
    void runFlash();
    void runWifi();
    void finishFlash (const SerialFlasher::Result&);
    void finishWifi (const SerialWifi::Reply&);
    void setBusy (bool);
    void status (const juce::String&, bool error = false);
    void setProgress (const juce::String& step, double fraction);
    void fillKnownNetworks();
    void rememberNetwork (const juce::String& ssid);

    SerialWifi serial;
    Job job = Job::read;
    bool connected = false, busy = false;
    std::string jobPort, jobSsid, jobPassword;
    int jobBaud = 230400;
    juce::File buildDir;
    std::vector<SerialFlasher::Image> images; // lues depuis buildDir ; figées pendant l'installation
    uint32_t flashSize = 0x400000;
    juce::String firmwareVersion;
    double progressValue = 0;

    juce::Label instructions, portLabel, firmwareTitle, buildPath, firmwareInfo, wifiTitle, identity,
                ssidLabel, passwordLabel, result;
    juce::ComboBox ports, bauds, knownNetworks;
    juce::TextEditor ssid, password;
    juce::TextButton refresh, chooseButton, embeddedButton, flashButton, cancelButton, read, apply, closeButton;
    juce::ToggleButton openNetwork;
    juce::ProgressBar progress { progressValue };
    std::unique_ptr<juce::FileChooser> chooser;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (UsbPanel)
};
