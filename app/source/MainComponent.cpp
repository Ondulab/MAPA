#include "MainComponent.h"
#include "ui/PlayersView.h"
#include "ui/ReadinessPanel.h"
#include "ui/MontageView.h"
#include "core/Text.h"
#include "core/MasterClock.h"
#include "nodes/FxParameters.h"
#include "MapaVersion.h"
#include "ui/AboutDialog.h"
#include "ui/UpdateDialog.h"

extern "C" {
#include "mapa_protocol.h"
}

using namespace MapaTheme;
juce::PropertiesFile& sessionPrefs()
{
    static juce::PropertiesFile file([]{juce::PropertiesFile::Options o;o.applicationName="MAPA Session";o.folderName="MAPA";o.filenameSuffix=".settings";o.osxLibrarySubFolder="Application Support";return o;}());
    return file;
}

MainComponent::MainComponent()
{
    setLookAndFeel (&lnf);
    juce::LookAndFeel::setDefaultLookAndFeel (&lnf);

    currentSession = juce::File(sessionPrefs().getValue("currentSession",ProjectStore::defaultFile().getFullPathName()));
    if (!ProjectStore::load(currentSession,nodes,midi,room,files,cues,&montage,&spatial)) {
        currentSession=ProjectStore::defaultFile();
        ProjectStore::load(currentSession,nodes,midi,room,files,cues,&montage,&spatial);
    }
    nodes.start (MAPA_PORT_MASTER_CTRL);
    montage.roleName = [this] (const juce::String& role) {
        for (const auto& n : nodes.snapshot()) if (n.mac == role) return n.displayName();
        return role;
    };
    docs.scoreFor = [this] (const juce::String& mac) { return montage.compiledFor (mac).json; };
    files.montageFiles = [this] (const juce::String& mac) { return montage.filesFor (mac); };
    files.scoreJson = [this] (const juce::String& mac) { return montage.compiledFor (mac).json; };
    montage.addChangeListener (this);
    spatial.addChangeListener (this);
    ctx.montage = &montage;
    ctx.spatial = &spatial;
    ctx.stream = &stream;
    matrixTimer.tick = [this] { followMatrix(); followStream(); };
    matrixTimer.startTimerHz (30);
    cues.markers = [this] {
        std::vector<std::pair<juce::String, juce::int64>> v;
        for (const auto& m : montage.state().markers) v.emplace_back (m.name, m.us);
        return v;
    };

    ctx.onEffectsRequest = [this] (const juce::String& mac) {
        ctx.selectedMac = mac;
        tabs.setCurrentTabIndex (1); // Mixer
        mixer->effects().setExpanded (true);
    };
    header.onPlay = [this] { nodes.transportPlay (nodes.suggestedStartDelayMs()); };
    header.onPause = [this] { nodes.transportPause (10); };
    header.onStop = [this] { nodes.transportStop (300); };
    header.onRewind = [this] { nodes.transportSeek (0, nodes.suggestedStartDelayMs()); };
    header.onReadiness = [this] (juce::Button& b) {
        auto panel = std::make_unique<ReadinessPanel> (ctx);
        juce::CallOutBox::launchAsynchronously (std::move (panel), b.getScreenBounds(), nullptr);
    };
    addAndMakeVisible (header);
    header.setSessionName(currentSession.getFileNameWithoutExtension());
    header.onSessionMenu=[this](juce::Button& b){showSessionMenu(b);};header.onMidiMenu=[this](juce::Button& b){showMidiMenu(b);};
    header.onHelpMenu=[this](juce::Button& b){showHelpMenu(b);};header.onAboutMenu=[this](juce::Button&){AboutDialog::show(this,[this]{showUpdateDialog();});};
    addAndMakeVisible(master);

    auto* plan = new PlanView (ctx);
    auto* nodesView = new NodesView (ctx);
    ctx.onRenameRequest = [this] (const juce::String& mac) { requestRename (mac); };
    ctx.onAssignCard = [this] (const juce::String& role, const juce::String& card) {
        if (! nodes.assignCard (role, card)) return;
        cues.rekey (role, card);
        midi.rekey (role, card);
        montage.rekey (role, card);
        if (ctx.selectedMac == role) ctx.selectedMac = card;
        preview.forget (role);
        saveSession();
    };
    tabs.addTab ("Plan", kBg, plan, true);
    mixer = new MixerView (ctx);
    tabs.addTab ("Mixer", kBg, mixer, true);
    tabs.addTab ("Lecteurs", kBg, new PlayersView (ctx), true);
    tabs.addTab ("Montage", kBg, new MontageView (ctx, montage), true);
    tabs.addTab ("Cues", kBg, new CuesView (ctx), true);
    tabs.addTab ("Oiseaux", kBg, nodesView, true);
    tabs.setTabBarDepth (kTabH);
    tabs.setOutline (0);
    addAndMakeVisible (tabs);

    logView.setMultiLine (true);
    logView.setReadOnly (true);
    logView.setScrollbarsShown (true);
    logView.setFont (monoFont (kFontMono));
    logView.setColour (juce::TextEditor::backgroundColourId, kSurface);
    addAndMakeVisible (logView);
    logStrip.onClick = [this] { showLog = ! showLog; resized(); };
    addAndMakeVisible (logStrip);

    midi.onControl = [this] (const MidiLearn::Target& t, float norm) { handleMidi (t, norm); };
    midi.onMappingChanged = [this] {
        const bool removal = midi.lastChangeWasRemoval();
        if (guidedIndex >= 0 && ! removal)
        {
            nodes.log ("MIDI : "_u8 + guidedSteps[(size_t) guidedIndex].second + " → "_u8 + midi.describe (guidedSteps[(size_t) guidedIndex].first));
            guidedLearnStep (guidedIndex + 1);
        }
        else nodes.log (removal ? "MIDI : affectation supprimée"_u8 : "MIDI : affectation enregistrée"_u8);
        saveSession();
    };
    restoreEffectsPanelState();
    nodes.onKey = [this] (const juce::String& mac, int key, bool pressed) {
        if (pressed && key == 1)
            ctx.selectedMac = mac; // KEY1 sur la carte : la sélectionne dans l'app
    };

    AppUpdater::getInstance()->addChangeListener (this);
    AppUpdater::getInstance()->startupCheck(); // silencieuse, différée, jamais bloquante

    setWantsKeyboardFocus (true);
    setSize (1280, 820);
    startTimerHz (10);
}

