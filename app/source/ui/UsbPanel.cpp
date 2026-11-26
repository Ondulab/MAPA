#include "ui/UsbPanel.h"
#include "core/Text.h"
#include "nodes/FirmwareBundle.h"
#include "ui/MapaTheme.h"
#include "ui/MapaDialog.h"
#include "core/AppContext.h" // sessionPrefs() : dossier build et réseaux connus mémorisés
#include "mapa_config.h"


namespace
{
constexpr const char* kPrefBuildDir = "usbBuildDir";
constexpr const char* kPrefNetworks = "usbKnownNetworks";
}

UsbPanel::UsbPanel (const juce::File& defaultBuildDir) : juce::Thread ("MAPA USB")
{
    instructions.setText ("Branchez un oiseau avec un câble USB de données. Une carte vierge reçoit d’abord le firmware ; "
                          "un oiseau déjà programmé peut être lu puis affecté à un réseau Wi-Fi."_u8, juce::dontSendNotification);
    portLabel.setText ("Port USB", juce::dontSendNotification);
    firmwareTitle.setText ("Firmware (carte vierge ou réinstallation)"_u8, juce::dontSendNotification);
    wifiTitle.setText ("Réseau Wi-Fi"_u8, juce::dontSendNotification);
    for (auto* title : { &firmwareTitle, &wifiTitle })
    {
        title->setFont (juce::FontOptions (MapaTheme::kFontSection, juce::Font::bold));
        title->setColour (juce::Label::textColourId, MapaTheme::kHandle);
    }
    buildPath.setColour (juce::Label::textColourId, MapaTheme::kTextMuted);
    buildPath.setMinimumHorizontalScale (0.6f);
    firmwareInfo.setColour (juce::Label::textColourId, MapaTheme::kText);
    for (auto* l : { &instructions, &portLabel, &buildPath, &firmwareInfo, &ssidLabel, &passwordLabel, &identity, &result })
        l->setFont (juce::FontOptions (MapaTheme::kFontLabel));
    for (auto* e : { &ssid, &password }) e->setFont (juce::FontOptions (MapaTheme::kFontLabel));
    ssidLabel.setText ("Réseau Wi-Fi 2,4 GHz (SSID)"_u8, juce::dontSendNotification);
    passwordLabel.setText ("Mot de passe", juce::dontSendNotification);
    password.setPasswordCharacter (0x2022);
    password.setTextToShowWhenEmpty ("Saisir le mot de passe du réseau"_u8, MapaTheme::kTextMuted);
    openNetwork.setButtonText ("Réseau ouvert (sans mot de passe)"_u8);
    refresh.setButtonText ("Actualiser");
    chooseButton.setButtonText ("Choisir…"_u8);
    chooseButton.setTooltip ("Développeurs : dossier de compilation du firmware (contient flasher_args.json)"_u8);
    embeddedButton.setButtonText ("Intégré"_u8);
    embeddedButton.setTooltip ("Revenir au firmware intégré à MAPA Master"_u8);
    flashButton.setButtonText ("Installer le firmware");
    cancelButton.setButtonText ("Annuler");
    read.setButtonText ("Lire l’oiseau"_u8);
    apply.setButtonText ("Enregistrer et redémarrer"_u8);
    closeButton.setButtonText ("Fermer");
    for (int baud : { 115200, 230400, 460800, 921600 }) bauds.addItem (juce::String (baud) + " bauds", baud);
    bauds.setSelectedId (230400, juce::dontSendNotification);
    bauds.setTooltip ("230400 bauds au plus à travers un dock ; 921600 sur un port USB direct"_u8);
    knownNetworks.setTextWhenNothingSelected ("Réseaux connus…"_u8);
    knownNetworks.setTooltip ("Réseaux déjà affectés depuis cette fenêtre"_u8);
    progress.setColour (juce::ProgressBar::foregroundColourId, MapaTheme::kHandle);
    progress.setColour (juce::ProgressBar::backgroundColourId, MapaTheme::kSurface);
    result.setJustificationType (juce::Justification::topLeft);
    result.setMinimumHorizontalScale (1.0f);
    for (juce::Component* c : std::initializer_list<juce::Component*> {
             &instructions, &portLabel, &firmwareTitle, &buildPath, &firmwareInfo, &wifiTitle, &identity, &ssidLabel,
             &passwordLabel, &result, &ports, &bauds, &knownNetworks, &ssid, &password, &refresh, &chooseButton,
             &flashButton, &cancelButton, &read, &apply, &closeButton, &openNetwork, &progress })
        addAndMakeVisible (c);
    addChildComponent (embeddedButton);
    ports.setTextWhenNothingSelected ("Choisir le port de l'oiseau…"_u8);
    ports.onChange = [this] {
        connected = false;
        identity.setText ({}, juce::dontSendNotification);
        ssid.clear(); password.clear();
        openNetwork.setToggleState (false, juce::dontSendNotification);
        setBusy (false);
        status ("Carte vierge : « Installer le firmware ». Oiseau déjà programmé : « Lire l’oiseau » pour vérifier et régler son Wi-Fi."_u8);
    };
    refresh.onClick = [this] { refreshPorts(); };
    chooseButton.onClick = [this] { chooseBuildDir(); };
    embeddedButton.onClick = [this] {
        juce::String error;
        if (busy) return;
        if (loadEmbedded (error))
        {
            sessionPrefs().removeValue (kPrefBuildDir);
            status ("Firmware intégré prêt. Choisissez le port de l'oiseau puis « Installer le firmware »."_u8);
        }
        else status (error, true);
    };
    flashButton.onClick = [this] { confirmFlash(); };
    cancelButton.onClick = [this] { signalThreadShouldExit(); cancelButton.setEnabled (false); };
    read.onClick = [this] { start (Job::read); };
    apply.onClick = [this] { start (Job::save); };
    knownNetworks.onChange = [this] {
        if (knownNetworks.getSelectedId() <= 0) return;
        ssid.setText (knownNetworks.getText(), false);
        knownNetworks.setSelectedId (0, juce::dontSendNotification);
    };
    openNetwork.onClick = [this] {
        password.setEnabled (! openNetwork.getToggleState());
        if (openNetwork.getToggleState()) password.clear();
    };
    closeButton.onClick = [this] {
        if (auto* window = findParentComponentOfClass<juce::DialogWindow>()) window->exitModalState (0);
    };
    setSize (740, 660);

    // Ordre : dossier build choisi par un développeur (mémorisé), firmware intégré à l'app, build du dépôt.
    juce::String error;
    const auto rememberedPath = sessionPrefs().getValue (kPrefBuildDir);
    const juce::File remembered (juce::File::isAbsolutePath (rememberedPath) ? juce::File (rememberedPath) : juce::File());
    if (! (remembered.isDirectory() && loadBuildDir (remembered, error)) && ! loadEmbedded (error) && ! loadBuildDir (defaultBuildDir, error))
    {
        buildPath.setText ("Aucun dossier build : cliquez sur « Choisir… »"_u8, juce::dontSendNotification);
        firmwareInfo.setText (error, juce::dontSendNotification);
    }
    fillKnownNetworks();
    refreshPorts();
}

