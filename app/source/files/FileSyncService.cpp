#include "files/FileSyncService.h"

#include "core/Text.h"
#include "files/HttpClient.h"
#include "nodes/NodeManager.h"

namespace
{
double nowMs() { return juce::Time::getMillisecondCounterHiRes(); }
constexpr double kListingPeriodMs = 5000.0;
} // namespace

FileSyncService::FileSyncService (NodeManager& n) : juce::Thread ("MAPA files"), nodes (n)
{
    formats.registerBasicFormats();
    startThread (juce::Thread::Priority::low);
}

FileSyncService::~FileSyncService()
{
    cancelAll();
    pool.removeAllJobs (true, 70000);
    stopThread (4000);
}

bool FileSyncService::isValidRemoteName (const juce::String& name)
{
    // mêmes règles que sdcard_valid_name() du firmware
    if (name.isEmpty() || name.getNumBytesAsUTF8() > 90 || name.startsWithChar ('.') || name.contains (".."))
        return false;
    return ! name.containsAnyOf ("/\\:*?\"<>|");
}

// ---------------------------------------------------------------------------
// Bibliothèque
// ---------------------------------------------------------------------------
juce::StringArray FileSyncService::addFiles (const juce::Array<juce::File>& files)
{
    juce::StringArray errors;
    for (auto& f : files)
    {
        if (! f.existsAsFile())
            continue;
        const auto name = f.getFileName();
        if (! isValidRemoteName (name))
        {
            errors.add (name + " : nom invalide pour la SD"_u8);
            continue;
        }
        LibraryItem it;
        it.file = f;
        it.name = name;
        it.size = f.getSize();
        if (std::unique_ptr<juce::AudioFormatReader> r { formats.createReaderFor (f) })
        {
            const double secs = (double) r->lengthInSamples / r->sampleRate;
            it.valid = f.hasFileExtension ("wav");
            it.format = juce::String (r->sampleRate / 1000.0, 1) + " kHz · "_u8 + juce::String ((int) r->bitsPerSample)
                        + " bits · "_u8 + (r->numChannels == 1 ? "mono" : juce::String ((int) r->numChannels) + " can.")
                        + " · "_u8 + juce::String::formatted ("%d:%02d", (int) secs / 60, (int) secs % 60);
            if (! it.valid)
                errors.add (name + " : seul le WAV est lu par les nœuds"_u8);
            else if (r->sampleRate != 48000.0 && r->sampleRate != 44100.0)
                errors.add (name + " : " + juce::String (r->sampleRate) + " Hz, 48 kHz conseillé"_u8);
        }
        else
        {
            errors.add (name + " : fichier audio illisible"_u8);
            continue;
        }
        const juce::ScopedLock sl (lock);
        auto existing = std::find_if (items.begin(), items.end(), [&] (auto& x) { return x.name == name; });
        if (existing != items.end())
            *existing = it; // même nom : remplace
        else
            items.push_back (it);
    }
    return errors;
}

void FileSyncService::removeFromLibrary (const juce::String& name)
{
    const juce::ScopedLock sl (lock);
    items.erase (std::remove_if (items.begin(), items.end(), [&] (auto& x) { return x.name == name; }), items.end());
}

std::vector<FileSyncService::LibraryItem> FileSyncService::library() const
{
    const juce::ScopedLock sl (lock);
    return items;
}

const FileSyncService::LibraryItem* FileSyncService::findLocked (const juce::String& name) const
{
    for (auto& it : items)
        if (it.name == name)
            return &it;
    return nullptr;
}

juce::var FileSyncService::libraryToVar() const
{
    juce::Array<juce::var> arr;
    const juce::ScopedLock sl (lock);
    for (auto& it : items)
        arr.add (it.file.getFullPathName());
    return arr;
}

void FileSyncService::libraryFromVar (const juce::var& v)
{
    juce::Array<juce::File> files;
    if (auto* arr = v.getArray())
        for (auto& p : *arr)
            files.add (juce::File (p.toString()));
    addFiles (files);
}

// ---------------------------------------------------------------------------
// État distant
// ---------------------------------------------------------------------------
FileSyncService::RemoteListing FileSyncService::listing (const juce::String& mac) const
{
    const juce::ScopedLock sl (lock);
    auto it = listings.find (mac);
    return it != listings.end() ? it->second : RemoteListing {};
}

FileSyncService::Transfer FileSyncService::transfer (const juce::String& mac) const
{
    const juce::ScopedLock sl (lock);
    auto it = transfers.find (mac);
    return it != transfers.end() ? it->second : Transfer {};
}

