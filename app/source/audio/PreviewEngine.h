#pragma once

#include <JuceHeader.h>

#include <map>
#include <memory>

#include "players/PlayerSlot.h"
#include "playback.h"

class FileSyncService;

/**
 * Pré-écoute sur le Mac (plan 0.3, E4) : le moteur de l'oiseau (playback.c,
 * voice.c, compilés tels quels dans l'app) tourne ici, un par oiseau, sur les
 * fichiers de la bibliothèque. Ce que l'on entend au casque est donc ce que
 * jouera l'oiseau : mêmes voix, boucles, vitesses, fondus et points d'arrêt.
 *
 * Horloge propre (trames rendues), indépendante des oiseaux ; sortie stéréo
 * sur la carte son choisie, rééchantillonnée si elle n'est pas à 48 kHz.
 * Écoute de tous les oiseaux, d'un seul (solo) ou de la sélection.
 */
class PreviewEngine : private juce::AudioIODeviceCallback, private juce::Thread
{
public:
    explicit PreviewEngine (FileSyncService& files);
    ~PreviewEngine() override;

    /** Ouvre la sortie audio par défaut ; "" si ouverte, sinon la raison. */
    juce::String open();
    void close();
    bool isOpen() const { return deviceOpen.load(); }
    juce::AudioDeviceManager& devices() { return deviceManager; }

    // --- contenus (thread message)
    void setPlayers (const juce::String& mac, const PlayerBank& bank);
    /** Clips d'une partition (copiés) ; vide = aucune. */
    void setScore (const juce::String& mac, const std::vector<pb_clip_t>& clips, const std::vector<juce::int64>& holdsUs,
                   int voicesReserved);
    void forget (const juce::String& mac);
    /** Matrice de gains (spatialisation en direct) de la pré-écoute d'un oiseau. */
    void setMatrix (const juce::String& mac, const float gains[PB_MATRIX]);

    // --- jeu
    void trigger (const juce::String& mac, int slot, int action, float velocity = 1.0f);
    /** Transport de la pièce, sur l'horloge de la pré-écoute (MAPA_TRANSPORT_*). */
    void transport (int state, juce::int64 posUs, int fadeMs = 10);
    juce::int64 positionUs() const;
    int transportState() const;

    /** "" = tous les oiseaux, sinon seulement celui-ci. */
    void setSolo (const juce::String& mac);
    juce::String solo() const;
    void setGainDb (float db) { gain.store (juce::Decibels::decibelsToGain (db, -80.0f)); }
    float peakAndReset() { return peak.exchange (0.0f); }

    /** Rendu sans carte son (tests) : n trames à 48 kHz, stéréo entrelacé. */
    void renderForTest (float* interleaved, int frames);
    /** Remplit les anneaux sans attendre le fil (tests) : arrête d'abord le fil de remplissage (un seul producteur). */
    void fillForTest();

    static pb_player_def_t toDef (const PlayerSlot& s);

private:
    struct Bird;
    void run() override;
    void audioDeviceIOCallbackWithContext (const float* const*, int, float* const* out, int numOut, int numSamples,
                                           const juce::AudioIODeviceCallbackContext&) override;
    void audioDeviceAboutToStart (juce::AudioIODevice*) override;
    void audioDeviceStopped() override {}
    void render48k (float* interleaved, int frames);
    Bird* bird (const juce::String& mac, bool create);
    juce::int64 nowUs() const;

    FileSyncService& files;
    juce::AudioDeviceManager deviceManager;
    std::atomic<bool> deviceOpen { false };
    std::atomic<float> gain { 1.0f }, peak { 0.0f };
    double deviceRate = 48000.0;
    juce::LagrangeInterpolator resampler[2];
    std::vector<float> pendingL, pendingR; // trames à 48 kHz pas encore consommées par le rééchantillonneur
    std::vector<float> block, mix;

    // Liste des oiseaux : modifiée sous verrou (rare) ; le fil audio et le fil de lecture en prennent une copie
    // (pointeurs partagés) et travaillent sans verrou : une lecture disque ne bloque jamais l'audio.
    mutable juce::CriticalSection birdsLock;
    std::map<juce::String, std::shared_ptr<Bird>> birds;
    std::vector<std::shared_ptr<Bird>> snapshot() const;
    std::vector<std::pair<juce::String, std::shared_ptr<Bird>>> audioList;
    juce::String soloMac;
    std::atomic<juce::int64> frames { 0 };              // horloge de la pré-écoute
    int32_t rev = 0, trigRev = 0;
    std::atomic<int> state { 0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PreviewEngine)
};
