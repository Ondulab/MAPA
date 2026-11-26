#pragma once

#include <JuceHeader.h>

#include "cues/CueList.h"
#include "files/FileSyncService.h"
#include "midi/MidiLearn.h"
#include "nodes/NodeManager.h"
#include "nodes/DocSync.h"
#include "audio/PreviewEngine.h"
#include "project/ProjectStore.h"
#include "mapa_fx.h"
#include <map>

/** Préférences de session (MAPA Session.settings) : session courante, dossier build et réseaux connus du
 *  panneau USB. Définie dans MainComponent.cpp ; une seule instance pour ne pas écraser le fichier. */
juce::PropertiesFile& sessionPrefs();

class Montage;
class SpatialScene;

/** Ce que partagent les vues : modèles + sélection courante (thread message). */
class StreamSender;

struct AppContext
{
    AppContext (NodeManager& n, MidiLearn& m, RoomSettings& r, FileSyncService& f, CueList& c, DocSync& d, PreviewEngine& p)
        : nodes (n), midi (m), room (r), files (f), cues (c), docs (d), preview (p) {}

    NodeManager& nodes;
    MidiLearn& midi;
    RoomSettings& room;
    FileSyncService& files;
    CueList& cues;
    DocSync& docs;
    PreviewEngine& preview;   // pré-écoute au casque (moteur de l'oiseau sur le Mac)
    juce::String selectedMac;
    /** Mode Spectacle (plan 0.3, E17) : édition des lecteurs et du montage verrouillée ; transport, pads et cues actifs. */
    bool showMode = false;
    /** Boucle de répétition du montage (plan 0.3, E11) : plage tracée sur la règle (startUs < endUs, vide si
     *  égaux) ; si on, en lecture, arrivée à endUs = retour à startUs. Active à partir de kMinLoopUs. */
    struct RehearsalLoop
    {
        bool on = false;
        juce::int64 startUs = 0, endUs = 0;
        bool hasRange() const { return endUs > startUs; }
        /** Plage triée depuis deux dates quelconques (glisser vers la gauche compris). */
        void setRange (juce::int64 a, juce::int64 b) { startUs = juce::jmin (a, b); endUs = juce::jmax (a, b); }
    };
    static constexpr juce::int64 kMinLoopUs = 500000; // plus long que le plus grand délai de départ (300 ms)
    RehearsalLoop loop;
    /** Pré-écoute du montage au casque : 0 coupée, 1 tous les oiseaux, 2 oiseau sélectionné. */
    int previewMode = 0;
    /** Montage et sources spatiales de la session (fournis par MainComponent). */
    Montage* montage = nullptr;
    SpatialScene* spatial = nullptr;
    /** Diffusion en direct des sources « Direct » (voie C). */
    StreamSender* stream = nullptr;
    /** Affectation guidée en cours : consigne de l'étape (« 3/10 · tournez le contrôle pour… »), vide sinon. */
    juce::String guidedLearnText;
    /** « Effets… » d'un oiseau : le sélectionne, affiche le mixer et déplie le panneau Effets. */
    std::function<void (const juce::String&)> onEffectsRequest;
    std::function<void (const juce::String&)> onRenameRequest;
    /** Le rôle `role` prend la carte `card` (menu d'un oiseau) : clés des cues, du MIDI et de la sélection mises à jour. */
    std::function<void (const juce::String& role, const juce::String& card)> onAssignCard;

    /** Presse-papiers des effets : un module (0..4) ou la chaîne entière (-1), avec le nom de l'oiseau source. */
    struct FxClipboard
    {
        mapa_fx_config_t fx = mapa_fx_defaults();
        int module = -1;
        juce::String source;
        bool filled = false;
    };
    FxClipboard fxClipboard;

    /** Reprise douce : paramètres (FxParameters::Id, -1 = gain) dont le contrôleur physique n'a pas encore
     *  rejoint la valeur de l'oiseau sélectionné, avec sa position normalisée (affichage « ⇠ rattraper »). */
    std::map<int, float> fxCatchup;
    juce::String fxCatchupMac;

    /** Rampe (ms) appliquée côté nœud aux changements de gain venant de l'UI/MIDI. */
    static constexpr int kGainRampMs = 40;
};
