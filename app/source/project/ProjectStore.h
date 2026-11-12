#pragma once

#include <JuceHeader.h>

class NodeManager;
class MidiLearn;
class FileSyncService;
class CueList;

/**
 * Session MAPA en JSON : nœuds connus (nom, couleur, position, gain, fichier),
 * gain maître, taille de la salle, mapping MIDI.
 * Emplacement par défaut : ~/Library/Application Support/MAPA/session.json
 */
struct RoomSettings
{
    float widthM = 20.0f;
    float heightM = 14.0f;
};

namespace ProjectStore
{
juce::File defaultFile();
bool save (const juce::File& f, NodeManager& nodes, const MidiLearn& midi, const RoomSettings& room,
          const FileSyncService& files, const CueList& cues);
bool load (const juce::File& f, NodeManager& nodes, MidiLearn& midi, RoomSettings& room, FileSyncService& files,
           CueList& cues);
} // namespace ProjectStore
