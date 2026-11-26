#include "files/FileSyncService.h"

#include "core/Text.h"
#include "files/HttpClient.h"
#include "files/FileSyncJob.h"
#include "files/AudioConvert.h"
#include "nodes/NodeManager.h"
#include "players/PlayerSlot.h"
#include "mapa_protocol.h"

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
        const auto info = AudioConvert::probe (formats, f);
        if (! info)
        {
            errors.add (f.getFileName() + " : fichier audio illisible"_u8);
            continue;
        }
        LibraryItem it;
        it.sourceFile = f;
        it.file = f;
        auto finalInfo = *info;
        if (! AudioConvert::birdReady (*info, f))
        {
            // conversion en WAV 48 kHz 24 bits (réutilisée si elle est plus récente que la source)
            const auto dst = AudioConvert::libraryFolder().getChildFile (f.getFileNameWithoutExtension() + ".wav");
            const bool fresh = dst.existsAsFile() && dst.getLastModificationTime() >= f.getLastModificationTime();
            if (! fresh)
            {
                nodes.log ("Bibliothèque : conversion de « "_u8 + f.getFileName() + " » en WAV 48 kHz…"_u8);
                if (const auto err = AudioConvert::convert (formats, f, dst); err.isNotEmpty())
                {
                    errors.add (f.getFileName() + " : conversion impossible ("_u8 + err + ")");
                    continue;
                }
            }
            const auto converted = AudioConvert::probe (formats, dst);
            if (! converted)
            {
                errors.add (f.getFileName() + " : fichier converti illisible"_u8);
                continue;
            }
            it.file = dst;
            it.converted = true;
            finalInfo = *converted;
        }
        it.name = it.file.getFileName();
        if (! isValidRemoteName (it.name))
        {
            errors.add (it.name + " : nom invalide pour la SD (caractères / \\ : * ? \" < > | ou trop long)"_u8);
            continue;
        }
        it.size = it.file.getSize();
        it.frames = finalInfo.frames;
        it.channels = finalInfo.channels;
        it.valid = AudioConvert::birdReady (finalInfo, it.file);
        const double secs = (double) finalInfo.frames / finalInfo.sampleRate;
        it.format = juce::String (finalInfo.sampleRate / 1000.0, 1) + " kHz · "_u8 + juce::String (finalInfo.bits)
                    + " bits · "_u8 + (finalInfo.channels == 1 ? "mono" : juce::String (finalInfo.channels) + " can.")
                    + " · "_u8 + juce::String::formatted ("%d:%02d", (int) secs / 60, (int) secs % 60)
                    + (it.converted ? " · converti"_u8 : juce::String());
        const juce::ScopedLock sl (lock);
        auto existing = std::find_if (items.begin(), items.end(), [&] (auto& x) { return x.name == it.name; });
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
    // le fichier importé : la conversion est refaite (ou retrouvée à jour) à l'ouverture
    juce::Array<juce::var> arr;
    const juce::ScopedLock sl (lock);
    for (auto& it : items)
        arr.add (it.sourceFile.getFullPathName());
    return arr;
}

void FileSyncService::libraryFromVar (const juce::var& v)
{
    // Opening a session replaces its library. Remote SD listings are independent.
    { const juce::ScopedLock sl(lock); items.clear(); }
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

FileSyncService::SdSummary FileSyncService::sdSummary (const juce::String& mac) const
{
    SdSummary r;
    const juce::ScopedLock sl (lock);
    auto l = listings.find (mac);
    if (l == listings.end() || ! l->second.ok)
        return r;
    r.known = true;
    r.freeMb = l->second.freeMb;
    for (const auto& it : items)
    {
        if (! it.valid)
            continue;
        ++r.total;
        auto f = l->second.files.find (it.name);
        if (f != l->second.files.end() && f->second == it.file.getSize())
            ++r.present;
        else
            r.missingBytes += it.file.getSize();
    }
    for (const auto& [name, size] : l->second.files)
        if (name.endsWithIgnoreCase (".wav") && findLocked (name) == nullptr)
            ++r.others;
    return r;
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
            if (n.ip == "127.0.0.1" && ! n.isV2())
                continue; // ancien simulateur (0.2) : pas de serveur HTTP
            bool busy;
            {
                const juce::ScopedLock sl (lock);
                busy = transfers[n.mac].state == TransferState::Running || transfers[n.mac].state == TransferState::Queued
                    || otaTransfers[n.mac].state == TransferState::Running || otaTransfers[n.mac].state == TransferState::Queued;
            }
            if (! busy) // la SD du nœud est occupée par l'envoi
                fetchListing (n.mac, n.ip, n.httpPort);
        }
        wait ((int) kListingPeriodMs);
    }
}

