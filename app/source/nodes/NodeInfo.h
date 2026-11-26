#pragma once

#include <JuceHeader.h>
#include "mapa_fx.h"
#include "players/PlayerSlot.h"

#include <array>

/**
 * État d'un nœud tel que vu par le maître : ce que remonte /mapa/hello
 * (« remote ») + les réglages côté maître, persistés dans la session
 * (« local »). L'identité stable est l'adresse MAC.
 */
struct NodeInfo
{
    // --- identité / réseau
    juce::String mac;
    juce::String ip;
    int port = 0;

    // --- remonté par le nœud (/mapa/hello)
    juce::String fw;
    juce::String nodeName;    // nom stocké dans le nœud (NVS)
    juce::String defaultFile; // premier WAV trouvé sur la SD
    int rssi = 0, batMv = 0, sdFreeMb = 0, state = 0, codec = 0, psramKb = 0, proto = 0;
    juce::int64 offsetUs = 0; // horloge maître - horloge nœud
    int rttUs = 0;
    double lastSeenMs = 0;    // juce::Time::getMillisecondCounterHiRes()
    bool everSeen = false;

    // --- v2 (firmware 0.3+) : hello index 16/17, puis /mapa/voices à 10 Hz
    int voices = 0;           // 0 = firmware 0.2 (une piste, /mapa/play)
    int httpPort = 80;
    bool isV2() const { return voices > 0; }
    int32_t transportAck = 0, trigAck = 0;
    juce::String scoreSha;
    juce::int64 piecePosUs = 0;
    int hold = -1, freeVoices = 0, refused = 0;
    std::array<int, MAPA_PLAYERS> playerState {};
    std::array<juce::int64, MAPA_PLAYERS> playerPos {};
    std::array<int, MAPA_PLAYERS> playerStep {}; // séquence : étape en cours, -1 sinon
    double voicesMs = 0;          // dernier /mapa/voices
    double transportSentMs = 0;   // dernier envoi de l'état de transport

    // --- vumètre (/mapa/meter)
    float rms = 0, peak = 0;
    // saturation : crête > 1 après gain et effets = écrêtage dans le firmware (to_i32)
    double clipMs = 0;        // dernière crête saturée (0 = jamais)
    float clipPeak = 0;       // plus forte crête de l'épisode en cours (linéaire, > 1)
    static constexpr double kClipHoldMs = 3000;
    bool clipping (double now) const { return clipMs > 0 && now - clipMs < kClipHoldMs; }

    // --- réglages maître (persistés)
    juce::String name;        // nom affiché (« Rouge-gorge »)
    juce::Colour colour;
    float x = 0, y = 0;       // position sur le plan, en mètres
    bool placed = false;      // déjà posé sur le plan par l'utilisateur
    float gainDb = -6.0f;
    bool mute = false, solo = false;
    juce::String file;        // fichier affecté ("" = défaut du nœud) — firmware 0.2 ; en 0.3, lecteur 0
    bool loop = false;
    PlayerBank players;       // lecteurs (pads) de l'oiseau, v2
    // sortie analogique du nœud (/mapa/audio/out)
    bool paOn = true;   // ampli HP intégré
    int outRoute = 0;   // 0 = casque/ligne + HP, 1 = casque/ligne seul, 2 = HP seuls
    int outVolDb = 0;   // volume analogique du codec

    mapa_fx_config_t fx = mapa_fx_defaults();
    float lastHpfHz = 80, lastLpfHz = 12000; // dernière fréquence non nulle, reprise quand un filtre est réactivé (MIDI HpfOn / LpfOn)
    int fxProtocol = 0, fxCapabilities = 0;
    int32_t fxRevision = 1, fxAck = 0;
    double fxSentMs = 0, fxAckMs = 0;
    double fxChangedMs = 0;   // dernière révision créée ou reconnexion (base du délai « sans réponse »)
    bool fxReapplyPending = false; // reconnexion : journaliser « effets réappliqués » au premier accusé
    bool fxNoAckLogged = false;    // « sans accusé depuis » déjà journalisé pour la révision courante
    bool wasOnline = false;        // pour journaliser le passage hors ligne
    float limiterGain = 1;
    int renderMaxUs = 0;

    // --- STOP du maître en attente de confirmation (non persisté).
    // Le STOP part en UDP : tant qu'un hello émis après la fin du fondu annonce
    // encore une lecture, le maître le renvoie. Une lecture lancée ensuite par
    // KEY1 (secours local) n'est pas concernée : stopPending est retombé.
    bool stopPending = false;
    double stopSentMs = 0;
    int stopFadeMs = 0;
    bool stopRetryLogged = false;

    // --- UI
    double keyFlashUntilMs = 0;  // appui KEY1 sur le nœud
    double identifyUntilMs = 0;  // identification en cours (anneau pulsant sur le plan)

    // --- fondu en cours (cue), piloté par le maître
    bool fading = false;
    float fadeFromDb = 0, fadeToDb = 0;
    double fadeStartMs = 0, fadeDurMs = 0;

    /** Rôle prévu, pas encore associé à une carte : sa clé n'est pas une MAC. */
    bool isVirtual() const { return mac.startsWith ("role-"); }

    bool isOnline (double nowMs, double timeoutMs) const
    {
        return everSeen && (nowMs - lastSeenMs) < timeoutMs;
    }

    juce::String displayName() const
    {
        if (name.isNotEmpty()) return name;
        if (nodeName.isNotEmpty()) return nodeName;
        return mac.getLastCharacters (5);
    }
};