FileSyncService::FileStatus FileSyncService::status (const juce::String& mac, const juce::String& assigned) const
{
    if (assigned.isEmpty())
        return FileStatus::NoAssignment;
    const juce::ScopedLock sl (lock);
    auto l = listings.find (mac);
    if (l == listings.end() || ! l->second.ok)
        return FileStatus::Unknown;
    auto f = l->second.files.find (assigned);
    if (f == l->second.files.end())
        return FileStatus::Missing;
    if (auto* item = findLocked (assigned); item != nullptr && item->size != f->second)
        return FileStatus::Different;
    return FileStatus::Present;
}

void FileSyncService::run()
{
    while (! threadShouldExit())
    {
        const double now = nowMs();
        for (auto& n : nodes.snapshot())
        {
            if (threadShouldExit())
                return;
            if (! n.isOnline (now, nodes.timeoutMs()) || n.ip.isEmpty() || n.port == 0)
                continue;
            if (n.ip == "127.0.0.1")
                continue; // faux nœud du simulateur : pas de serveur HTTP
            bool busy;
            {
                const juce::ScopedLock sl (lock);
                busy = transfers[n.mac].state == TransferState::Running;
            }
            if (! busy) // la SD du nœud est occupée par l'envoi
                fetchListing (n.mac, n.ip);
        }
        wait ((int) kListingPeriodMs);
    }
}

void FileSyncService::fetchListing (const juce::String& mac, const juce::String& ip)
{
    const auto r = HttpClient::get (ip, "/files", 2500);
    RemoteListing l;
    l.fetchedMs = nowMs();
    if (r.ok())
    {
        const auto v = juce::JSON::parse (r.body);
        l.ok = v.isObject();
        l.freeMb = (int) v.getProperty ("free_mb", -1);
        l.defaultFile = v.getProperty ("default", "").toString();
        if (auto* arr = v.getProperty ("files", {}).getArray())
            for (auto& f : *arr)
                l.files[f.getProperty ("name", "").toString()] = (juce::int64) f.getProperty ("size", 0);
    }
    bool wasOk;
    {
        const juce::ScopedLock sl (lock);
        auto it = listings.find (mac);
        wasOk = it == listings.end() || it->second.ok;
        listings[mac] = l;
    }
    if (! l.ok && wasOk)
        nodes.log ("Fichiers : nœud "_u8 + ip + " injoignable en HTTP ("_u8 + (r.error.isNotEmpty() ? r.error : "HTTP " + juce::String (r.status)) + ")");
    else if (l.ok && ! wasOk)
        nodes.log ("Fichiers : nœud "_u8 + ip + " joignable en HTTP, "_u8 + juce::String ((int) l.files.size()) + " fichier(s) sur la SD");
}

// ---------------------------------------------------------------------------
// Synchronisation
// ---------------------------------------------------------------------------
bool FileSyncService::syncNode (const juce::String& mac)
{
    juce::String ip, assigned;
    for (auto& n : nodes.snapshot())
        if (n.mac == mac && n.isOnline (nowMs(), nodes.timeoutMs()))
        {
            ip = n.ip;
            assigned = n.file;
        }
    if (ip.isEmpty() || assigned.isEmpty())
        return false;

    LibraryItem item;
    {
        const juce::ScopedLock sl (lock);
        auto* it = findLocked (assigned);
        if (it == nullptr || ! it->file.existsAsFile())
        {
            nodes.log ("Fichiers : « "_u8 + assigned + " » n'est pas dans la bibliothèque (ou introuvable)"_u8);
            return false;
        }
        auto& t = transfers[mac];
        if (t.state == TransferState::Queued || t.state == TransferState::Running)
            return false;
        item = *it;
        t = {};
        t.state = TransferState::Queued;
        t.name = item.name;
        t.total = item.size;
    }
    cancelFlag = false;
    pool.addJob ([this, mac, ip, item] { upload (mac, ip, item); });
    return true;
}

int FileSyncService::syncAll()
{
    int launched = 0;
    for (auto& n : nodes.snapshot())
    {
        const auto st = status (n.mac, n.file);
        if (st == FileStatus::Missing || st == FileStatus::Different)
            launched += syncNode (n.mac) ? 1 : 0;
    }
    nodes.log ("Fichiers : "_u8 + juce::String (launched) + " envoi(s) lancé(s)"_u8);
    return launched;
}

void FileSyncService::cancelAll() { cancelFlag = true; }

bool FileSyncService::isBusy() const
{
    const juce::ScopedLock sl (lock);
    return std::any_of (transfers.begin(), transfers.end(), [] (auto& kv) {
        return kv.second.state == TransferState::Queued || kv.second.state == TransferState::Running;
    });
}