void FileSyncService::fetchListing (const juce::String& mac, const juce::String& ip, int port)
{
    const auto r = HttpClient::request (ip, port, "GET", "/files", nullptr, 0, {}, 2500);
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
        nodes.log ("Fichiers : « "_u8 + nameOf (mac) + " » injoignable ("_u8 + (r.error.isNotEmpty() ? r.error : "HTTP " + juce::String (r.status)) + ")");
    else if (l.ok && ! wasOk)
        nodes.log ("Fichiers : « "_u8 + nameOf (mac) + " » joignable, "_u8 + juce::String ((int) l.files.size()) + ((int) l.files.size() > 1 ? " fichiers sur la SD" : " fichier sur la SD"));
}

// ---------------------------------------------------------------------------
// Synchronisation
// ---------------------------------------------------------------------------
juce::StringArray FileSyncService::requiredFiles (const NodeInfo& n) const
{
    juce::StringArray names;
    if (n.file.isNotEmpty())
        names.add (n.file);
    for (const auto& p : n.players)
    {
        if (p.file.isNotEmpty() && ! p.isSequence())
            names.addIfNotAlreadyThere (p.file);
        for (const auto& f : p.sequenceFiles())
            names.addIfNotAlreadyThere (f);
    }
    if (montageFiles)
        for (const auto& f : montageFiles (n.mac))
            names.addIfNotAlreadyThere (f);
    return names;
}

juce::StringArray FileSyncService::syncFiles (const NodeInfo& n) const
{
    juce::StringArray names;
    {
        const juce::ScopedLock sl (lock);
        for (const auto& it : items)
            if (it.valid)
                names.add (it.name);
    }
    for (const auto& f : requiredFiles (n))
        names.addIfNotAlreadyThere (f);
    return names;
}

juce::StringArray FileSyncService::missingOn (const NodeInfo& n) const
{
    juce::StringArray missing;
    const auto required = requiredFiles (n);
    const juce::ScopedLock sl (lock);
    auto l = listings.find (n.mac);
    if (l == listings.end() || ! l->second.ok)
        return missing;
    for (const auto& name : required)
    {
        auto f = l->second.files.find (name);
        const auto* item = findLocked (name);
        if (f == l->second.files.end() || (item != nullptr && item->file.getSize() != f->second))
            missing.add (name);
    }
    return missing;
}

bool FileSyncService::syncNode (const juce::String& mac)
{
    if (cancelFlag && isBusy()) return false;
    juce::String ip;
    int port = MAPA_PORT_HTTP;
    bool v2 = false;
    juce::StringArray required;
    for (auto& n : nodes.snapshot())
        if (n.mac == mac && n.isOnline (nowMs(), nodes.timeoutMs()))
        {
            if (n.state == MAPA_STATE_ARMED || n.state == MAPA_STATE_PLAYING || n.state == MAPA_STATE_PAUSED)
            {
                nodes.log ("Fichiers : arrêtez la lecture avant de synchroniser « "_u8 + n.displayName() + " »"_u8);
                return false;
            }
            ip = n.ip;
            port = n.httpPort;
            v2 = n.isV2();
            required = syncFiles (n);
        }
    if (ip.isEmpty() || (ip == "127.0.0.1" && ! v2) || required.isEmpty())
        return false;

    std::vector<LibraryItem> list;
    {
        const juce::ScopedLock sl (lock);
        for (const auto& name : required)
        {
            auto* it = findLocked (name);
            if (it == nullptr || ! it->valid || ! it->file.existsAsFile())
            {
                nodes.log ("Fichiers : « "_u8 + name + " » est absent de la bibliothèque"_u8);
                continue;
            }
            list.push_back (*it);
        }
        if (list.empty())
            return false;
        auto& t = transfers[mac];
        const auto ota = otaTransfers[mac].state;
        if (t.state == TransferState::Queued || t.state == TransferState::Running
            || ota == TransferState::Queued || ota == TransferState::Running)
            return false;
        t = {};
        t.state = TransferState::Queued;
        t.name = list.front().name;
        for (const auto& it : list) t.total += it.size;
    }
    cancelFlag = false;
    pool.addJob ([this, mac, ip, port, list] { upload (mac, ip, port, list); });
    return true;
}