UsbPanel::~UsbPanel()
{
    // Les clients vérifient l'annulation toutes les 50 ms, même si le câble a disparu.
    stopThread (5000);
}

void UsbPanel::paint (juce::Graphics& g)
{
    g.fillAll (MapaTheme::kBg);
    g.setColour (MapaTheme::kBorder);
    for (auto* title : { &firmwareTitle, &wifiTitle })
        g.fillRect (title->getX(), title->getBottom() + 1, getWidth() - 40, 1);
}

void UsbPanel::resized()
{
    auto r = getLocalBounds().reduced (20);
    instructions.setBounds (r.removeFromTop (44));
    r.removeFromTop (6);
    auto row = r.removeFromTop (28);
    portLabel.setBounds (row.removeFromLeft (70));
    refresh.setBounds (row.removeFromRight (100)); row.removeFromRight (8);
    ports.setBounds (row);
    r.removeFromTop (14);
    firmwareTitle.setBounds (r.removeFromTop (24));
    r.removeFromTop (8);
    row = r.removeFromTop (28);
    chooseButton.setBounds (row.removeFromRight (100)); row.removeFromRight (8);
    if (embeddedButton.isVisible()) { embeddedButton.setBounds (row.removeFromRight (90)); row.removeFromRight (8); }
    buildPath.setBounds (row);
    firmwareInfo.setBounds (r.removeFromTop (40));
    row = r.removeFromTop (30);
    flashButton.setBounds (row.removeFromLeft (190)); row.removeFromLeft (8);
    bauds.setBounds (row.removeFromLeft (140)); row.removeFromLeft (8);
    cancelButton.setBounds (row.removeFromLeft (90));
    r.removeFromTop (6);
    progress.setBounds (r.removeFromTop (18));
    r.removeFromTop (14);
    row = r.removeFromTop (24);
    read.setBounds (row.removeFromRight (130));
    wifiTitle.setBounds (row);
    r.removeFromTop (8);
    identity.setBounds (r.removeFromTop (40));
    row = r.removeFromTop (26);
    knownNetworks.setBounds (row.removeFromRight (220));
    ssidLabel.setBounds (row);
    ssid.setBounds (r.removeFromTop (28));
    r.removeFromTop (6);
    passwordLabel.setBounds (r.removeFromTop (22));
    password.setBounds (r.removeFromTop (28));
    openNetwork.setBounds (r.removeFromTop (28));
    auto buttons = r.removeFromBottom (30);
    closeButton.setBounds (buttons.removeFromRight (95)); buttons.removeFromRight (8);
    apply.setBounds (buttons.removeFromRight (240));
    result.setBounds (r.reduced (0, 4));
}

