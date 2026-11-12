#include "MainComponent.h"
#include "core/Text.h"

extern "C" {
#include "mapa_protocol.h"
}

using namespace MapaTheme;

MainComponent::MainComponent()
{
    setLookAndFeel (&lnf);
    juce::LookAndFeel::setDefaultLookAndFeel (&lnf);

    ProjectStore::load (ProjectStore::defaultFile(), nodes, midi, room, files, cues);
    nodes.start (MAPA_PORT_MASTER_CTRL);

    header.onPlay = [this] { nodes.playAll (MAPA_DEFAULT_START_DELAY_MS); };
    header.onStop = [this] { nodes.stopAll (300); };
    addAndMakeVisible (header);

    auto* plan = new PlanView (ctx);
    auto* nodesView = new NodesView (ctx);
    plan->onRenameRequest = [this] (const juce::String& mac) { requestRename (mac); };
    nodesView->onRenameRequest = plan->onRenameRequest;
    tabs.addTab ("Plan", kBg, plan, true);
    tabs.addTab ("Mixer", kBg, new MixerView (ctx), true);
    tabs.addTab ("Cues", kBg, new CuesView (ctx), true);
    tabs.addTab ("Fichiers", kBg, new FilesView (ctx), true);
    tabs.addTab (juce::CharPointer_UTF8 ("Nœuds"), kBg, nodesView, true);
    tabs.setTabBarDepth (30);
    tabs.setOutline (0);
    addAndMakeVisible (tabs);

    logView.setMultiLine (true);
    logView.setReadOnly (true);
    logView.setScrollbarsShown (true);
    logView.setFont (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 11.5f, juce::Font::plain));
    logView.setColour (juce::TextEditor::backgroundColourId, kSurface);
    addAndMakeVisible (logView);

    midi.onControl = [this] (const MidiLearn::Target& t, float norm) { handleMidi (t, norm); };
    midi.onMappingChanged = [this] { nodes.log ("MIDI : affectation enregistrée"_u8); saveSession(); };
    nodes.onKey = [this] (const juce::String& mac, int key, bool pressed) {
        if (pressed && key == 1)
            ctx.selectedMac = mac; // KEY1 sur la carte : la sélectionne dans l'app
    };

    setWantsKeyboardFocus (true);
    setSize (1280, 820);
    startTimerHz (10);
}

MainComponent::~MainComponent()
{
    saveSession();
    nodes.stop();
    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
    setLookAndFeel (nullptr);
}

void MainComponent::saveSession()
{
    if (! ProjectStore::save (ProjectStore::defaultFile(), nodes, midi, room, files, cues))
        nodes.log ("ERREUR : impossible d'enregistrer " + ProjectStore::defaultFile().getFullPathName());
}

void MainComponent::handleMidi (const MidiLearn::Target& t, float norm)
{
    const auto db = (float) faderRange().convertFrom0to1 ((double) norm);
    switch (t.kind)
    {
        case MidiLearn::Target::NodeGain: nodes.setGainDb (t.mac, db, AppContext::kGainRampMs); break;
        case MidiLearn::Target::MasterGain: nodes.setMasterDb (db); break;
        case MidiLearn::Target::Play: nodes.playAll (MAPA_DEFAULT_START_DELAY_MS); break;
        case MidiLearn::Target::Stop: nodes.stopAll (300); break;
        case MidiLearn::Target::Go: cues.go(); break;
    }
}

void MainComponent::timerCallback()
{
    const auto lines = nodes.drainLog();
    if (! lines.isEmpty())
    {
        logView.moveCaretToEnd();
        logView.insertTextAtCaret (lines.joinIntoString ("\n") + "\n");
        if (logView.getTotalNumChars() > 60000)
            logView.setText (logView.getText().getLastCharacters (40000), false);
        logView.moveCaretToEnd();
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

    renameDialog = std::make_unique<juce::AlertWindow> (juce::CharPointer_UTF8 ("Renommer le nœud"), mac,
                                                        juce::MessageBoxIconType::NoIcon, this);
    renameDialog->addTextEditor ("name", current, "Nom");
    renameDialog->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
    renameDialog->addButton ("Annuler", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    renameDialog->enterModalState (true, juce::ModalCallbackFunction::create ([this, mac] (int r) {
        if (r == 1 && renameDialog != nullptr)
        {
            const auto name = renameDialog->getTextEditorContents ("name").trim();
            if (name.isNotEmpty())
                nodes.setName (mac, name);
        }
        renameDialog.reset();
    }));
}

bool MainComponent::keyPressed (const juce::KeyPress& k)
{
    if (k == juce::KeyPress::spaceKey)
    {
        if (nodes.isPlaying()) nodes.stopAll (300);
        else nodes.playAll (MAPA_DEFAULT_START_DELAY_MS);
        return true;
    }
    if (k == juce::KeyPress::returnKey)
    {
        cues.go(); // GO : cue suivante
        return true;
    }
    if (k == juce::KeyPress::escapeKey)
    {
        if (midi.learningTarget()) midi.cancelLearn();
        else nodes.stopAll (300);
        return true;
    }
    if (k == juce::KeyPress ('s', juce::ModifierKeys::commandModifier, 0))
    {
        saveSession();
        nodes.log ("Session enregistrée : "_u8 + ProjectStore::defaultFile().getFullPathName());
        return true;
    }
    return false;
}

void MainComponent::paint (juce::Graphics& g) { g.fillAll (kBg); }

void MainComponent::resized()
{
    auto r = getLocalBounds();
    header.setBounds (r.removeFromTop (56));
    logView.setBounds (r.removeFromBottom (110).reduced (6, 4));
    tabs.setBounds (r);
}