void FileSyncService::upload (juce::String mac, juce::String ip, LibraryItem item)
{
    {
        const juce::ScopedLock sl (lock);
        auto& t = transfers[mac];
        if (cancelFlag)
        {
            t.state = TransferState::Failed;
            t.message = "annulé"_u8;
            return;
        }
        t.state = TransferState::Running;
        t.startMs = nowMs();
    }
    nodes.log ("Envoi de "_u8 + item.name + " vers " + ip + " (" + juce::String ((double) item.size / 1.0e6, 1) + " Mo)"_u8);

    juce::FileInputStream in (item.file);
    HttpClient::Response r;
    if (! in.openedOk())
        r.error = "lecture locale impossible";
    else
        r = HttpClient::request (ip, 80, "PUT", "/files/" + juce::URL::addEscapeChars (item.name, false), &in,
                                 item.size, [this, mac] (juce::int64 sent) {
                                     const juce::ScopedLock sl (lock);
                                     transfers[mac].sent = sent;
                                     return ! cancelFlag.load();
                                 });

    double secs = 0;
    {
        const juce::ScopedLock sl (lock);
        auto& t = transfers[mac];
        t.endMs = nowMs();
        secs = (t.endMs - t.startMs) / 1000.0;
        if (r.ok())
        {
            t.state = TransferState::Done;
            t.sent = t.total;
            t.message = juce::String ((double) item.size / 1.0e6 / juce::jmax (0.001, secs), 2) + " Mo/s";
        }
        else
        {
            t.state = TransferState::Failed;
            t.message = r.error.isNotEmpty() ? r.error : "HTTP " + juce::String (r.status) + " " + r.body.trim();
        }
    }
    if (r.ok())
        nodes.log ("Envoi terminé : "_u8 + item.name + " → " + ip + " en "_u8 + juce::String (secs, 1) + " s");
    else
        nodes.log ("ÉCHEC de l'envoi de "_u8 + item.name + " → " + ip + " : " + transfer (mac).message);
    fetchListing (mac, ip);
}

// ---------------------------------------------------------------------------
// Mise à jour du firmware
// ---------------------------------------------------------------------------
juce::String FileSyncService::checkFirmwareImage (const juce::File& bin)
{
    if (! bin.existsAsFile())
        return "fichier introuvable";
    const auto size = bin.getSize();
    if (size < 100 * 1024 || size > 0x1E0000)
        return "taille inattendue ("_u8 + juce::String (size) + " octets, partition OTA de 1,9 Mo)"_u8;
    juce::FileInputStream in (bin);
    if (! in.openedOk() || (juce::uint8) in.readByte() != 0xE9)
        return "pas une image d'application ESP32 (octet magique 0xE9 absent) : prendre build/mapa_node.bin"_u8;
    return {};
}

int FileSyncService::updateFirmware (const juce::File& bin)
{
    if (const auto err = checkFirmwareImage (bin); err.isNotEmpty())
    {
        nodes.log ("Firmware : "_u8 + err);
        return 0;
    }
    int n = 0;
    cancelFlag = false;
    for (auto& node : nodes.snapshot())
    {
        if (! node.isOnline (nowMs(), nodes.timeoutMs()) || node.ip.isEmpty() || node.ip == "127.0.0.1")
            continue;
        {
            const juce::ScopedLock sl (lock);
            auto& t = otaTransfers[node.mac];
            if (t.state == TransferState::Queued || t.state == TransferState::Running)
                continue;
            t = {};
            t.state = TransferState::Queued;
            t.name = bin.getFileName();
            t.total = bin.getSize();
        }
        const auto mac = node.mac, ip = node.ip;
        pool.addJob ([this, mac, ip, bin] { otaUpload (mac, ip, bin); });
        ++n;
    }
    nodes.log ("Firmware : mise à jour de "_u8 + juce::String (n) + " nœud(s) avec "_u8 + bin.getFileName());
    return n;
}

FileSyncService::Transfer FileSyncService::otaTransfer (const juce::String& mac) const
{
    const juce::ScopedLock sl (lock);
    auto it = otaTransfers.find (mac);
    return it != otaTransfers.end() ? it->second : Transfer {};
}

void FileSyncService::otaUpload (juce::String mac, juce::String ip, juce::File bin)
{
    {
        const juce::ScopedLock sl (lock);
        auto& t = otaTransfers[mac];
        t.state = TransferState::Running;
        t.startMs = nowMs();
    }
    juce::FileInputStream in (bin);
    const auto r = HttpClient::request (ip, 80, "POST", "/ota", &in, bin.getSize(), [this, mac] (juce::int64 sent) {
        const juce::ScopedLock sl (lock);
        otaTransfers[mac].sent = sent;
        return ! cancelFlag.load();
    });
    juce::String msg;
    {
        const juce::ScopedLock sl (lock);
        auto& t = otaTransfers[mac];
        t.endMs = nowMs();
        if (r.ok())
        {
            t.state = TransferState::Done;
            t.message = "OK, redémarrage"_u8;
        }
        else
        {
            t.state = TransferState::Failed;
            t.message = r.error.isNotEmpty() ? r.error : "HTTP " + juce::String (r.status) + " " + r.body.trim();
        }
        msg = t.message;
    }
    nodes.log ("Firmware → "_u8 + ip + " : " + msg);
}
