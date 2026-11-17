#pragma once

#include <JuceHeader.h>
#include "nodes/FxSettings.h"

class NodeManager;
class MidiLearn;
class FileSyncService;
class CueList;
class Montage;
class SpatialScene;

/**
 * Session MAPA en JSON : nœuds connus (nom, couleur, position, gain, fichier),
 * gain maître, taille de la salle, mapping MIDI.
 * Emplacement par défaut : ~/Library/Application Support/MAPA/session.json
 */
struct RoomSettings
{
    float widthM = 20.0f;
    float heightM = 14.0f;
    // Panneau Effets sous le mixer : module courant (0 égaliseur … 3 limiteur) et panneau déplié.
    int fxColumn = 0;
    bool fxPanelOpen = true;
    // Préréglages d'effets (par module ou chaîne entière), propres à la session.
    std::vector<FxSettings::Preset> fxPresets;
};

namespace ProjectStore
{
juce::File defaultFile();
bool save (const juce::File& f, NodeManager& nodes, const MidiLearn& midi, const RoomSettings& room,
          const FileSyncService& files, const CueList& cues, const Montage* montage = nullptr,
          const SpatialScene* spatial = nullptr);
bool load (const juce::File& f, NodeManager& nodes, MidiLearn& midi, RoomSettings& room, FileSyncService& files,
           CueList& cues, Montage* montage = nullptr, SpatialScene* spatial = nullptr);
} // namespace ProjectStore
