#pragma once

#include <JuceHeader.h>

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

    // --- vumètre (/mapa/meter)
    float rms = 0, peak = 0;

    // --- réglages maître (persistés)
    juce::String name;        // nom affiché (« Rouge-gorge »)
    juce::Colour colour;
    float x = 0, y = 0;       // position sur le plan, en mètres
    bool placed = false;      // déjà posé sur le plan par l'utilisateur
    float gainDb = -6.0f;
    bool mute = false, solo = false;
    juce::String file;        // fichier affecté ("" = défaut du nœud)
    bool loop = false;
    // sortie analogique du nœud (/mapa/audio/out)
    bool paOn = true;   // ampli HP intégré
    int outRoute = 0;   // 0 = casque/ligne + HP, 1 = casque/ligne seul, 2 = HP seuls
    int outVolDb = 0;   // volume analogique du codec

    // --- UI
    double keyFlashUntilMs = 0;  // appui KEY1 sur le nœud
    double identifyUntilMs = 0;  // identification en cours (anneau pulsant sur le plan)

    // --- fondu en cours (cue), piloté par le maître
    bool fading = false;
    float fadeFromDb = 0, fadeToDb = 0;
    double fadeStartMs = 0, fadeDurMs = 0;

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