MainComponent::~MainComponent()
{
    if (auto* up = AppUpdater::getInstanceWithoutCreating()) up->removeChangeListener (this);
    saveSession();
    nodes.stop();
    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
    setLookAndFeel (nullptr);
}

void MainComponent::storeEffectsPanelState()
{
    if (mixer == nullptr) return;
    room.fxColumn = mixer->effects().selectedColumn();
    room.fxPanelOpen = mixer->effects().isExpanded();
}

void MainComponent::restoreEffectsPanelState()
{
    if (mixer == nullptr) return;
    mixer->effects().selectColumn (room.fxColumn);
    mixer->effects().setExpanded (room.fxPanelOpen);
}

bool MainComponent::saveSession()
{
    storeEffectsPanelState();
    if (!ProjectStore::save(currentSession,nodes,midi,room,files,cues,&montage,&spatial)) {
        nodes.log("Erreur : impossible d’enregistrer la session"_u8); nodes.detail("Session : "_u8+currentSession.getFullPathName());
        nodes.markDirty(); saveFailed = true; return false;
    }
    saveFailed = false;
    sessionPrefs().setValue("currentSession",currentSession.getFullPathName());
    header.setSessionName(currentSession.getFileNameWithoutExtension());
    header.setSessionSaved (juce::Time::getCurrentTime());
    return true;
}

void MainComponent::selectRelative (int delta)
{
    const auto snap = nodes.snapshot();
    if (snap.empty()) return;
    int i = nodes.indexOf (ctx.selectedMac);
    const int n = (int) snap.size();
    i = i < 0 ? 0 : (i + delta + n) % n;
    ctx.selectedMac = snap[(size_t) i].mac;
}

