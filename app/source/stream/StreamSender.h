#pragma once

#include <JuceHeader.h>

#include <array>
#include <functional>
#include <map>

#include "mapa_stream.h"

/**
 * Diffusion en direct (voie C de la spatialisation, plan 0.3 lot 5).
 *
 * Une entrée audio du Mac alimente jusqu'à kSources sources « Direct ». Pour chaque
 * oiseau, le Mac mélange ces sources avec leurs gains DBAP (réglés 30 fois par
 * seconde par le plan) et envoie un flux mono IMA-ADPCM (UDP MAPA_PORT_STREAM,
 * paquets de 10 ms). Chaque paquet porte la date maître de son premier échantillon :
 * date de captation + latence (150 ms par défaut) ; tous les oiseaux le jouent au
 * même instant, quelle que soit leur gigue réseau.
 *
 * Horloge : l'entrée est rééchantillonnée vers 48 kHz avec un rapport corrigé en
 * continu pour suivre l'horloge maître (MasterClock) ; les indices des paquets
 * restent contigus. Un décrochage > 50 ms (carte son bloquée) est rattrapé d'un
 * coup (silence inséré ou trames écartées) ; l'oiseau se recale.
 *
 * Écoute en régie (E29) : en option, la somme des sources « Direct » sort sur la
 * carte son du Mac, retardée de la latence du flux + un décalage (distance de la
 * régie aux oiseaux) : la régie entend le direct en même temps que la salle.
 *
 * Fils : la carte son écrit dans une FIFO (sans verrou) ; un fil d'envoi lit des
 * blocs de 480 trames, mélange, code et envoie. Les gains changent sur une rampe
 * de 10 ms (un paquet), sans clic.
 */
class StreamSender : private juce::AudioIODeviceCallback, private juce::Thread
{
public:
    static constexpr int kSources = 8;
    static constexpr int kBlock = MAPA_STREAM_FRAMES;

    StreamSender();
    ~StreamSender() override;

    /** Ouvre l'entrée audio par défaut et démarre l'envoi ; "" si c'est fait, sinon la raison. */
    juce::String start (int latencyMs = 150);
    void stop();
    bool isRunning() const { return running.load(); }
    juce::String inputName() const;
    int inputChannels() const;
    int latencyMs() const { return latency.load(); }

    /** Canal d'entrée de chaque source (indice 0..kSources-1 ; -1 = libre). Fil message. */
    void setSourceChannels (const std::array<int, kSources>& channels);

    struct Route
    {
        juce::String mac, ip;
        std::array<float, kSources> gains {};
    };
    /** Oiseaux destinataires et leurs gains (fil message, ~30 Hz). */
    void setRoutes (const std::vector<Route>& routes);

    /** Écoute en régie : somme des sources sur les sorties 1-2, retardée de latence + extraMs (0 à 500). */
    void setMonitor (bool on, int extraMs);
    /** Retard total de l'écoute en régie, en trames de la carte son. */
    int monitorDelayFrames() const;

    struct Stats
    {
        juce::uint64 packets = 0, blocks = 0;
        juce::uint32 droppedBlocks = 0, jumps = 0, sendErrors = 0;
        double driftPpm = 0.0;   // correction appliquée à l'horloge de la carte
        double backlogMs = 0.0;  // attente dans la FIFO
        float peak = 0.0f;       // crête de l'entrée (remise à zéro à la lecture)
    };
    Stats stats();

    // --- tests (sans carte son ni réseau)
    std::function<juce::int64()> clock;                                    // défaut : MasterClock::nowUs
    std::function<void (const juce::String& ip, const juce::uint8*, int)> sendHook; // défaut : UDP
    void beginForTest (double deviceRate, int latencyMs);
    void processInputForTest (const float* const* in, int numChannels, int frames) { processInput (in, numChannels, frames); }
    void pumpForTest() { pump(); }
    void monitorForTest (const float* const* in, int numIn, float* const* out, int numOut, int frames) { processMonitor (in, numIn, out, numOut, frames); }

private:
    void audioDeviceIOCallbackWithContext (const float* const* in, int numIn, float* const*, int, int numSamples,
                                           const juce::AudioIODeviceCallbackContext&) override;
    void audioDeviceAboutToStart (juce::AudioIODevice*) override;
    void audioDeviceStopped() override {}
    void run() override;

    void reset (double deviceRate);
    void processInput (const float* const* in, int numChannels, int frames);
    void processMonitor (const float* const* in, int numIn, float* const* out, int numOut, int frames);
    void writeFrames (const float* frame8, int count); // count trames identiques (silence) si frame8 == nullptr
    void pump();

    juce::AudioDeviceManager deviceManager;
    juce::DatagramSocket socket { false };
    std::atomic<bool> running { false };
    std::atomic<int> latency { 150 };
    std::array<std::atomic<int>, kSources> channel;

    // --- côté carte son
    double rate = 48000.0;
    double phase = 0.0;                      // position de la prochaine trame de sortie (trames d'entrée ; -1 = trame précédente)
    std::array<float, kSources> prev {};
    bool started = false;
    juce::int64 t0Us = 0;                    // date maître de la trame de sortie 0
    juce::int64 produced = 0;                // trames de sortie produites (silence inséré compris)
    juce::int64 skip = 0;                    // trames de sortie à écarter (rattrapage)
    double errSmooth = 0.0, corr = 0.0;
    std::atomic<float> peak { 0.0f };
    std::atomic<bool> monitorOn { false };
    std::atomic<int> monitorExtra { 0 };
    std::vector<float> monitorLine;          // ligne de retard (trames de la carte son)
    int monitorWrite = 0;
    std::atomic<double> driftPpm { 0.0 };
    std::atomic<juce::uint32> jumps { 0 };

    juce::AbstractFifo fifo { 48000 };
    juce::AudioBuffer<float> fifoBuf { kSources, 48000 };

    // --- côté envoi
    std::atomic<juce::int64> absBase { 0 };  // indice maître (48 kHz) de la trame 0
    juce::int64 sent = 0;                    // trames envoyées
    juce::CriticalSection routesLock;
    std::vector<Route> routes;
    struct RouteState
    {
        mapa_adpcm_state_t adpcm { 0, 0 };
        juce::uint32 seq = 0;
        std::array<float, kSources> gains {};
        bool primed = false;
    };
    std::map<juce::String, RouteState> states;
    std::atomic<juce::uint64> packets { 0 }, blocks { 0 };
    std::atomic<juce::uint32> droppedBlocks { 0 }, sendErrors { 0 };
};
