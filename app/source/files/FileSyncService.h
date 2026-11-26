#pragma once

#include <JuceHeader.h>

#include <map>
#include <functional>

struct NodeInfo;

class NodeManager;

/**
 * Bibliothèque de fichiers du projet + synchronisation différentielle vers
 * les nœuds (HTTP, cf. protocol/PROTOCOL.md).
 *
 * - La bibliothèque est une liste de WAV locaux ; le nom de fichier sert
 *   d'identifiant sur la SD (racine).
 * - Un thread interroge GET /files sur chaque nœud en ligne (toutes les 5 s).
 * - « Synchroniser » envoie (PUT /files/<nom>) à chaque nœud toute la
 *   bibliothèque de la session, plus les fichiers de ses lecteurs et de son
 *   montage, quand le SHA-256 diffère, puis vérifie la copie enregistrée sur SD.
 *   Rien n'est effacé : les fichiers des autres sessions restent sur la SD.
 *   Jusqu'à 4 vérifications/envois en parallèle, progression et annulation.
 */
class FileSyncService : private juce::Thread
{
public:
    struct LibraryItem
    {
        juce::File file;       // fichier envoyé aux oiseaux (WAV 48 kHz)
        juce::File sourceFile; // fichier importé (identique à `file` s'il n'a pas fallu le convertir)
        juce::String name;     // nom sur la SD
        juce::int64 size = 0;
        juce::int64 frames = 0;
        int channels = 0;
        bool converted = false;
        juce::String format;   // "48 kHz · 24 bits · mono · 10:00"
        bool valid = false;    // WAV 48 kHz lisible par l'oiseau
    };

    struct RemoteListing
    {
        bool ok = false;
        std::map<juce::String, juce::int64> files; // nom -> taille
        int freeMb = -1;
        juce::String defaultFile;
        double fetchedMs = 0;
    };

    enum class TransferState { None, Queued, Running, Done, Failed };

    struct Transfer
    {
        TransferState state = TransferState::None;
        juce::String name;
        juce::int64 sent = 0, total = 0;
        double startMs = 0, endMs = 0;
        juce::String message;
    };

    /** La bibliothèque de la session sur la SD d'un oiseau, d'après la dernière liste (nom et taille). */
    struct SdSummary
    {
        bool known = false;          // liste de la SD reçue
        int present = 0, total = 0;  // fichiers de la bibliothèque présents à la bonne taille / fichiers de la bibliothèque
        int others = 0;              // autres WAV de la SD (autres sessions), conservés
        juce::int64 missingBytes = 0; // à envoyer
        int freeMb = -1;
        bool roomShort() const { return freeMb >= 0 && missingBytes > (juce::int64) freeMb * 1024 * 1024; }
    };

    explicit FileSyncService (NodeManager& nodes);
    ~FileSyncService() override;

    // --- bibliothèque (thread message)
    juce::StringArray addFiles (const juce::Array<juce::File>& files); // retourne les erreurs
    void removeFromLibrary (const juce::String& name);
    std::vector<LibraryItem> library() const;
    const LibraryItem* findLocked (const juce::String& name) const;
    juce::var libraryToVar() const;
    void libraryFromVar (const juce::var& v);

    // --- état distant
    RemoteListing listing (const juce::String& mac) const;
    Transfer transfer (const juce::String& mac) const;
    SdSummary sdSummary (const juce::String& mac) const;
    void refreshNow() { notify(); }

    // --- fichiers requis par un oiseau (plan 0.3, E6) : fichier affecté (0.2), lecteurs, montage
    /** Fichiers du montage pour un oiseau ; fourni par l'app (vide par défaut). */
    std::function<juce::StringArray (const juce::String& mac)> montageFiles;
    /** Partition JSON d'un oiseau pour l'export de carte SD ; fourni par l'app. */
    std::function<juce::String (const juce::String& mac)> scoreJson;
    juce::StringArray requiredFiles (const NodeInfo& n) const;
    /** Fichiers envoyés par « Synchroniser » : toute la bibliothèque de la session, puis les fichiers requis. */
    juce::StringArray syncFiles (const NodeInfo& n) const;
    /** Fichiers requis absents de la SD, ou de taille différente (d'après la dernière liste). Vide si inconnu. */
    juce::StringArray missingOn (const NodeInfo& n) const;

    // --- synchronisation
    /** Vérifie chaque fichier de syncFiles(), envoie ceux qui diffèrent. Retourne le nombre d'oiseaux visés. */
    int syncAll();
    bool syncNode (const juce::String& mac);
    /** Écrit sur une carte SD branchée au Mac (racine `root`) la bibliothèque et les fichiers requis de l'oiseau, ses lecteurs et sa
     *  partition (dossier mapa/). En tâche de fond ; progression dans transfer (mac). */
    bool exportCard (const juce::String& mac, const juce::File& root);
    void cancelAll();
    bool isBusy() const;

    static bool isValidRemoteName (const juce::String& name);

    // --- mise à jour du firmware (POST /ota)
    /** "" si l'image est utilisable, sinon la raison. */
    static juce::String checkFirmwareImage (const juce::File& bin);
    /** Lance la mise à jour sur tous les nœuds réels en ligne. Retourne le nombre de nœuds visés. */
    /** only : adresses MAC visées (vide : tous les oiseaux en ligne). Refusé pendant une lecture. */
    int updateFirmware (const juce::File& bin, const juce::StringArray& only = {});
    Transfer otaTransfer (const juce::String& mac) const;

private:
    void run() override;
    void fetchListing (const juce::String& mac, const juce::String& ip, int port);
    void upload (juce::String mac, juce::String ip, int port, std::vector<LibraryItem> items);
    void writeCard (juce::String mac, juce::File root, std::vector<LibraryItem> items, juce::String players, juce::String score);
    void otaUpload (juce::String mac, juce::String ip, juce::File bin);

    juce::String nameOf (const juce::String& mac) const;

    NodeManager& nodes;
    mutable juce::CriticalSection lock;
    std::vector<LibraryItem> items;
    std::map<juce::String, RemoteListing> listings;
    std::map<juce::String, Transfer> transfers;
    std::map<juce::String, Transfer> otaTransfers;
    std::atomic<bool> cancelFlag { false };
    juce::ThreadPool pool { juce::ThreadPoolOptions{}.withThreadName ("MAPA upload").withNumberOfThreads (4) };
    juce::AudioFormatManager formats;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (FileSyncService)
};
