#pragma once
#include <JuceHeader.h>
#include "core/AppContext.h"
#include "ui/MidiControls.h"
#include "ui/TransportIcons.h"

/**
 * En-tête (kHeaderH) : identité (logo, version), transport (⏮ ▶ ❚❚ ■, position de la pièce, état), outils (Session, MIDI, Aide,
 * À propos), puis la ligne d'état (oiseaux en ligne · MIDI · cue suivante) ou une bannière persistante.
 */
class HeaderBar : public juce::Component, private juce::Timer
{
public:
    explicit HeaderBar (AppContext&);
    void paint (juce::Graphics&) override;
    void paintOverChildren (juce::Graphics&) override;
    void resized() override;
    void setSessionName (const juce::String& name);
    /** Heure du dernier enregistrement, montrée dans l'infobulle du bouton Session. */
    void setSessionSaved (juce::Time when);
    /** Bannière persistante à la place de la ligne d'état (texte vide : aucune). */
    void setBanner (const juce::String& text, juce::Colour colour);
    /** Pause d'urgence au clavier (Échap) : le bouton clignote 300 ms pour que la cause soit visible. */
    void flashStop();
    /** Pastille sur le bouton Aide : une mise à jour de l'app est disponible ou attend un redémarrage. */
    void setUpdatePending (bool pending);
    std::function<void()> onPlay, onStop, onPause, onRewind;
    /** Bouton « Prêt à jouer · n/m » : ouvre le panneau (ancré sous le bouton). */
    std::function<void (juce::Button&)> onReadiness;
    /** Menus de l'en-tête : le bouton est passé pour ancrer le menu sous lui. */
    std::function<void (juce::Button&)> onSessionMenu, onMidiMenu, onHelpMenu, onAboutMenu;

private:
    void timerCallback() override;
    AppContext& ctx;
    TransportButton rewindButton { TransportIcons::Icon::Rewind, "Retour au début"_u8 },
                    playButton { TransportIcons::Icon::Play, "Lecture"_u8 },
                    pauseButton { TransportIcons::Icon::Pause, "Pause"_u8 },
                    stopButton { TransportIcons::Icon::Stop, "Arrêt"_u8 };
    juce::String transportText; // « départ… », « en pause », « attente GO · point 2 »
    juce::Colour transportColour;
    juce::TextButton readyButton;
    juce::TextButton sessionButton { "Session" }, midiButton { "MIDI" }, helpButton { "Aide" }, aboutButton { "À propos"_u8 };
    juce::String clockText, statusText, sessionName, savedText, banner;
    juce::Colour bannerColour;
    bool midiActive = false, statusHot = false, updatePending = false;
    double stopFlashUntilMs = 0;
    juce::Rectangle<int> logoArea, versionArea, clockArea, transportArea, statusArea, dotArea;
};
