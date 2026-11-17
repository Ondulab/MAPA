#pragma once

#include <JuceHeader.h>

#include <map>

class NodeManager;

/**
 * Bibliothèque de fichiers du projet + synchronisation différentielle vers
 * les nœuds (HTTP, cf. protocol/PROTOCOL.md).
 *
 * - La bibliothèque est une liste de WAV locaux ; le nom de fichier sert
 *   d'identifiant sur la SD (racine).
 * - Un thread interroge GET /files sur chaque nœud en ligne (toutes les 5 s).
 * - « Synchroniser » envoie (PUT /files/<nom>) le fichier affecté à chaque
 *   nœud si son SHA-256 diffère, puis vérifie la copie enregistrée sur SD.
 *   Jusqu'à 4 vérifications/envois en parallèle, progression et annulation.
 */
class FileSyncService : private juce::Thread
{
public:
    struct LibraryItem
    {
        juce::File file;
        juce::String name;   // nom sur la SD
        juce::int64 size = 0;
        juce::String format; // "48 kHz · 16 bits · mono · 10:00"
        bool valid = false;  // WAV lisible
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

    enum class FileStatus { NoAssignment, Unknown, Present, Missing, Different };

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
    FileStatus status (const juce::String& mac, const juce::String& assignedFile) const;
    void refreshNow() { notify(); }

    // --- synchronisation
    /** Vérifie chaque fichier affecté, envoie si différent. Retourne le nombre de tâches lancées. */
    int syncAll();
    bool syncNode (const juce::String& mac);
    void cancelAll();
    bool isBusy() const;

    static bool isValidRemoteName (const juce::String& name);

    // --- mise à jour du firmware (POST /ota)
    /** "" si l'image est utilisable, sinon la raison. */
    static juce::String checkFirmwareImage (const juce::File& bin);
    /** Lance la mise à jour sur tous les nœuds réels en ligne. Retourne le nombre de nœuds visés. */
    int updateFirmware (const juce::File& bin);
    Transfer otaTransfer (const juce::String& mac) const;

private:
    void run() override;
    void fetchListing (const juce::String& mac, const juce::String& ip, int port);
    void upload (juce::String mac, juce::String ip, int port, LibraryItem item);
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
