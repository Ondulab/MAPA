#pragma once

#include <JuceHeader.h>

#include "core/AppContext.h"
#include "core/Text.h"
#include "montage/Montage.h"

/**
 * Onglet Montage (plan 0.3, lot 3) : une timeline pour toute la salle, inspirée
 * de Reaper et d'Ardour. Pistes groupées par oiseau (pic de voix affiché),
 * clips à forme d'onde déplaçables entre pistes et oiseaux. Prises comme dans
 * Reaper : coins hauts = fondus (clic droit = courbe), bords dans la moitié
 * basse = rognage, ligne horizontale = gain (double-clic : 0 dB), valeur affichée
 * près du pointeur pendant le geste ; ⌘ ou ⌥ en glissant un clip = le copier
 * (l'original reste en place, la copie est sélectionnée). Magnétisme (grille, marqueurs, bords voisins),
 * marqueurs et points d'arrêt sur la règle, boucle de répétition (glisser sur la
 * règle = plage, bords déplaçables ; clic simple = lecture ici), clips absents de
 * la SD hachurés, volet de droite pour le clip sélectionné (replié par un clic
 * dans le vide), annuler / rétablir. Un geste qui
 * ferait dépasser le budget de voix d'un oiseau est refusé, avec sa date.
 * Mode Spectacle : lecture seule (la règle déplace toujours la lecture).
 *
 * Clavier (timeline active) : Suppr = supprimer, S = découper à la tête de
 * lecture, ⌘D = dupliquer, ⌘Z / ⇧⌘Z = annuler / rétablir, ⇧M = marqueur,
 * ⇧H = point d'arrêt, + / − = zoom.
 */
class MontageView : public juce::Component, public juce::FileDragAndDropTarget, private juce::Timer,
                    private juce::ChangeListener
{
public:
    MontageView (AppContext&, Montage&);
    ~MontageView() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    bool isInterestedInFileDrag (const juce::StringArray& files) override;
    void filesDropped (const juce::StringArray& files, int x, int y) override;

private:
    class Timeline;
    class Inspector;
    void timerCallback() override;
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void setStatus (const juce::String& text, bool error = false);
    /** Sélectionne un clip (0 = aucun) et ouvre ou replie le volet de droite. */
    void selectClip (uint32_t id);

    AppContext& ctx;
    Montage& montage;
    std::unique_ptr<Timeline> timeline;
    std::unique_ptr<Inspector> inspector;
    juce::ComboBox gridBox, headphonesBox;
    juce::ToggleButton snapButton { "Magnétisme"_u8 }, loopButton { "Boucle"_u8 };
    juce::TextButton zoomOut { "−"_u8 }, zoomIn { "+" }, addTrack { "+ Piste"_u8 }, markerButton { "+ Marqueur"_u8 },
        holdButton { "+ Point d'arrêt"_u8 }, undoButton { "Annuler" }, redoButton { "Rétablir"_u8 };
    juce::String status;
    bool statusError = false;
    double statusUntilMs = 0;
};