void UsbPanel::status (const juce::String& message, bool error)
{
    result.setColour (juce::Label::textColourId, error ? MapaTheme::kAmber : MapaTheme::kText);
    result.setText (message, juce::dontSendNotification);
}

void UsbPanel::setProgress (const juce::String& step, double fraction)
{
    if (fraction >= 0) progressValue = juce::jlimit (0.0, 1.0, fraction);
    else if (onLog) onLog ("Flash USB : "_u8 + step); // étapes notables (détection, débit, repli sans compression)
    status (step);
}

void UsbPanel::setBusy (bool b)
{
    busy = b;
    const bool portChosen = ports.getSelectedId() > 0;
    refresh.setEnabled (! busy);
    ports.setEnabled (! busy);
    chooseButton.setEnabled (! busy);
    embeddedButton.setEnabled (! busy);
    bauds.setEnabled (! busy);
    flashButton.setEnabled (! busy && portChosen && ! images.empty());
    cancelButton.setVisible (busy && job == Job::flash);
    cancelButton.setEnabled (busy && job == Job::flash);
    read.setEnabled (! busy && portChosen);
    apply.setEnabled (! busy && connected);
    ssid.setEnabled (! busy && connected);
    knownNetworks.setEnabled (! busy && connected && knownNetworks.getNumItems() > 0);
    password.setEnabled (! busy && connected && ! openNetwork.getToggleState());
    openNetwork.setEnabled (! busy && connected);
    closeButton.setEnabled (! busy || job == Job::read);
}

void UsbPanel::refreshPorts()
{
    const auto selected = ports.getText();
    serial.close();
    connected = false;
    ports.clear (juce::dontSendNotification);
    int id = 1, selectedId = 0;
    for (const auto& path : SerialWifi::ports())
    {
        auto text = juce::String::fromUTF8 (path.c_str());
        ports.addItem (text, id);
        if (text == selected) selectedId = id;
        ++id;
    }
    if (! selectedId && ports.getNumItems() == 1) selectedId = 1;
    ports.setSelectedId (selectedId, juce::dontSendNotification);
    identity.setText ({}, juce::dontSendNotification);
    password.clear();
    setBusy (false);
    status (ports.getNumItems() == 0
                ? "Aucun port USB trouvé. Branchez l'oiseau avec un câble de données, puis cliquez sur Actualiser."_u8
                : "Choisissez le port. Fermez tout moniteur série ouvert sur ce port. Carte vierge : « Installer le firmware » ; "
                  "oiseau déjà programmé : « Lire l’oiseau »."_u8);
}

void UsbPanel::fillKnownNetworks()
{
    knownNetworks.clear (juce::dontSendNotification);
    juce::StringArray known;
    known.addLines (sessionPrefs().getValue (kPrefNetworks));
    known.removeEmptyStrings();
    for (int i = 0; i < known.size(); ++i) knownNetworks.addItem (known[i], i + 1);
    knownNetworks.setEnabled (! busy && connected && known.size() > 0);
}

void UsbPanel::rememberNetwork (const juce::String& network)
{
    juce::StringArray known;
    known.addLines (sessionPrefs().getValue (kPrefNetworks));
    known.removeEmptyStrings();
    known.removeString (network);
    known.insert (0, network);
    while (known.size() > 8) known.remove (known.size() - 1);
    sessionPrefs().setValue (kPrefNetworks, known.joinIntoString ("\n"));
    fillKnownNetworks();
}

