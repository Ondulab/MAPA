#pragma once
#include <JuceHeader.h>

/**
 * Mise à jour intégrée de MAPA Master, reprise de l'AppUpdater de Sp3ctra : lit les releases GitHub
 * (UpdateLogic::apiUrl), compare la version du manifeste latest-macos.json à la version installée,
 * télécharge le zip en arrière-plan, remplace le bundle sur place puis relance l'app par un petit script
 * qui attend la fin de ce processus.
 *
 * Tout le travail réseau et disque tourne sur le thread de l'objet ; l'interface observe le ChangeBroadcaster
 * (sendChangeMessage est sûr depuis n'importe quel thread). Singleton : la vérification au lancement, la
 * pastille de l'en-tête et le dialogue partagent le même état. Rien n'est jamais installé ni relancé sans
 * action de l'utilisateur ; le redémarrage passe par MainComponent (refus pendant une lecture, session
 * enregistrée avant de relancer).
 */
class AppUpdater : public juce::Thread, public juce::ChangeBroadcaster, private juce::DeletedAtShutdown
{
public:
    enum class State
    {
        idle,            // rien encore
        checking,        // lecture des releases
        upToDate,        // aucune build plus récente
        updateAvailable, // latestVersion() est plus récente
        downloading,     // progress()
        installing,      // décompression et échange du bundle
        readyToRestart,  // nouvelle version installée : relancer pour l'utiliser
        failed           // errorMessage()
    };

    /** Une fois par processus : vérification silencieuse quelques secondes après le lancement. */
    void startupCheck (int delayMs = 5000);
    /** Vérification manuelle ; ignorée pendant un téléchargement ou une installation. */
    void check();
    /** Télécharge et installe ; seulement depuis updateAvailable et si canSelfInstall(). */
    void downloadAndInstall();
    /** Lance le script de relance (attend la fin de ce processus puis rouvre l'app) ; vrai s'il a démarré.
     *  L'appelant quitte ensuite l'application lui-même. Seulement depuis readyToRestart. */
    bool launchRelauncher();

    State state() const noexcept { return state_.load(); }
    float progress() const noexcept { return progress_.load(); } // 0..1, < 0 : inconnu
    juce::String latestVersion() const;
    juce::String errorMessage() const;
    juce::String progressText() const; // « 12,4 / 48,0 Mo »
    juce::String currentVersion() const { return current; }
    /** Mise à jour à signaler (pastille) : disponible ou installée en attente de relance. */
    bool hasPending() const noexcept { const auto s = state(); return s == State::updateAvailable || s == State::readyToRestart; }

    /** Bundle remplacé par l'installation : l'app en cours, sauf surcharge de test. */
    juce::File targetApp() const;
    bool canSelfInstall() const;

    /** Tests (MapaInteractionProbe) : autre version courante et autre bundle cible que l'app en cours. */
    void setForTesting (const juce::String& currentVersion, const juce::File& target, const juce::File& workDir);

    JUCE_DECLARE_SINGLETON (AppUpdater, false)

private:
    AppUpdater();
    ~AppUpdater() override;

    enum class Op { none, check, download };
    void startOp (Op);
    void run() override;
    void runCheck();
    void runDownloadAndInstall();
    bool download (const juce::File& zip, juce::String& error);
    void setState (State);
    void fail (const juce::String& why);
    juce::File workDir() const;

    std::atomic<State> state_ { State::idle };
    std::atomic<Op> pendingOp { Op::none };
    std::atomic<float> progress_ { -1.0f };
    std::atomic<juce::int64> bytesDone { 0 }, bytesTotal { 0 };
    std::atomic<bool> startupCheckDone { false };

    mutable juce::CriticalSection lock; // protège les champs ci-dessous
    juce::String current, latest, zipUrl, error;
    juce::File testTarget, testWorkDir;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AppUpdater)
};
