#pragma once

#include <JuceHeader.h>

#include "core/AppContext.h"

/**
 * Onglet Lecteurs (plan 0.3, lot 2) : une ligne par oiseau, une case par lecteur
 * (8). La case montre l'état remonté par l'oiseau (/mapa/voices), la position et
 * les réglages actifs ; le carré de gauche déclenche (appui / relâchement), le
 * reste sélectionne. À droite, l'éditeur du lecteur sélectionné : forme d'onde
 * avec poignées d'entrée, de sortie et de boucle, mode, départ, gain, vitesse
 * (hauteur liée), fondus, groupe exclusif. Glisser un fichier sur une case
 * l'ajoute à la bibliothèque et le charge. Clic droit : menu du lecteur.
 */
class PlayersView : public juce::Component, public juce::FileDragAndDropTarget, private juce::Timer
{
public:
    explicit PlayersView (AppContext&);
    ~PlayersView() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    bool isInterestedInFileDrag (const juce::StringArray& files) override;
    void filesDropped (const juce::StringArray& files, int x, int y) override;

    /** Cellule sous un point du composant ({mac, slot}), slot -1 si aucune. */
    std::pair<juce::String, int> cellAt (juce::Point<int> p) const;

private:
    class Grid;
    class Editor;
    void timerCallback() override;
    void select (const juce::String& mac, int slot);

    AppContext& ctx;
    std::unique_ptr<Grid> grid;
    std::unique_ptr<Editor> editor;
    juce::Viewport viewport;
    juce::String selMac;
    int selSlot = -1;
};