void MainComponent::handleMidi (const MidiLearn::Target& t, float norm)
{
    using K = MidiLearn::Target;
    const auto db = (float) faderRange().convertFrom0to1 (juce::jlimit(0.0,1.0,(double)norm));
    if (t.kind == K::SelectNode) { if (nodes.indexOf (t.mac) >= 0) ctx.selectedMac = t.mac; return; }
    if (t.kind == K::SelectPrev) { selectRelative (-1); return; }
    if (t.kind == K::SelectNext) { selectRelative (1); return; }
    const auto mac = MidiScope::resolve (t, ctx.selectedMac);
    if (MidiScope::isScoped (t.kind) && mac.isEmpty()) return; // portée « sélectionné » sans oiseau sélectionné
    NodeInfo node; bool found = false;
    for (const auto& n : nodes.snapshot()) if (n.mac == mac) { node = n; found = true; break; }
    if (MidiScope::isScoped (t.kind) && ! found) return;
    // reprise douce : un contrôleur absolu à portée « sélectionné » n'agit qu'après avoir rejoint la valeur de l'oiseau
    if (t.mac.isEmpty() && (t.kind == K::FxParameter || t.kind == K::NodeGain))
    {
        if (takeover.mac != mac) { takeover.birdChanged (mac); ctx.fxCatchup.clear(); ctx.fxCatchupMac = mac; }
        const int key = t.kind == K::FxParameter ? t.parameter : -1;
        const float current = t.kind == K::FxParameter ? FxParameters::normalized (node.fx, t.parameter)
                                                       : (float) faderRange().convertTo0to1 (node.gainDb);
        if (! takeover.accept (key, norm, current)) { ctx.fxCatchup[key] = norm; return; }
        ctx.fxCatchup.erase (key);
    }
    switch (t.kind)
    {
        case K::NodeGain: nodes.setGainDb (mac, db, AppContext::kGainRampMs); break;
        case K::MasterGain: nodes.setMasterDb ((float) masterRange().convertFrom0to1 (juce::jlimit (0.0, 1.0, (double) norm))); break;
        case K::Play: nodes.transportPlay (nodes.suggestedStartDelayMs()); break;
        case K::Stop: nodes.transportStop (300); break;
        case K::Pause: nodes.transportPause (10); break;
        case K::Rewind: nodes.transportSeek (0, nodes.suggestedStartDelayMs()); break;
        case K::PlayerPad:
        {
            const int slot = juce::jlimit (0, MAPA_PLAYERS - 1, t.parameter);
            nodes.triggerPlayer (mac, slot, norm > 0 ? MAPA_ACT_PRESS : MAPA_ACT_RELEASE, norm > 0 ? norm : 1.0f,
                                 node.players[(size_t) slot].synced);
            break;
        }
        case K::Go: cues.go(); break;
        case K::FxParameter:
        case K::FxToggle:
        {
            auto c = node.fx;
            if (t.kind == K::FxParameter) FxParameters::setNormalized (c, t.parameter, norm, node.lastHpfHz, node.lastLpfHz);
            else if (FxParameters::isToggle (t.parameter))
            {
                const bool online = node.isOnline (juce::Time::getMillisecondCounterHiRes(), nodes.timeoutMs());
                const bool wantOn = norm < 0 ? ! FxParameters::isOn (c, t.parameter) : norm >= .5f;
                if (wantOn && ! MidiScope::toggleAllowed (node, online, t.parameter))
                {
                    nodes.log ("« "_u8 + node.displayName() + " » : "_u8 + (t.parameter == FxParameters::DelayOn ? "écho"_u8 : "réverbération"_u8) + " indisponible sur cet oiseau, bascule MIDI ignorée"_u8);
                    return;
                }
                FxParameters::set (c, t.parameter, wantOn ? 1 : 0, node.lastHpfHz, node.lastLpfHz);
            }
            nodes.setFx (mac, c);
            break;
        }
        case K::NodeMute: nodes.setMute (mac, norm < 0 ? ! node.mute : norm >= .5f); break;
        case K::NodeSolo: nodes.setSolo (mac, norm < 0 ? ! node.solo : norm >= .5f); break;
        case K::SelectNode:
        case K::SelectPrev:
        case K::SelectNext: break; // traités avant la reprise douce
    }
}

void MainComponent::timerCallback()
{
    const auto lines = nodes.drainLog();
    if (! lines.isEmpty())
    {
        logStrip.setLast (lines[lines.size() - 1]);
        logView.moveCaretToEnd();
        logView.insertTextAtCaret (lines.joinIntoString ("\n") + "\n");
        if (logView.getTotalNumChars() > 60000)
            logView.setText (logView.getText().getLastCharacters (40000), false);
        logView.moveCaretToEnd();
    }

    // affectation guidée interrompue ailleurs (learn annulé, autre contrôle armé par clic droit) : on s'arrête
    if (guidedIndex >= 0 && (! midi.learningTarget() || ! (*midi.learningTarget() == guidedSteps[(size_t) guidedIndex].first)))
        stopGuidedLearn (false);

    // bannière persistante : réseau indisponible, ou session impossible à enregistrer
    if (! nodes.isListening()) header.setBanner ("Port réseau "_u8 + juce::String (MAPA_PORT_MASTER_CTRL) + " indisponible : les oiseaux ne peuvent pas être joints"_u8, kRed);
    else if (saveFailed) header.setBanner ("Session non enregistrée : vérifiez le dossier de la session"_u8, kAmber);
    else header.setBanner ({}, kRed);

    followPreview();

    // boucle de répétition (E11) : en lecture, la fin de la boucle relance son début. Le raccord est
    // programmé à l'avance à la date exacte de la fin (les oiseaux l'appliquent à l'échantillon près) ;
    // une lecture partie après la fin de la boucle n'est pas ramenée en arrière (comme dans Reaper).
    if (ctx.loop.on && ctx.loop.endUs >= ctx.loop.startUs + AppContext::kMinLoopUs && nodes.isPlaying())
    {
        const auto pos = nodes.piecePositionUs();
        const int delayMs = nodes.suggestedStartDelayMs();
        const auto leadUs = (juce::int64) (delayMs + 250) * 1000; // délai réseau + période de cette minuterie (100 ms) + marge
        bool scheduled = false;
        if (pos < ctx.loop.endUs && pos >= ctx.loop.endUs - leadUs)
            scheduled = nodes.transportLoop (ctx.loop.endUs, ctx.loop.startUs, delayMs);
        if (! scheduled && pos >= ctx.loop.endUs - delayMs * 1000 && pos < ctx.loop.endUs + 1000000)
            nodes.transportSeek (ctx.loop.startUs, delayMs); // raccord manqué (boucle très courte, minuterie en retard)
    }

    // sauvegarde automatique toutes les 5 s si quelque chose a changé
    if (++autosaveTicks >= 50)
    {
        autosaveTicks = 0;
        if (nodes.consumeDirty())
            saveSession();
    }
}