void UsbPanel::chooseBuildDir()
{
    if (busy) return;
    chooser = std::make_unique<juce::FileChooser> ("Dossier build du firmware (contenant flasher_args.json)"_u8,
                                                   buildDir.isDirectory() ? buildDir : juce::File());
    juce::Component::SafePointer<UsbPanel> safe (this);
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                          [safe] (const juce::FileChooser& fc) {
                              if (safe == nullptr || fc.getResult() == juce::File()) return;
                              auto dir = fc.getResult();
                              if (dir.existsAsFile()) dir = dir.getParentDirectory();
                              juce::String error;
                              if (safe->loadBuildDir (dir, error))
                              {
                                  sessionPrefs().setValue (kPrefBuildDir, dir.getFullPathName());
                                  safe->status ("Firmware prêt. Choisissez le port de l'oiseau puis « Installer le firmware »."_u8);
                              }
                              else safe->status (error, true);
                              safe->setBusy (false);
                          });
}

bool UsbPanel::loadBuildDir (const juce::File& dir, juce::String& error)
{
    FirmwareBundle bundle;
    if (! FirmwareBundle::load (dir, bundle, error)) return false;
    images = std::move (bundle.images);
    flashSize = bundle.flashSize;
    buildDir = dir;
    firmwareVersion = bundle.version;
    const bool embedded = dir == FirmwareBundle::embeddedDir();
    buildPath.setText (embedded ? "Firmware intégré à MAPA Master"_u8 : dir.getFullPathName(), juce::dontSendNotification);
    buildPath.setColour (juce::Label::textColourId, embedded ? MapaTheme::kText : MapaTheme::kTextMuted);
    firmwareInfo.setText (bundle.summary(), juce::dontSendNotification);
    embeddedButton.setVisible (! embedded && FirmwareBundle::embeddedDir().getChildFile ("flasher_args.json").existsAsFile());
    resized();
    setBusy (false);
    return true;
}

bool UsbPanel::loadEmbedded (juce::String& error)
{
    const auto dir = FirmwareBundle::embeddedDir();
    if (! dir.getChildFile ("flasher_args.json").existsAsFile())
    {
        error = "Pas de firmware intégré dans cette copie de MAPA Master : choisissez un dossier build."_u8;
        return false;
    }
    return loadBuildDir (dir, error);
}

void UsbPanel::confirmFlash()
{
    if (isThreadRunning() || images.empty() || ports.getSelectedId() <= 0) return;
    juce::Component::SafePointer<UsbPanel> safe (this);
    MapaDialog::confirm (this, "Installer le firmware",
                         "Écrire "_u8 + firmwareVersion + " sur l’oiseau branché sur "_u8 + ports.getText() + " ?\n\n"
                         "La mémoire programme est remplacée ; la carte SD et le réseau Wi-Fi mémorisé sont conservés. "
                         "Ne débranchez pas l’oiseau pendant l’installation."_u8,
                         "Installer", [safe] (bool ok) { if (safe && ok) safe->start (Job::flash); });
}

void UsbPanel::start (Job j)
{
    if (isThreadRunning()) return;
    job = j;
    jobPort = ports.getText().toStdString();
    if (jobPort.empty()) return;
    if (j == Job::save)
    {
        jobSsid = ssid.getText().toStdString(); // conserver les espaces du SSID
        jobPassword = openNetwork.getToggleState() ? "" : password.getText().toStdString();
        if (! mapa_wifi_valid (jobSsid.c_str(), jobPassword.c_str()) || (! openNetwork.getToggleState() && jobPassword.empty()))
        {
            status ("SSID : 1 à 32 octets UTF-8 ; mot de passe : 8 à 63 octets. "
                    "Pour un réseau sans mot de passe, cochez « Réseau ouvert »."_u8, true);
            jobPassword.clear();
            return;
        }
    }
    if (j == Job::flash)
    {
        serial.close(); // le flash prend le port en exclusif
        connected = false;
        identity.setText ({}, juce::dontSendNotification);
        jobBaud = bauds.getSelectedId() > 0 ? bauds.getSelectedId() : 230400;
        progressValue = 0;
    }
    setBusy (true);
    status (j == Job::flash ? "Installation du firmware…"_u8
            : j == Job::save ? "Enregistrement du Wi-Fi dans l'oiseau…"_u8
                             : "Lecture USB… Le démarrage de l'oiseau peut prendre quelques secondes."_u8);
    startThread();
}

