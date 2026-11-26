#pragma once

#include <JuceHeader.h>

#include <functional>
#include <vector>

#include "nodes/NodeInfo.h"
#include "mapa_osc.h"
#include "mapa_protocol.h"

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
    /** Rôle d'oiseau prévu, sans carte (plan 0.3, E1). Retourne sa clé « role-… ». */
    juce::String addVirtualRole (const juce::String& name);
    /** Le rôle `role` prend la carte `cardMac` (E2, E30) : il garde ses réglages, lecteurs et effets, reprend l'identité
     *  réseau de la carte ; l'entrée propre de la carte est retirée. Faux si l'un des deux manque. */
    bool assignCard (const juce::String& role, const juce::String& cardMac);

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
    // --- transport de la pièce (protocole v2 ; firmware 0.2 : /mapa/play et /mapa/stop)
    enum class Transport { Stop = MAPA_TRANSPORT_STOP, Play = MAPA_TRANSPORT_PLAY, Pause = MAPA_TRANSPORT_PAUSE };
    /** État publié : la pièce est à posUs à la date maître tMaster (Play), ou figée à posUs. */
    struct TransportState
    {
        Transport state = Transport::Stop;
        int32_t rev = 0;
        juce::int64 tMaster = 0, posUs = 0;
        int fadeMs = 0;
    };
    /** Lecture depuis la position courante, départ commun dans startDelayMs. */
    void transportPlay (int startDelayMs);
    /** Pause : position gardée. fadeMs 10 = normale, 300 = pause d'urgence (Échap). */
    void transportPause (int fadeMs = 10);
    /** Arrêt : fondu puis retour au début. */
    void transportStop (int fadeMs = 300);
    /** Déplacement : en lecture, repart de posUs ; à l'arrêt ou en pause, prépare la pause à posUs. */
    void transportSeek (juce::int64 posUs, int startDelayMs = MAPA_DEFAULT_START_DELAY_MS);
    /** Boucle de répétition : programme, en lecture, le retour à toUs à la date exacte où la pièce
     *  atteint fromUs (les oiseaux appliquent le transport à sa date : raccord sans blanc). La position
     *  affichée suit l'ancienne lecture jusqu'à cette date. Rend true si un raccord est programmé
     *  (ou l'était déjà), false hors lecture ou si la date tombe à moins de minLeadMs. */
    bool transportLoop (juce::int64 fromUs, juce::int64 toUs, int minLeadMs);
    TransportState transport() const;
    juce::int64 piecePositionUs() const;
    /** Indice du point d'arrêt où la pièce attend un GO, -1 sinon. */
    int heldAt() const;
    /** Délai de départ synchronisé conseillé d'après les RTT mesurés (80 à 300 ms). */
    int suggestedStartDelayMs() const;

    // compatibilité (cues, raccourcis)
    void playAll (int startDelayMs) { transportPlay (startDelayMs); }
    void stopAll (int fadeMs, bool quiet = false);
    bool isPlaying() const;
    /** Position de la pièce en secondes. */
    double playheadSeconds() const { return (double) piecePositionUs() * 1.0e-6; }

    // --- lecteurs (pads), v2
    /** Déclenchement : action MAPA_ACT_*, répété 3 fois (même révision). synced = départ commun. */
    void triggerPlayer (const juce::String& mac, int slot, int action, float velocity = 1.0f, bool synced = false);
    void setPlayers (const juce::String& mac, const PlayerBank& bank);
    void setPlayerSlot (const juce::String& mac, int slot, const PlayerSlot& s);
    /** Gain et vitesse en direct (/mapa/voice/set), mémorisés dans le lecteur. */
    void setPlayerLive (const juce::String& mac, int slot, float gainDb, float speed);
    /** Matrice de gains (spatialisation en direct, voie B) : 4 voies, linéaires. */
    void sendMatrix (const juce::String& mac, const std::array<float, MAPA_MATRIX>& gains);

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
    void sendTransportLocked (NodeInfo& n);
    void broadcastTransportLocked();
    int32_t nextRev (int32_t last) const;
    void handleVoices (const mapa_osc_msg_t& m, const juce::String& ip, int port);
    float effectiveGainLocked (const NodeInfo& n) const;
    NodeInfo* findLocked (const juce::String& mac);
    const NodeInfo* findLocked (const juce::String& mac) const;

    mutable juce::CriticalSection lock;
    std::vector<NodeInfo> nodes;
    float masterDb = 0.0f;
    TransportState tstate;
    int held = -1;
    // raccord de boucle programmé (transportLoop) : valable pour la révision loopRev seulement
    int32_t loopRev = 0;
    juce::int64 loopFromPos = 0, loopFromT = 0;
    int32_t trigRev = 0, matrixSeq = 0;
    struct PendingSend { juce::String ip; int port = 0; std::vector<juce::uint8> data; int remaining = 0; };
    std::vector<PendingSend> repeats; // déclenchements de lecteurs répétés (même révision)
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