void MainComponent::requestRename (const juce::String& mac)
{
    juce::String current;
    for (auto& n : nodes.snapshot())
        if (n.mac == mac)
            current = n.displayName();
    MapaDialog::input (this, "Renommer l’oiseau"_u8, {}, "Nom", current, "Renommer", [this, mac] (const juce::String& name) {
        if (name.isNotEmpty()) nodes.setName (mac, name);
    });
}

bool MainComponent::keyPressed (const juce::KeyPress& k)
{
    if (k == juce::KeyPress::spaceKey)
    {
        if (nodes.isPlaying()) nodes.transportPause (10);
        else nodes.transportPlay (nodes.suggestedStartDelayMs());
        return true;
    }
    if (k == juce::KeyPress::homeKey)
    {
        nodes.transportSeek (0, nodes.suggestedStartDelayMs()); // ⏮ : retour au début
        return true;
    }
    if (k == juce::KeyPress (juce::KeyPress::escapeKey, juce::ModifierKeys::shiftModifier, 0))
    {
        nodes.transportStop (300); // ⇧Échap : arrêt et retour au début
        return true;
    }
    if (k == juce::KeyPress::returnKey)
    {
        cues.go(); // GO : cue suivante
        return true;
    }
    if (k == juce::KeyPress::tabKey && guidedIndex >= 0)
    {
        guidedLearnStep (guidedIndex + 1); // passer ce paramètre
        return true;
    }
    if (k.getModifiers().isCommandDown() && (k.isKeyCode (juce::KeyPress::leftKey) || k.isKeyCode (juce::KeyPress::rightKey)))
    {
        selectRelative (k.isKeyCode (juce::KeyPress::leftKey) ? -1 : 1);
        return true;
    }
    if (k == juce::KeyPress::escapeKey)
    {
        if (guidedIndex >= 0) stopGuidedLearn (false);
        else if (midi.learningTarget()) midi.cancelLearn();
        else { nodes.transportPause (300); header.flashStop(); } // pause d'urgence : position gardée (C2)
        return true;
    }
    if (k == juce::KeyPress ('s', juce::ModifierKeys::commandModifier, 0))
    {
        if(saveSession())nodes.log ("Session enregistrée"_u8);
        return true;
    }
    if (! k.getModifiers().isAnyModifierKeyDown() && (k.getTextCharacter() == 'm' || k.getTextCharacter() == 'M'))
    {
        midi.setMapMode (! midi.mapMode()); // mode Map : tous les contrôles affectables en ambre avec leur CC
        repaint();
        return true;
    }
    return false;
}

void MainComponent::paint (juce::Graphics& g) { g.fillAll (kBg); }

void MainComponent::resized()
{
    auto r = getLocalBounds();
    header.setBounds (r.removeFromTop (kHeaderH));
    master.setBounds (r.removeFromRight (kMasterW));
    logStrip.setExpanded (showLog);
    logStrip.setBounds (r.removeFromBottom (kStatusH + 2));
    logView.setVisible (showLog);
    if (showLog) logView.setBounds (r.removeFromBottom (kLogH).reduced (kGap, 4));
    tabs.setBounds (r);
}

void MainComponent::showInfo (const juce::String& title, const juce::String& text) { MapaDialog::info (this, title, text); }

namespace
{
juce::PopupMenu::Item withShortcut (int id, const juce::String& text, const juce::String& shortcut, bool enabled = true, bool ticked = false)
{
    juce::PopupMenu::Item item (text);
    item.itemID = id;
    item.shortcutKeyDescription = shortcut;
    item.isEnabled = enabled;
    item.isTicked = ticked;
    return item;
}
} // namespace

