#pragma once

#include <JuceHeader.h>

#include <map>
#include <vector>

#include "playback.h"

/**
 * Montage (plan 0.3, lot 3) : une timeline pour toute la salle. Des pistes en
 * nombre libre, regroupées par oiseau (clé de rôle), portent des clips ; des
 * marqueurs nomment des instants ; des points d'arrêt figent la pièce jusqu'au
 * GO. Le compilateur (compile()) en tire une partition par oiseau, répartit les
 * voix (l'oiseau les attribue lui-même ; le Mac garantit le budget) et liste
 * les fichiers requis. Toutes les positions sont en microsecondes de pièce ;
 * entrée et longueur des clips en trames du fichier (48 kHz).
 *
 * Thread message pour l'édition ; snapshot() / compiled() sont sûrs depuis
 * d'autres fils (DocSync, synchronisation des fichiers).
 */
struct MontageClip
{
    uint32_t id = 0;
    juce::String file;
    juce::int64 startUs = 0;
    juce::int64 in = 0, len = 0; // trames du fichier ; len = durée lue
    float speed = 1.0f;
    float gainDb = 0.0f;
    int fadeInMs = 0, fadeOutMs = 0;
    int curveIn = 0, curveOut = 0; // voice_curve_t : 0 linéaire, 1 égale puissance, 2 en S
    bool mute = false;
    int matrix = -1;               // voie de matrice (spatialisation en direct), -1 = aucune

    juce::int64 durationUs() const { return (juce::int64) ((double) len / 48000.0 / (double) juce::jmax (0.25f, speed) * 1e6); }
    juce::int64 endUs() const { return startUs + durationUs(); }
    /** Ramène les fondus dans la durée du clip : l'entrée d'abord, la sortie prend le reste. Ce qui est
     *  dessiné, compilé et envoyé à l'oiseau est donc toujours jouable tel quel. */
    void clampFades()
    {
        const int durMs = (int) juce::jmin<juce::int64> (600000, durationUs() / 1000);
        fadeInMs = juce::jlimit (0, durMs, fadeInMs);
        fadeOutMs = juce::jlimit (0, durMs - fadeInMs, fadeOutMs);
    }
};

struct MontageTrack
{
    juce::String role;  // clé de l'oiseau (MAC ou role-…)
    juce::String name;
    bool mute = false;
    std::vector<MontageClip> clips;
};

struct MontageMark
{
    juce::int64 us = 0;
    juce::String name;
};

class Montage : public juce::ChangeBroadcaster
{
public:
    static constexpr juce::int64 kPrepareUs = PB_LOOKAHEAD_US; // une voix est chargée 0,4 s avant son départ
    static constexpr int kVoices = PB_VOICES;

    struct State
    {
        std::vector<MontageTrack> tracks;
        std::vector<MontageMark> markers, holds;
        uint32_t nextId = 1;
    };

    /** Partition d'un oiseau, compilée. */
    struct Compiled
    {
        juce::String json;               // mapa-score pour l'oiseau ("" si aucun clip)
        std::vector<pb_clip_t> clips;    // pour la pré-écoute
        std::vector<juce::int64> holds;
        int peak = 0;                    // voix simultanées au pire moment (préparation comprise)
        juce::int64 overflowAtUs = -1;   // premier instant au-delà du budget, -1 sinon
        juce::StringArray files;
    };

    Montage();

    // --- lecture
    State state() const;
    std::map<juce::String, Compiled> compiled() const;
    Compiled compiledFor (const juce::String& role) const;
    juce::StringArray filesFor (const juce::String& role) const { return compiledFor (role).files; }

    // --- édition (annulable) : f modifie une copie de l'état, puis l'état est remplacé et recompilé.
    /** Refusée (et annulée) si un oiseau dépasserait son budget de voix : faux, raison dans lastRefusal(). */
    bool edit (const juce::String& description, std::function<void (State&)> f);
    juce::String lastRefusal() const { return refusal; }
    /** Nom affiché d'un oiseau dans les messages (fourni par l'app). */
    std::function<juce::String (const juce::String& role)> roleName;
    juce::UndoManager& undo() { return undoManager; }

    // --- utilitaires d'édition
    static MontageClip* findClip (State& s, uint32_t id, int* track = nullptr);
    /** Découpe le clip à l'instant t (us) ; retourne l'identifiant de la seconde moitié, 0 sinon. */
    static uint32_t split (State& s, uint32_t id, juce::int64 t);
    /** Durée totale (fin du dernier clip ou point d'arrêt). */
    static juce::int64 lengthUs (const State& s);

    /** Un oiseau change de clé (rôle associé à une carte). */
    void rekey (const juce::String& from, const juce::String& to);

    juce::var toVar() const;
    void fromVar (const juce::var& v);

    static Compiled compileRole (const State& s, const juce::String& role);

private:
    void replace (const State& next, bool notify);
    struct Snapshot;

    mutable juce::CriticalSection lock;
    State current;
    std::map<juce::String, Compiled> cache;
    juce::UndoManager undoManager { 0, 200 };
    juce::String refusal;
};