void UsbPanel::run()
{
    if (job == Job::flash) runFlash();
    else runWifi();
}

void UsbPanel::runFlash()
{
    SerialFlasher::Options options;
    options.baud = jobBaud;
    options.flashSize = flashSize;
    juce::Component::SafePointer<UsbPanel> safe (this);
    const auto outcome = SerialFlasher::flash (jobPort, images, options,
        [safe] (const std::string& step, double fraction) {
            juce::MessageManager::callAsync ([safe, text = juce::String::fromUTF8 (step.c_str()), fraction] {
                if (safe) safe->setProgress (text, fraction);
            });
        },
        [this] { return threadShouldExit(); });
    juce::MessageManager::callAsync ([safe, outcome] { if (safe) safe->finishFlash (outcome); });
}

void UsbPanel::finishFlash (const SerialFlasher::Result& outcome)
{
    waitForThreadToExit (500);
    const auto port = juce::String::fromUTF8 (jobPort.c_str());
    setBusy (false);
    if (! outcome.ok)
    {
        progressValue = 0;
        status (juce::String::fromUTF8 (outcome.error.c_str()), true);
        if (onLog) onLog ("Flash USB sur "_u8 + port + " : " + juce::String::fromUTF8 (outcome.error.c_str()));
        return;
    }
    progressValue = 1.0;
    status ("Firmware installé et vérifié. L'oiseau redémarre ; lecture de sa configuration dans quelques secondes…"_u8);
    if (onLog)
        onLog ("Firmware "_u8 + firmwareVersion + " installé par USB sur "_u8 + port + " (MAC " + juce::String::fromUTF8 (outcome.mac.c_str()) + ").");
    juce::Component::SafePointer<UsbPanel> safe (this);
    juce::Timer::callAfterDelay (2500, [safe, port] {
        if (safe && ! safe->isThreadRunning() && safe->ports.getText() == port) safe->start (Job::read);
    });
}

void UsbPanel::runWifi()
{
    SerialWifi::Reply reply;
    auto cancel = [this] { return threadShouldExit(); };
    if (job == Job::save)
    {
        reply = serial.configure (jobSsid, jobPassword, cancel);
        serial.close();
    }
    else if (serial.open (jobPort, reply.error))
        reply = serial.info (cancel);
    if (! reply.ok) serial.close();
    jobPassword.clear();
    juce::Component::SafePointer<UsbPanel> safe (this);
    juce::MessageManager::callAsync ([safe, response = std::move (reply)] { if (safe) safe->finishWifi (response); });
}

void UsbPanel::finishWifi (const SerialWifi::Reply& response)
{
    waitForThreadToExit (500);
    connected = response.ok && job == Job::read;
    setBusy (false);
    if (! response.ok)
    {
        status (juce::String::fromUTF8 (response.error.c_str()), true);
        return;
    }
    if (job == Job::save)
    {
        password.clear();
        rememberNetwork (juce::String::fromUTF8 (jobSsid.c_str()));
        status ("Réseau mémorisé. L'oiseau redémarre. Il apparaîtra dans l’onglet Oiseaux si le Mac rejoint le même réseau, "
                "par Wi-Fi ou Ethernet. Sinon, relisez son état par USB."_u8);
        if (onLog) onLog ("Wi-Fi enregistré par USB sur "_u8 + juce::String::fromUTF8 (jobPort.c_str()) + " ; redémarrage."_u8);
        return;
    }
    auto field = [&response] (const char* key) { return juce::String::fromUTF8 (response.fields.at (key).c_str()); };
    identity.setText ((field ("name").isEmpty() ? "Oiseau" : field ("name")) + " · " + field ("mac")
                      + " · firmware " + field ("fw") + "\nIP : " + field ("ip")
                      + (field ("ap") == "1" ? " · point d'accès de secours"_u8 : ""), juce::dontSendNotification);
    ssid.setText (field ("ssid"), false);
    password.clear();
    const auto source = response.fields.find ("cfg_source");
    const bool sdError = source != response.fields.end() && source->second == "sd-error";
    status (sdError ? "mapa.cfg est illisible ou invalide. Corrigez le fichier sur la SD ou saisissez ici les bons identifiants Wi-Fi."_u8
                    : "Le fichier mapa.cfg sera mis à jour s'il est présent sur la SD ; sinon, le réseau sera mémorisé dans l'oiseau. "
                      "L'enregistrement interrompt la lecture et redémarre l'oiseau."_u8,
            sdError);
}