void MainComponent::showSessionMenu (juce::Button& anchor)
{
    juce::PopupMenu m;
    m.addItem (withShortcut (1, "Enregistrer", "⌘S"_u8));
    m.addItem (2, "Enregistrer sous…"_u8);
    m.addSeparator();
    m.addItem (3, "Ouvrir…"_u8);
    m.addItem (4, "Nouvelle session…"_u8);
    m.addSeparator();
    m.addItem (5, "Afficher dans le Finder");
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&anchor), [safe = juce::Component::SafePointer<MainComponent> (this)] (int choice) {
        if (! safe) return;
        if (choice == 1) { if (safe->saveSession()) safe->nodes.log ("Session enregistrée"_u8); else safe->showInfo ("Enregistrement impossible", "Vérifiez le dossier de la session."_u8); }
        if (choice == 2) safe->chooseSession (true);
        if (choice == 3) safe->chooseSession (false);
        if (choice == 4) safe->chooseSession (true, true);
        if (choice == 5) safe->currentSession.revealToUser();
    });
}
void MainComponent::chooseSession(bool saveAs,bool createNew)
{
    if ((!saveAs||createNew) && files.isBusy()) {showInfo("Transfert en cours","Attendre la fin de la synchronisation avant de changer de session.");return;}
    sessionChooser=std::make_unique<juce::FileChooser>(createNew?"Nouvelle session" : saveAs?"Enregistrer la session sous…"_u8:"Ouvrir une session",currentSession,"*.json");
    const int flags=saveAs ? juce::FileBrowserComponent::saveMode|juce::FileBrowserComponent::canSelectFiles|juce::FileBrowserComponent::warnAboutOverwriting
                          : juce::FileBrowserComponent::openMode|juce::FileBrowserComponent::canSelectFiles;
    sessionChooser->launchAsync(flags,[safe=juce::Component::SafePointer<MainComponent>(this),saveAs,createNew](const juce::FileChooser& chooser){
        if(!safe)return;auto file=chooser.getResult();if(file==juce::File())return;if(saveAs)file=file.withFileExtension("json");
        if((!saveAs||createNew)&&!safe->saveSession()){safe->showInfo("Session actuelle non enregistrée"_u8,"Impossible de changer de session avant sa sauvegarde."_u8);return;}
        bool ok=false;
        if(createNew) {
            if(file==safe->currentSession){safe->showInfo("Nouvelle session","Choisir un autre fichier pour conserver la session actuelle.");return;}
            juce::TemporaryFile tmp(file);
            ok=tmp.getFile().replaceWithText(R"({"format":"mapa-session","version":1,"nodes":[],"midi":[],"library":[],"cues":[],"masterDb":0,"roomW":20,"roomH":14})")&&tmp.overwriteTargetFileWithTemporary();
            if(ok)ok=ProjectStore::load(file,safe->nodes,safe->midi,safe->room,safe->files,safe->cues,&safe->montage,&safe->spatial);
        } else if(saveAs)ok=ProjectStore::save(file,safe->nodes,safe->midi,safe->room,safe->files,safe->cues,&safe->montage,&safe->spatial);
        else ok=ProjectStore::load(file,safe->nodes,safe->midi,safe->room,safe->files,safe->cues,&safe->montage,&safe->spatial);
        if(!ok){safe->showInfo("Session","Impossible de lire ou d’écrire cette session. La session actuelle reste ouverte."_u8);return;}
        safe->currentSession=file;sessionPrefs().setValue("currentSession",file.getFullPathName());safe->header.setSessionName(file.getFileNameWithoutExtension());
        if(!saveAs||createNew){safe->ctx.selectedMac={};safe->restoreEffectsPanelState();}
        safe->nodes.log("Session « "_u8+file.getFileNameWithoutExtension()+" »"_u8); safe->nodes.detail("Session : "+file.getFullPathName());
    });
}
void MainComponent::showMidiMenu (juce::Button& anchor)
{
    juce::PopupMenu m;
    const auto devices = midi.openDeviceNames();
    m.addSectionHeader (devices.isEmpty() ? "Aucune entrée MIDI"_u8 : "Entrée MIDI : "_u8 + devices.joinIntoString (", "));
    m.addItem (6, guidedIndex >= 0 ? "Arrêter l’affectation guidée"_u8 : "Affecter mon contrôleur…"_u8);
    m.addItem (withShortcut (5, "Mode Map", "M", true, midi.mapMode()));
    m.addItem (withShortcut (1, "Annuler le MIDI learn", "Échap"_u8, midi.learningTarget().has_value()));
    m.addSeparator();
    m.addSectionHeader ("Sélection par MIDI"_u8);
    const MidiLearn::Target prev { MidiLearn::Target::SelectPrev, {} }, next { MidiLearn::Target::SelectNext, {} };
    auto suffix = [this] (const MidiLearn::Target& t) { const auto d = midi.describe (t); return d.isNotEmpty() ? "  [" + d + "]" : juce::String(); };
    m.addItem (3, "Oiseau précédent…"_u8 + suffix (prev));
    m.addItem (4, "Oiseau suivant…"_u8 + suffix (next));
    m.addSeparator();
    m.addItem (2, "Aide MIDI…"_u8);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&anchor), [safe = juce::Component::SafePointer<MainComponent> (this), prev, next] (int choice) {
        if (! safe) return;
        if (choice == 1) safe->midi.cancelLearn();
        if (choice == 2) safe->showMidiHelp();
        if (choice == 3) safe->midi.startLearn (prev);
        if (choice == 4) safe->midi.startLearn (next);
        if (choice == 5) safe->midi.setMapMode (! safe->midi.mapMode());
        if (choice == 6) { if (safe->guidedIndex >= 0) safe->stopGuidedLearn (false); else safe->startGuidedLearn(); }
    });
}

void MainComponent::startGuidedLearn()
{
    using K = MidiLearn::Target;
    const auto fx = [] (int id, const juce::String& label) { return std::pair<K, juce::String> { { K::FxParameter, {}, id }, label }; };
    // huit potards ou faders (le format courant des contrôleurs), puis deux boutons pour changer d'oiseau
    guidedSteps = { { { K::NodeGain, {} }, "Gain" },
                    fx (FxParameters::Hpf, "Coupe-bas"), fx (FxParameters::Lpf, "Coupe-haut"),
                    fx (FxParameters::Mix, "Écho · dosage"_u8), fx (FxParameters::DelayTime, "Écho · temps"_u8),
                    fx (FxParameters::ReverbMix, "Réverb · dosage"_u8), fx (FxParameters::Decay, "Réverb · durée"_u8),
                    fx (FxParameters::Ceiling, "Limiteur · plafond"),
                    { { K::SelectPrev, {} }, "Oiseau précédent (bouton)"_u8 }, { { K::SelectNext, {} }, "Oiseau suivant (bouton)"_u8 } };
    midi.setMapMode (false);
    nodes.log ("MIDI : affectation guidée, actionnez les contrôles dans l’ordre (Tab : passer, Échap : arrêter)"_u8);
    guidedLearnStep (0);
}

