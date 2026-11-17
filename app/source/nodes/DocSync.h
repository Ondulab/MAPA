#pragma once

#include <JuceHeader.h>

#include <functional>
#include <map>

class NodeManager;

/**
 * Tient à jour, sur chaque oiseau v2 en ligne, ses lecteurs (PUT /players) et
 * sa partition (PUT /score), en JSON vérifié par SHA-256.
 *
 * - Lecteurs : après une (re)connexion, GET /players donne l'empreinte de ce
 *   que l'oiseau a déjà (il les relit sur sa SD au démarrage) ; seul un
 *   document différent est envoyé.
 * - Partition : l'empreinte publiée dans /mapa/voices dit ce que l'oiseau joue ;
 *   une partition vide est envoyée si la session n'en prévoit pas, pour qu'un
 *   ancien montage ne rejoue pas.
 * Les échecs sont journalisés une fois et réessayés toutes les 3 s.
 */
class DocSync : private juce::Thread
{
public:
    explicit DocSync (NodeManager& nodes);
    ~DocSync() override;

    /** Partition JSON (mapa-score) d'un oiseau, "" = aucune. Appelé depuis le fil de DocSync. */
    std::function<juce::String (const juce::String& mac)> scoreFor;

    struct Status
    {
        juce::String playersSha, scoreSha; // dernier document confirmé par l'oiseau
        juce::String error;                // dernier refus (vide si tout va bien)
    };
    Status status (const juce::String& mac) const;
    /** Vrai si les lecteurs et la partition de l'oiseau correspondent à la session. */
    bool upToDate (const juce::String& mac) const;
    void refreshNow() { notify(); }

    static juce::String emptyScore();
    static juce::String sha256 (const juce::String& utf8);

private:
    void run() override;
    bool put (const juce::String& ip, int port, const juce::String& path, const juce::String& body,
              const juce::String& sha, juce::String& error);

    NodeManager& nodes;
    mutable juce::CriticalSection lock;
    struct Entry
    {
        juce::String playersConfirmed, scoreConfirmed;
        juce::String playersWanted, scoreWanted;
        bool online = false;
        double retryMs = 0;
        juce::String error;
    };
    std::map<juce::String, Entry> entries;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DocSync)
};