int FileSyncService::syncAll()
{
    int launched = 0;
    for (auto& n : nodes.snapshot())
        if (! syncFiles (n).isEmpty())
            launched += syncNode (n.mac) ? 1 : 0;
    nodes.log (launched == 0 ? "Fichiers : rien à synchroniser"_u8 : "Fichiers : vérification de "_u8 + juce::String (launched) + (launched > 1 ? " oiseaux" : " oiseau"));
    return launched;
}

bool FileSyncService::exportCard (const juce::String& mac, const juce::File& root)
{
    if (! root.isDirectory())
        return false;
    std::vector<LibraryItem> list;
    juce::String players, score;
    for (auto& n : nodes.snapshot())
        if (n.mac == mac)
        {
            players = PlayerDoc::toBirdJson (n.players);
            score = scoreJson ? scoreJson (mac) : juce::String();
            const juce::ScopedLock sl (lock);
            for (const auto& name : syncFiles (n))
                if (auto* it = findLocked (name); it != nullptr && it->valid && it->file.existsAsFile())
                    list.push_back (*it);
        }
    {
        const juce::ScopedLock sl (lock);
        auto& t = transfers[mac];
        if (t.state == TransferState::Queued || t.state == TransferState::Running)
            return false;
        t = {};
        t.state = TransferState::Queued;
        t.name = "carte SD"_u8;
        for (const auto& it : list) t.total += it.size;
    }
    cancelFlag = false;
    pool.addJob ([this, mac, root, list, players, score] { writeCard (mac, root, list, players, score); });
    return true;
}

void FileSyncService::writeCard (juce::String mac, juce::File root, std::vector<LibraryItem> list, juce::String players,
                                 juce::String score)
{
    {
        const juce::ScopedLock sl (lock);
        transfers[mac].state = TransferState::Running;
        transfers[mac].startMs = nowMs();
    }
    juce::String error;
    juce::int64 done = 0;
    for (size_t k = 0; k < list.size() && error.isEmpty(); ++k)
    {
        if (cancelFlag) { error = "annulé"_u8; break; }
        const auto& it = list[k];
        {
            const juce::ScopedLock sl (lock);
            transfers[mac].name = it.name + " (" + juce::String ((int) k + 1) + "/" + juce::String ((int) list.size()) + ")";
            transfers[mac].sent = done;
        }
        const auto dst = root.getChildFile (it.name);
        if (! (dst.existsAsFile() && dst.getSize() == it.size && dst.getLastModificationTime() >= it.file.getLastModificationTime())
            && ! it.file.copyFileTo (dst))
            error = "copie de « "_u8 + it.name + " » impossible (carte pleine ou protégée ?)"_u8;
        done += it.size;
    }
    if (error.isEmpty())
    {
        const auto dir = root.getChildFile ("mapa");
        if (dir.createDirectory().failed()
            || ! dir.getChildFile ("players.json").replaceWithText (players, false, false, "\n")
            || (score.isNotEmpty() && ! dir.getChildFile ("score.json").replaceWithText (score, false, false, "\n")))
            error = "écriture de mapa/players.json ou mapa/score.json impossible"_u8;
    }
    {
        const juce::ScopedLock sl (lock);
        auto& t = transfers[mac];
        t.endMs = nowMs();
        t.sent = error.isEmpty() ? t.total : done;
        t.state = error.isEmpty() ? TransferState::Done : TransferState::Failed;
        t.message = error.isEmpty() ? "carte SD prête ("_u8 + juce::String ((int) list.size()) + " fichiers, lecteurs et partition)"_u8 : error;
    }
    nodes.log ("Carte SD de « "_u8 + nameOf (mac) + " » : "_u8 + transfer (mac).message);
}