void MainComponent::guidedLearnStep (int index)
{
    if (index >= (int) guidedSteps.size()) { stopGuidedLearn (true); return; }
    guidedIndex = index;
    const auto& step = guidedSteps[(size_t) index];
    ctx.guidedLearnText = "Affectation guidée "_u8 + juce::String (index + 1) + "/" + juce::String ((int) guidedSteps.size())
                          + " : actionnez le contrôle pour « "_u8 + step.second + " » · Tab : passer · Échap : arrêter"_u8;
    midi.startLearn (step.first, index > 0); // le potard qu'on vient de tourner envoie encore : il n'est pas pris pour le suivant
}

void MainComponent::stopGuidedLearn (bool finished)
{
    if (guidedIndex < 0) return;
    guidedIndex = -1;
    ctx.guidedLearnText = {};
    midi.cancelLearn();
    nodes.log (finished ? "MIDI : affectation guidée terminée ; les contrôles pilotent l’oiseau sélectionné"_u8 : "MIDI : affectation guidée arrêtée"_u8);
}

void MainComponent::showHelpMenu (juce::Button& anchor)
{
    juce::PopupMenu m;
    m.addItem (1, "Raccourcis clavier…"_u8);
    m.addItem (2, "Aide MIDI…"_u8);
    m.addSeparator();
    m.addItem (3, "Afficher le journal", true, showLog);
    m.addSeparator();
    m.addItem (4, updateMenuText());
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&anchor), [safe = juce::Component::SafePointer<MainComponent> (this)] (int choice) {
        if (! safe) return;
        if (choice == 1) safe->showShortcutsHelp();
        if (choice == 2) safe->showMidiHelp();
        if (choice == 3) { safe->showLog = ! safe->showLog; safe->resized(); }
        if (choice == 4) safe->showUpdateDialog();
    });
}

juce::String MainComponent::updateMenuText() const
{
    auto* up = AppUpdater::getInstance();
    switch (up->state())
    {
        case AppUpdater::State::updateAvailable: return "Mettre à jour vers la version "_u8 + up->latestVersion() + "…"_u8;
        case AppUpdater::State::downloading:
        case AppUpdater::State::installing: return "Mise à jour en cours…"_u8;
        case AppUpdater::State::readyToRestart: return "Redémarrer pour terminer la mise à jour…"_u8;
        case AppUpdater::State::idle:
        case AppUpdater::State::checking:
        case AppUpdater::State::upToDate:
        case AppUpdater::State::failed: break;
    }
    return "Rechercher une mise à jour…"_u8;
}

void MainComponent::showUpdateDialog()
{
    UpdateDialog::show (this, [safe = juce::Component::SafePointer<MainComponent> (this)] { if (safe) safe->restartForUpdate(); });
}

void MainComponent::restartForUpdate()
{
    if (nodes.isPlaying())
    {
        showInfo ("Lecture en cours", "MAPA Master ne redémarre jamais pendant une lecture. Arrêtez-la puis redémarrez ; "
                                      "la nouvelle version est installée et servira aussi au prochain lancement."_u8);
        return;
    }
    requestQuit ([safe = juce::Component::SafePointer<MainComponent> (this)] {
        if (! safe) return;
        if (! safe->saveSession())
        {
            safe->showInfo ("Session non enregistrée"_u8, "Redémarrage annulé : la session n’a pas pu être enregistrée. Vérifiez son dossier."_u8);
            return;
        }
        if (! AppUpdater::getInstance()->launchRelauncher())
        {
            safe->showInfo ("Redémarrage impossible"_u8, AppUpdater::getInstance()->errorMessage());
            return;
        }
        safe->nodes.log ("Mise à jour : redémarrage de MAPA Master"_u8);
        juce::JUCEApplication::getInstance()->quit();
    });
}

