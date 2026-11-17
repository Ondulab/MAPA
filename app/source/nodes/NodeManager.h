#pragma once

#include <JuceHeader.h>

#include <functional>
#include <vector>

#include "nodes/NodeInfo.h"

/**
 * Gestion des nœuds MAPA côté maître.
 *
 * - Thread réseau : socket UDP sur le port maître (9001). Reçoit /mapa/hello
 *   (broadcast ou unicast), /mapa/sync/ping, /mapa/meter, /mapa/key.
 *   Répond aux pings de synchro immédiatement (t2 à la réception, t3 juste
 *   avant l'envoi) : c'est le nœud qui calcule son offset (cf. PROTOCOL.md).
 * - Le maître répond toujours à l'adresse:port SOURCE du nœud, ce qui permet
 *   de faire tourner plusieurs faux nœuds sur une même machine
 *   (tools/mapa_cli.py simulate).
 * - Les méthodes publiques sont appelées depuis le thread message (UI, MIDI
 *   via callAsync). L'état est protégé par `lock` ; l'UI lit des snapshots.
 */
class NodeManager : private juce::Thread, private juce::Timer
{
public:
    NodeManager();
    ~NodeManager() override;

    bool start (int port);
    void stop();
    bool isListening() const noexcept { return listening.load(); }
    int getPort() const noexcept { return boundPort; }

    // --- état
    std::vector<NodeInfo> snapshot() const;
    int indexOf (const juce::String& mac) const;
    double timeoutMs() const noexcept;

    /** Ajoute un nœud connu (session sauvegardée), hors ligne jusqu'au hello. */
    void addKnownNode (const NodeInfo& n);
    void replaceSessionNodes (std::vector<NodeInfo> replacement);
    /** Supprime un nœud de la session (ne fait rien côté nœud). */
    void forgetNode (const juce::String& mac);

    // --- réglages maître (déclenchent les envois nécessaires)
    void setGainDb (const juce::String& mac, float db, int rampMs = 40);
    /** Fondu en dB (linéaire en dB, donc perçu régulier) piloté par le maître à 20 Hz.
     *  Un geste sur le fader (UI ou MIDI) l'interrompt. */
    void fadeTo (const juce::String& mac, float db, double durationMs);
    bool anyFadeRunning() const;
    void setMute (const juce::String& mac, bool m);
    void setSolo (const juce::String& mac, bool s);
    void setMasterDb (float db);
    float getMasterDb() const;
    void setPosition (const juce::String& mac, float x, float y);
    void setName (const juce::String& mac, const juce::String& name);
    void setColour (const juce::String& mac, juce::Colour c);
    void setFile (const juce::String& mac, const juce::String& file);
    void setLoop (const juce::String& mac, bool loop);
    void setAudioOut (const juce::String& mac, bool paOn, int route, int outVolDb);
    void setFx (const juce::String& mac, const mapa_fx_config_t& config);
    // --- transport (mode 1 : lecture SD synchronisée)
    void playAll (int startDelayMs);
    void stopAll (int fadeMs, bool quiet = false);
    bool isPlaying() const;
    /** Position de lecture en secondes (temps maître depuis t_start), 0 si arrêté. */
    double playheadSeconds() const;

    void identify (const juce::String& mac, int durationMs);

    // --- divers
    juce::StringArray drainLog();
    /** Message pour la personne qui diffuse : journal à l'écran et fichier. */
    void log (const juce::String& line);
    /** Détail technique (adresses, ports, révisions) : fichier journal seulement. */
    void detail (const juce::String& line);
    /** Vrai si un réglage persistant a changé depuis le dernier appel. */
    bool consumeDirty();
    /** Signale un changement de session venant d'ailleurs (bibliothèque…). */
    void markDirty();

    std::function<void (const juce::String& mac, int key, bool pressed)> onKey;

private:
    void run() override;
    void timerCallback() override;
    void handlePacket (const juce::uint8* data, int len, const juce::String& ip, int port,
                       juce::int64 rxUs);
    void sendTo (const juce::String& ip, int port, const juce::uint8* data, int len);
    void sendToNode (const NodeInfo& n, const juce::uint8* data, int len);
    void sendGainLocked (const NodeInfo& n, int rampMs);
    void sendAllGainsLocked (int rampMs);
    void sendConfigLocked (const NodeInfo& n);
    void sendAudioOutLocked (const NodeInfo& n);
    void sendFxLocked (NodeInfo& n);
    void sendPlayLocked (const NodeInfo& n);
    float effectiveGainLocked (const NodeInfo& n) const;
    NodeInfo* findLocked (const juce::String& mac);
    const NodeInfo* findLocked (const juce::String& mac) const;

    mutable juce::CriticalSection lock;
    std::vector<NodeInfo> nodes;
    float masterDb = 0.0f;
    bool playing = false;
    juce::int64 playStartUs = 0;
    bool dirty = false;

    juce::CriticalSection sendLock;
    std::unique_ptr<juce::DatagramSocket> socket;
    std::atomic<bool> listening { false };
    int boundPort = 0;

    void write (const juce::String& line, bool toScreen);
    juce::CriticalSection logLock;
    juce::StringArray pendingLog;

    JUCE_DECLARE_WEAK_REFERENCEABLE (NodeManager)
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (NodeManager)
};
