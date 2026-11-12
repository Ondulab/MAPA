#pragma once

#include <JuceHeader.h>

#include "core/AppContext.h"
#include "midi/MidiLearn.h"
#include "nodes/NodeManager.h"
#include "project/ProjectStore.h"
#include "ui/CuesView.h"
#include "ui/FilesView.h"
#include "ui/HeaderBar.h"
#include "ui/MapaTheme.h"
#include "ui/MixerView.h"
#include "ui/NodesView.h"
#include "ui/PlanView.h"

class MainComponent : public juce::Component, private juce::Timer
{
public:
    MainComponent();
    ~MainComponent() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;

    void saveSession();

private:
    void timerCallback() override;
    void requestRename (const juce::String& mac);
    void handleMidi (const MidiLearn::Target& t, float norm);

    MapaTheme::LookAndFeel lnf;
    NodeManager nodes;
    MidiLearn midi;
    RoomSettings room;
    FileSyncService files { nodes };
    CueList cues { nodes };
    AppContext ctx { nodes, midi, room, files, cues, {} };

    HeaderBar header { ctx };
    juce::TabbedComponent tabs { juce::TabbedButtonBar::TabsAtTop };
    juce::TextEditor logView;
    juce::TooltipWindow tooltips { this, 600 };

    int autosaveTicks = 0;
    std::unique_ptr<juce::AlertWindow> renameDialog;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainComponent)
};