void MainComponent::showShortcutsHelp()
{
    auto& d = MapaDialog::create (this, "Raccourcis clavier"_u8);
    d.setWidth (560);
    d.addParagraph ("Fenêtre principale"_u8,
                    "Espace : lecture / pause (position gardée)\n"
                    "Entrée : GO (cue suivante)\n"
                    "Échap : annule le MIDI learn, sinon pause d’urgence (fondu 0,3 s, position gardée)\n"
                    "⇧Échap : arrêt et retour au début\n"
                    "Origine : retour au début\n"
                    "⌘S : enregistrer la session\n"
                    "M : mode Map (affectations MIDI)\n"
                    "⌘← ⌘→ : oiseau précédent / suivant\n"
                    "Suppr : retirer le fichier sélectionné de la bibliothèque\n"
                    "⌘Q : quitter (confirmation si une lecture est en cours)"_u8);
    d.addParagraph ("Panneau Effets (sous le mixer)"_u8,
                    "1 à 4 : module courant · B : module ON / OFF · ⌘B : chaîne\n"
                    "⌘C ⌘V : copier / coller le module courant\n"
                    "Tab : contrôle suivant · flèches : régler (Maj : pas fin) · Entrée : saisir une valeur"_u8);
    d.addParagraph ("Souris"_u8,
                    "Clic droit sur un fader, un bouton, une barre ou une poignée : MIDI learn\n"
                    "Clic sur une tranche du mixer : la sélectionner, ses effets s’affichent dessous\n"
                    "Poignées des effets : glisser, molette (Maj : pas fin), double-clic : défaut\n"
                    "Double-clic sur un oiseau du plan : identifier · double-clic sur un fader : 0 dB\n"
                    "Molette sur un oiseau du plan : gain par pas de 0,5 dB\n"
                    "Montage : ⌘ ou ⌥ en glissant un clip : le copier (⌘D : copie juste après)\n"
                    "Clic droit sur un oiseau (plan, mixer, onglet Oiseaux) : menu de l’oiseau"_u8);
    d.addButton ("Fermer", 0, true);
    d.show();
}

void MainComponent::showMidiHelp()
{
    auto& d = MapaDialog::create (this, "Aide MIDI");
    d.setWidth (560);
    d.addParagraph ("Affecter un contrôle"_u8,
                    "Clic droit sur un fader, un bouton (PLAY, STOP, GO, M, S, ON / OFF) ou une barre d’effet, puis « MIDI learn… » : actionnez le contrôleur. "
                    "« Affecter à un CC » permet de choisir le canal et le numéro. Un même CC peut piloter plusieurs paramètres."_u8);
    d.addParagraph ("Portée"_u8,
                    "« Oiseau sélectionné » : le contrôleur suit l’oiseau choisi dans le mixer, le plan, l’onglet Oiseaux, par KEY1 sur la carte ou par MIDI. "
                    "« Cet oiseau seulement » : il reste attaché à l’oiseau. Point ambre plein = oiseau sélectionné, creux = cet oiseau seulement."_u8);
    d.addParagraph ("Boutons et reprise douce"_u8,
                    "Une note bascule à chaque appui ; un CC désactive de 0 à 63 et active de 64 à 127. "
                    "Après un changement d’oiseau, un potentiomètre absolu n’agit qu’une fois revenu sur la valeur courante (« rattraper » dans le panneau Effets)."_u8);
    d.addParagraph ("Affecter mon contrôleur"_u8,
                    "Menu MIDI → « Affecter mon contrôleur… » : actionnez dans l’ordre huit potards ou faders (gain, coupe-bas, coupe-haut, "
                    "écho dosage et temps, réverb dosage et durée, plafond du limiteur) puis deux boutons (oiseau précédent, suivant). "
                    "Ils pilotent ensuite l’oiseau sélectionné, quel qu’il soit. Tab : passer un paramètre, Échap : arrêter."_u8);
    d.addParagraph ("Mode Map et sélection"_u8,
                    "Touche M : tous les contrôles affectables passent en ambre avec leur CC, un clic arme le learn. "
                    "Menu MIDI : oiseau précédent / suivant ; menu d’un oiseau : « Sélectionner par MIDI… ». Les affectations sont enregistrées dans la session."_u8);
    d.addButton ("Fermer", 0, true);
    d.show();
}

void MainComponent::requestQuit (std::function<void()> quit)
{
    if (! nodes.isPlaying()) { if (quit) quit(); return; }
    MapaDialog::confirm (this, "Quitter MAPA Master ?", "Une lecture est en cours : quitter arrête la diffusion sur tous les oiseaux."_u8, "Quitter",
                         [quit] (bool ok) { if (ok && quit) quit(); });
}

void MainComponent::changeListenerCallback (juce::ChangeBroadcaster* source)
{
    if (auto* up = AppUpdater::getInstanceWithoutCreating(); up != nullptr && source == up)
    {
        header.setUpdatePending (up->hasPending());
        const auto s = up->state();
        if (s != lastUpdateState)
        {
            if (s == AppUpdater::State::updateAvailable) nodes.log ("Mise à jour disponible : MAPA Master "_u8 + up->latestVersion() + " (menu Aide)"_u8);
            if (s == AppUpdater::State::readyToRestart) nodes.log ("Mise à jour "_u8 + up->latestVersion() + " installée : redémarrer pour l’utiliser (menu Aide)"_u8);
            lastUpdateState = s;
        }
        return;
    }
    if (source == &spatial) { nodes.markDirty(); return; } // sources spatiales : session à enregistrer
    previewScoresDirty = true; // montage modifié : partitions de la pré-écoute à refaire
}

