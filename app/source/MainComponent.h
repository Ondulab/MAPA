#pragma once

#include <JuceHeader.h>

#include "core/AppContext.h"
#include "midi/MidiLearn.h"
#include "nodes/NodeManager.h"
#include "project/ProjectStore.h"
#include "ui/CuesView.h"
#include "ui/HeaderBar.h"
#include "ui/MapaTheme.h"
#include "ui/MapaDialog.h"
#include "ui/LogStrip.h"
#include "ui/MixerView.h"
#include "ui/NodesView.h"
#include "ui/PlanView.h"
#include "montage/Montage.h"
#include "spatial/Spatial.h"
#include "stream/StreamSender.h"
#include "update/AppUpdater.h"
#include "ui/MasterStrip.h"
#include "midi/MidiScope.h"

class MainComponent : public juce::Component, private juce::Timer, private juce::ChangeListener
{
public:
    MainComponent();
    ~MainComponent() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;

    bool saveSession();
    /** Quitter : demande confirmation si une lecture est en cours, puis appelle `quit`. */
    void requestQuit (std::function<void()> quit);

private:
    void timerCallback() override;
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void requestRename (const juce::String& mac);
    void handleMidi (const MidiLearn::Target& t, float norm);
    void selectRelative (int delta);
    void showSessionMenu (juce::Button& anchor);
    void chooseSession (bool saveAs, bool createNew = false);
    void showMidiMenu (juce::Button& anchor);
    void showHelpMenu (juce::Button& anchor);
    /** Mise à jour de l'app : boîte, libellé du menu selon l'état, redémarrage sûr (jamais pendant une lecture). */
    void showUpdateDialog();
    juce::String updateMenuText() const;
    void restartForUpdate();
    void showShortcutsHelp();
    void showMidiHelp();
    void showInfo (const juce::String&, const juce::String&);
    // affectation guidée : on actionne les contrôles du contrôleur dans l'ordre, chacun pilote ensuite l'oiseau sélectionné
    void startGuidedLearn();
    void guidedLearnStep (int index);
    void stopGuidedLearn (bool finished);
    std::vector<std::pair<MidiLearn::Target, juce::String>> guidedSteps;
    int guidedIndex = -1;

    MapaTheme::LookAndFeel lnf;
    NodeManager nodes;
    MidiLearn midi;
    RoomSettings room;
    FileSyncService files { nodes };
    CueList cues { nodes };
    Montage montage;          // avant DocSync : son fil demande les partitions au montage
    SpatialScene spatial;     // sources spatiales (plan 0.3, lot 5)
    DocSync docs { nodes };
    PreviewEngine preview { files };
    StreamSender stream;      // diffusion en direct (voie C)
    AppContext ctx { nodes, midi, room, files, cues, docs, preview };

    HeaderBar header { ctx };
    MasterStrip master { ctx };
    juce::TabbedComponent tabs { juce::TabbedButtonBar::TabsAtTop };
    juce::TextEditor logView;
    LogStrip logStrip;
    juce::TooltipWindow tooltips { nullptr, 600 }; // au niveau du bureau : visible aussi au-dessus des boîtes de dialogue

    int autosaveTicks = 0;
    int32_t previewRev = -1;      // dernier état de transport recopié vers la pré-écoute
    int previewModeSeen = 0;
    bool previewScoresDirty = true;
    void followPreview();
    // matrice de gains (voie B) : 30 envois par seconde au plus, seulement ce qui change
    void followMatrix();
    void followStream();
    struct MatrixTimer : juce::Timer { std::function<void()> tick; void timerCallback() override { tick(); } } matrixTimer;
    std::map<juce::String, std::array<float, MAPA_MATRIX>> lastMatrix;
    std::map<juce::String, double> lastMatrixMs;
    MidiScope::SoftTakeover takeover;
    MixerView* mixer = nullptr; // possédé par les onglets ; le panneau Effets vit sous les tranches
    void storeEffectsPanelState();
    void restoreEffectsPanelState();
    std::unique_ptr<juce::FileChooser> sessionChooser;
    juce::File currentSession;
    bool showLog = false; // journal replié par défaut : une ligne, clic pour ouvrir
    bool saveFailed = false;
    AppUpdater::State lastUpdateState = AppUpdater::State::idle;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainComponent)
};