void FileSyncService::cancelAll() { cancelFlag = true; }

bool FileSyncService::isBusy() const
{
    const juce::ScopedLock sl (lock);
    const auto active = [] (auto& kv) { return kv.second.state == TransferState::Queued || kv.second.state == TransferState::Running; };
    return std::any_of (transfers.begin(), transfers.end(), active) || std::any_of (otaTransfers.begin(), otaTransfers.end(), active);
}

void FileSyncService::upload (juce::String mac, juce::String ip, int port, std::vector<LibraryItem> list)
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
    int sent = 0;
    juce::String error;
    juce::int64 base = 0;
    for (size_t k = 0; k < list.size() && error.isEmpty(); ++k)
    {
        const auto& item = list[k];
        const auto label = item.name + (list.size() > 1 ? " (" + juce::String ((int) k + 1) + "/" + juce::String ((int) list.size()) + ")" : juce::String());
        {
            const juce::ScopedLock sl (lock);
            transfers[mac].name = label;
        }
        nodes.detail ("Fichiers : vérification de « "_u8 + item.name + " » sur « "_u8 + nameOf (mac) + " »"_u8);
        const auto result = FileSyncJob::run (ip, port, item.file, item.name,
            [this, mac, base] (const juce::String& phase, juce::int64 s, juce::int64) {
                const juce::ScopedLock sl (lock);
                auto& t = transfers[mac];
                t.sent = base + s;
                t.message = phase;
                return ! cancelFlag.load();
            });
        base += item.size;
        if (! result.ok)
            error = "« "_u8 + item.name + " » : "_u8 + result.error;
        else if (result.uploaded)
            ++sent;
    }
    {
        const juce::ScopedLock sl (lock);
        auto& t = transfers[mac];
        t.endMs = nowMs();
        t.state = error.isEmpty() ? TransferState::Done : TransferState::Failed;
        t.sent = error.isEmpty() ? t.total : t.sent;
        t.message = error.isNotEmpty() ? error
                  : list.size() == 1 ? (sent ? "envoyé et vérifié"_u8 : "identique, vérifié"_u8)
                  : juce::String ((int) list.size()) + " fichiers vérifiés, "_u8 + juce::String (sent) + (sent > 1 ? " envoyés" : " envoyé");
    }
    nodes.log ("Fichiers de « "_u8 + nameOf (mac) + " » : "_u8 + transfer (mac).message);
    fetchListing (mac, ip, port);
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

int FileSyncService::updateFirmware (const juce::File& bin, const juce::StringArray& only)
{
    if (const auto err = checkFirmwareImage (bin); err.isNotEmpty())
    {
        nodes.log ("Firmware : "_u8 + err);
        return 0;
    }
    if (nodes.isPlaying())
    {
        nodes.log ("Firmware : lecture en cours, mise à jour refusée (arrêtez la lecture d’abord)"_u8);
        return 0;
    }
    if (cancelFlag && isBusy()) return 0;
    int n = 0;
    cancelFlag = false;
    for (auto& node : nodes.snapshot())
    {
        if (! node.isOnline (nowMs(), nodes.timeoutMs()) || node.ip.isEmpty() || node.ip == "127.0.0.1")
            continue;
        if (! only.isEmpty() && ! only.contains (node.mac))
            continue;
        {
            const juce::ScopedLock sl (lock);
            auto& t = otaTransfers[node.mac];
            const auto fileState = transfers[node.mac].state;
            if (t.state == TransferState::Queued || t.state == TransferState::Running
                || fileState == TransferState::Queued || fileState == TransferState::Running)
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
    nodes.log ("Firmware : mise à jour de "_u8 + juce::String (n) + (n > 1 ? " oiseaux avec " : " oiseau avec ") + bin.getFileName());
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
        if (cancelFlag) { t.state = TransferState::Failed; t.message = "annulé"_u8; return; }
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
    nodes.log ("Firmware : « "_u8 + nameOf (mac) + " » : "_u8 + msg);
}

juce::String FileSyncService::nameOf (const juce::String& mac) const
{
    for (const auto& n : nodes.snapshot())
        if (n.mac == mac)
            return n.displayName();
    return mac.getLastCharacters (5);
}