void MainComponent::followMatrix()
{
    std::vector<const SpatialSource*> matrix;
    for (const auto& s : spatial.sources)
        if (s.mode == SpatialSource::Matrix) matrix.push_back (&s);
    if (matrix.empty()) return;
    const auto birds = nodes.snapshot();
    std::vector<juce::Point<float>> speakers;
    for (const auto& n : birds) speakers.push_back ({ n.x, n.y });
    const auto t = nodes.piecePositionUs();
    const bool moving = nodes.transport().state != NodeManager::Transport::Stop;
    std::vector<std::array<float, MAPA_MATRIX>> gains (birds.size());
    for (auto& g : gains) g.fill (1.0f);
    for (const auto* s : matrix)
    {
        const auto g = Dbap::gains (s->positionAt (moving ? t - s->startUs : 0), speakers, s->rolloffDb, s->blurM);
        const float level = juce::Decibels::decibelsToGain (s->gainDb, -80.0f);
        for (size_t i = 0; i < birds.size(); ++i) gains[i][(size_t) s->matrixChannel] = g[i] * level;
    }
    const double now = juce::Time::getMillisecondCounterHiRes();
    for (size_t i = 0; i < birds.size(); ++i)
    {
        const auto& mac = birds[i].mac;
        auto& last = lastMatrix[mac];
        float diff = 0;
        for (int k = 0; k < MAPA_MATRIX; ++k) diff = juce::jmax (diff, std::abs (last[(size_t) k] - gains[i][(size_t) k]));
        if (diff < 0.005f && now - lastMatrixMs[mac] < 1000.0) continue; // rien de neuf : rafraîchi chaque seconde
        last = gains[i];
        lastMatrixMs[mac] = now;
        nodes.sendMatrix (mac, gains[i]);
        if (ctx.previewMode > 0) preview.setMatrix (mac, gains[i].data());
    }
}

void MainComponent::followStream()
{
    // Voie C : voies d'entrée des sources « Direct » et gains DBAP de chaque oiseau, 30 fois par seconde.
    if (! stream.isRunning()) return;
    const auto live = spatial.liveSources();
    std::array<int, StreamSender::kSources> channels;
    channels.fill (-1);
    for (size_t k = 0; k < live.size(); ++k) channels[k] = live[k]->inputChannel;
    stream.setSourceChannels (channels);
    stream.setMonitor (spatial.monitor, spatial.monitorExtraMs);
    const auto birds = nodes.snapshot();
    std::vector<juce::Point<float>> speakers;
    for (const auto& n : birds) speakers.push_back ({ n.x, n.y });
    const auto t = nodes.piecePositionUs();
    const bool moving = nodes.transport().state != NodeManager::Transport::Stop;
    std::vector<StreamSender::Route> routes;
    const double nowMs = juce::Time::getMillisecondCounterHiRes();
    for (const auto& n : birds)
        if (n.isOnline (nowMs, nodes.timeoutMs()) && ! n.isVirtual() && n.ip.isNotEmpty()) routes.push_back ({ n.mac, n.ip, {} });
    for (size_t k = 0; k < live.size(); ++k)
    {
        const auto* s = live[k];
        const auto g = Dbap::gains (s->positionAt (moving ? t - s->startUs : 0), speakers, s->rolloffDb, s->blurM);
        const float level = juce::Decibels::decibelsToGain (s->gainDb, -80.0f);
        size_t r = 0;
        for (size_t i = 0; i < birds.size(); ++i)
            if (r < routes.size() && routes[r].mac == birds[i].mac) routes[r++].gains[k] = g[i] * level;
    }
    stream.setRoutes (routes);
    if (live.empty()) { stream.stop(); nodes.log ("Direct arrêté : plus aucune source « Direct » sur le plan"_u8); }
}

void MainComponent::followPreview()
{
    // Pré-écoute du montage : partitions et lecteurs de chaque oiseau, transport recopié depuis celui des oiseaux.
    if (ctx.previewMode == 0)
    {
        if (previewModeSeen != 0) preview.transport (MAPA_TRANSPORT_STOP, 0, 50);
        previewModeSeen = 0;
        return;
    }
    if (previewModeSeen == 0) { previewScoresDirty = true; previewRev = -1; }
    previewModeSeen = ctx.previewMode;
    preview.setSolo (ctx.previewMode == 2 ? ctx.selectedMac : juce::String());
    if (previewScoresDirty)
    {
        previewScoresDirty = false;
        for (const auto& [role, c] : montage.compiled())
            preview.setScore (role, c.clips, c.holds, juce::jmin (c.peak, Montage::kVoices));
        for (const auto& n : nodes.snapshot())
            preview.setPlayers (n.mac, n.players);
    }
    const auto t = nodes.transport();
    if (t.rev == previewRev) return;
    // départ ou raccord de boucle daté : appliqué à sa date, comme sur les oiseaux
    if (t.state == NodeManager::Transport::Play && t.tMaster > MasterClock::nowUs()) return;
    previewRev = t.rev;
    const auto st = (int) t.state;
    preview.transport (st, st == MAPA_TRANSPORT_PLAY ? nodes.piecePositionUs() : t.posUs, juce::jmax (10, t.fadeMs));
}
