#pragma once

#include <JuceHeader.h>

#include "cues/CueList.h"
#include "files/FileSyncService.h"
#include "midi/MidiLearn.h"
#include "nodes/NodeManager.h"
#include "project/ProjectStore.h"

/** Ce que partagent les vues : modèles + sélection courante (thread message). */
struct AppContext
{
    NodeManager& nodes;
    MidiLearn& midi;
    RoomSettings& room;
    FileSyncService& files;
    CueList& cues;
    juce::String selectedMac;

    /** Rampe (ms) appliquée côté nœud aux changements de gain venant de l'UI/MIDI. */
    static constexpr int kGainRampMs = 40;
};
