#include "nodes/SerialFlasher.h"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <optional>
#include <poll.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <thread>
#include <unistd.h>
#ifdef __APPLE__
 #include <IOKit/serial/ioss.h>
#endif

// Protocole série du bootloader ROM ESP32, tel que l'implémente esptool en mode « --no-stub » :
// trames SLIP, commandes <0x00, op, taille, somme> et réponses <0x01, op, taille, valeur, données, état>.
namespace
{
using Clock = std::chrono::steady_clock;
using Bytes = std::vector<uint8_t>;
using Image = SerialFlasher::Image;
using Progress = SerialFlasher::Progress;

constexpr uint8_t kFlashBegin = 0x02, kFlashData = 0x03, kSync = 0x08, kReadReg = 0x0a,
                  kSpiSetParams = 0x0b, kSpiAttach = 0x0d, kChangeBaud = 0x0f,
                  kFlashDeflBegin = 0x10, kFlashDeflData = 0x11, kFlashMd5 = 0x13;
constexpr uint32_t kChipMagicReg = 0x40001000, kEsp32Magic = 0x00f01d83, kEfuseBase = 0x3ff5a000;
constexpr size_t kStatusBytes = 4; // ROM ESP32 (le stub esptool n'en renvoie que 2 ; il n'est pas utilisé ici)
constexpr size_t kBlockSize = SerialFlasher::kBlockSize;
constexpr int kDefaultTimeoutMs = 3000, kBlockTimeoutMs = 20000;

struct Failure { std::string message; };
struct Cancelled {};

std::chrono::milliseconds ms (long long v) { return std::chrono::milliseconds (v); }
void put32 (Bytes& out, uint32_t v) { for (int i = 0; i < 4; ++i) out.push_back (uint8_t (v >> (8 * i))); }
uint32_t get32 (const uint8_t* p) { return uint32_t (p[0]) | uint32_t (p[1]) << 8 | uint32_t (p[2]) << 16 | uint32_t (p[3]) << 24; }
Bytes word (uint32_t v) { Bytes b; put32 (b, v); return b; }

uint32_t checksum (const uint8_t* p, size_t n)
{
    uint8_t c = 0xEF;
    for (size_t i = 0; i < n; ++i) c ^= p[i];
    return c;
}

std::string hex (uint32_t v, int digits = 8)
{
    char buf[16];
    std::snprintf (buf, sizeof buf, "0x%0*x", digits, v);
    return buf;
}

std::string romError (uint8_t code)
{
    switch (code)
    {
        case 0x05: return "message invalide";
        case 0x06: return "commande refusée";
        case 0x07: return "somme de contrôle incorrecte";
        case 0x08: return "erreur d'écriture flash";
        case 0x09: return "erreur de lecture flash";
        case 0x0a: return "longueur de lecture flash incorrecte";
        case 0x0b: return "erreur de décompression";
        default: return "code " + hex (code, 2);
    }
}

Bytes slip (const Bytes& packet)
{
    Bytes out;
    out.reserve (packet.size() + 16);
    out.push_back (0xC0);
    for (uint8_t b : packet)
    {
        if (b == 0xC0) { out.push_back (0xDB); out.push_back (0xDC); }
        else if (b == 0xDB) { out.push_back (0xDB); out.push_back (0xDD); }
        else out.push_back (b);
    }
    out.push_back (0xC0);
    return out;
}

/** Port série exclusif, non bloquant, avec décodeur SLIP et annulation coopérative. */
class Link
{
public:
    explicit Link (SerialFlasher::Cancel c) : cancel (std::move (c)) {}
    ~Link() { close(); }
    Link (const Link&) = delete;
    Link& operator= (const Link&) = delete;

    void open (const std::string& path)
    {
        fd = ::open (path.c_str(), O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) throw Failure { "Ouverture impossible : " + std::string (strerror (errno)) };
        if (flock (fd, LOCK_EX | LOCK_NB) < 0 || ioctl (fd, TIOCEXCL) < 0)
        {
            ::close (fd); fd = -1;
            throw Failure { "Port occupé ou verrouillage impossible. Fermez le moniteur série et réessayez." };
        }
        if (tcgetattr (fd, &previous) != 0) throw Failure { "Ce port ne fournit pas de liaison série." };
        havePrevious = true;
        previous.c_cflag &= ~static_cast<tcflag_t> (HUPCL); // la fermeture ne doit pas toucher DTR/RTS
        termios settings = previous;
        cfmakeraw (&settings);
        settings.c_cflag &= ~static_cast<tcflag_t> (CSIZE | PARENB | CSTOPB | CRTSCTS | HUPCL);
        settings.c_cflag |= CS8 | CLOCAL | CREAD;
        settings.c_cc[VMIN] = 0;
        settings.c_cc[VTIME] = 0;
        cfsetispeed (&settings, B115200);
        cfsetospeed (&settings, B115200);
        if (tcsetattr (fd, TCSANOW, &settings) != 0) throw Failure { "Réglage du port à 115200 bauds impossible." };
        tcflush (fd, TCIOFLUSH);
    }

    void close()
    {
        if (fd >= 0)
        {
            if (havePrevious) tcsetattr (fd, TCSANOW, &previous);
            ioctl (fd, TIOCNXCL);
            ::close (fd);
        }
        fd = -1;
        havePrevious = false;
    }

    void setBaud (int baud)
    {
        termios t {};
        if (tcgetattr (fd, &t) != 0) throw Failure { "Lecture des réglages du port impossible." };
        speed_t standard = 0;
        switch (baud)
        {
            case 115200: standard = B115200; break;
            case 230400: standard = B230400; break;
#ifdef B460800
            case 460800: standard = B460800; break;
#endif
#ifdef B921600
            case 921600: standard = B921600; break;
#endif
            default: break;
        }
        if (standard != 0 && cfsetispeed (&t, standard) == 0 && cfsetospeed (&t, standard) == 0
            && tcsetattr (fd, TCSANOW, &t) == 0)
            return;
#ifdef __APPLE__
        speed_t custom = static_cast<speed_t> (baud);
        if (ioctl (fd, IOSSIOSPEED, &custom) == 0) return;
#endif
        throw Failure { "Débit " + std::to_string (baud) + " bauds non pris en charge par ce port." };
    }

    void setLines (bool dtr, bool rts)
    {
        int status = 0;
        if (ioctl (fd, TIOCMGET, &status) < 0)
            throw Failure { "Lignes DTR/RTS inaccessibles sur ce port : un pont USB-série est nécessaire." };
        status = dtr ? (status | TIOCM_DTR) : (status & ~TIOCM_DTR);
        status = rts ? (status | TIOCM_RTS) : (status & ~TIOCM_RTS);
        if (ioctl (fd, TIOCMSET, &status) < 0) throw Failure { "Commande DTR/RTS refusée par le port." };
    }

    /** Séquence esptool « Unix tight reset » : EN par RTS, IO0 par DTR, via le circuit de la carte. */
    void enterBootloader (int releaseDelayMs)
    {
        setLines (false, false);
        setLines (true, true);
        setLines (false, true);  // IO0 haut, EN bas : puce en reset
        sleep (100);
        setLines (true, false);  // IO0 bas, EN haut : démarrage en mode téléchargement
        sleep (releaseDelayMs);
        setLines (false, false); // IO0 relâché
    }

    void hardReset()
    {
        setLines (false, true);
        sleep (100);
        setLines (false, false);
    }

    void sleep (int durationMs)
    {
        checkCancel();
        std::this_thread::sleep_for (ms (durationMs));
    }

    void checkCancel() const
    {
        if (cancel && cancel()) throw Cancelled {};
    }

    /** Lit et ignore tout ce qui arrive jusqu'à idleMs de silence (au plus maxMs). */
    void drain (int idleMs, int maxMs = 1000)
    {
        const auto start = Clock::now();
        auto last = start;
        while (Clock::now() - last < ms (idleMs) && Clock::now() - start < ms (maxMs))
        {
            uint8_t buf[1024];
            if (readSome (buf, sizeof buf, 10) > 0) last = Clock::now();
        }
        pending.clear();
        consumed = 0;
        inFrame = escape = false;
        frame.clear();
    }

    void write (const Bytes& bytes, int timeoutMs = 2000)
    {
        const auto deadline = Clock::now() + ms (timeoutMs);
        size_t sent = 0;
        while (sent < bytes.size())
        {
            checkCancel();
            if (Clock::now() >= deadline) throw Failure { "Envoi USB bloqué." };
            pollfd p { fd, POLLOUT, 0 };
            const int ready = poll (&p, 1, 50);
            if (ready < 0 && errno == EINTR) continue;
            if (ready < 0 || (p.revents & (POLLERR | POLLHUP | POLLNVAL))) throw Failure { "Liaison USB interrompue." };
            if (! (p.revents & POLLOUT)) continue;
            const auto n = ::write (fd, bytes.data() + sent, bytes.size() - sent);
            if (n > 0) sent += static_cast<size_t> (n);
            else if (n < 0 && errno != EAGAIN && errno != EINTR)
                throw Failure { "Envoi USB impossible : " + std::string (strerror (errno)) };
        }
    }

    /** Prochain paquet SLIP non vide, ou rien après timeoutMs. Les octets hors trame (journal) sont ignorés. */
    std::optional<Bytes> readPacket (int timeoutMs)
    {
        const auto deadline = Clock::now() + ms (timeoutMs);
        while (true)
        {
            while (consumed < pending.size())
                if (feed (pending[consumed++]))
                {
                    Bytes out;
                    out.swap (frame);
                    return out;
                }
            pending.clear();
            consumed = 0;
            checkCancel();
            const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds> (deadline - Clock::now()).count();
            if (remaining <= 0) return std::nullopt;
            uint8_t buf[2048];
            const auto n = readSome (buf, sizeof buf, static_cast<int> (std::min<long long> (remaining, 50)));
            if (n > 0) pending.assign (buf, buf + n);
        }
    }

private:
    ssize_t readSome (uint8_t* buf, size_t cap, int waitMs)
    {
        pollfd p { fd, POLLIN, 0 };
        const int ready = poll (&p, 1, waitMs);
        if (ready < 0) { if (errno == EINTR) return 0; throw Failure { "Liaison USB interrompue." }; }
        if (ready == 0) return 0;
        if (p.revents & (POLLERR | POLLHUP | POLLNVAL)) throw Failure { "Liaison USB interrompue. Vérifiez le câble." };
        const auto n = ::read (fd, buf, cap);
        if (n < 0) { if (errno == EAGAIN || errno == EINTR) return 0; throw Failure { "Lecture USB impossible." }; }
        if (n == 0) throw Failure { "Liaison USB interrompue." };
        return n;
    }

    bool feed (uint8_t b)
    {
        if (! inFrame)
        {
            if (b == 0xC0) { inFrame = true; frame.clear(); }
            return false;
        }
        if (escape)
        {
            escape = false;
            if (b == 0xDC) frame.push_back (0xC0);
            else if (b == 0xDD) frame.push_back (0xDB);
            else { inFrame = false; frame.clear(); } // séquence invalide : trame abandonnée
            return false;
        }
        if (b == 0xDB) { escape = true; return false; }
        if (b == 0xC0)
        {
            if (frame.empty()) return false; // 0xC0 0xC0 : simple délimiteur
            inFrame = false;
            return true;
        }
        frame.push_back (b);
        return false;
    }

    int fd = -1;
    termios previous {};
    bool havePrevious = false, inFrame = false, escape = false;
    Bytes pending, frame;
    size_t consumed = 0;
    SerialFlasher::Cancel cancel;
};

struct Response { uint32_t value = 0; Bytes data; };

Response command (Link& link, const std::string& what, uint8_t op, const Bytes& payload, uint32_t sum, int timeoutMs)
{
    Bytes packet { 0x00, op, uint8_t (payload.size()), uint8_t (payload.size() >> 8) };
    put32 (packet, sum);
    packet.insert (packet.end(), payload.begin(), payload.end());
    link.write (slip (packet));
    const auto deadline = Clock::now() + ms (timeoutMs);
    while (true)
    {
        const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds> (deadline - Clock::now()).count();
        auto p = remaining > 0 ? link.readPacket (static_cast<int> (remaining)) : std::nullopt;
        if (! p) throw Failure { "Pas de réponse de la ROM (" + what + ")." };
        if (p->size() < 8 || (*p)[0] != 0x01 || (*p)[1] != op) continue; // réponses tardives ou bruit
        Response r;
        r.value = get32 (p->data() + 4);
        r.data.assign (p->begin() + 8, p->end());
        return r;
    }
}

/** Commande dont la ROM confirme l'exécution ; renvoie les données hors octets d'état. */
Bytes check (Link& link, const std::string& what, uint8_t op, const Bytes& payload, uint32_t sum, int timeoutMs,
             uint32_t* value = nullptr)
{
    auto r = command (link, what, op, payload, sum, timeoutMs);
    if (r.data.size() < kStatusBytes) throw Failure { "Réponse ROM tronquée (" + what + ")." };
    const uint8_t* status = r.data.data() + r.data.size() - kStatusBytes;
    if (status[0] != 0) throw Failure { "La ROM refuse de " + what + " : " + romError (status[1]) + "." };
    if (value) *value = r.value;
    r.data.resize (r.data.size() - kStatusBytes);
    return r.data;
}

uint32_t readReg (Link& link, uint32_t address)
{
    uint32_t value = 0;
    check (link, "lire le registre " + hex (address), kReadReg, word (address), 0, kDefaultTimeoutMs, &value);
    return value;
}

bool trySync (Link& link)
{
    Bytes payload { 0x07, 0x07, 0x12, 0x20 };
    payload.insert (payload.end(), 32, 0x55);
    try { command (link, "synchroniser", kSync, payload, 0, 100); }
    catch (const Failure&) { return false; }
    while (link.readPacket (100)) {} // la ROM répond huit fois : attendre la fin de la rafale
    return true;
}

void connect (Link& link, const SerialFlasher::Options& options, const Progress& progress)
{
    for (int attempt = 0; attempt < 7; ++attempt)
    {
        progress (attempt == 0 ? "Passage en mode téléchargement…"
                               : "Nouvel essai de synchronisation (" + std::to_string (attempt + 1) + "/7)…", -1);
        if (options.resetLines) link.enterBootloader (attempt % 2 ? 550 : 50);
        link.drain (100); // journal de démarrage de la ROM (« waiting for download »)
        for (int i = 0; i < 5; ++i)
            if (trySync (link)) return;
    }
    throw Failure { "La carte ne répond pas en mode téléchargement. Vérifiez le câble de données et le port. "
                    "Sinon, maintenez BOOT, appuyez sur EN (RST), relâchez BOOT, puis réessayez." };
}

int eraseTimeoutMs (size_t size) { return std::max (kDefaultTimeoutMs, static_cast<int> (30000.0 * (double) size / 1.0e6)); }
int md5TimeoutMs (size_t size) { return std::max (kDefaultTimeoutMs, static_cast<int> (8000.0 * (double) size / 1.0e6)) + 1000; }

struct Writer
{
    Link& link;
    const Image& image;
    const Progress& progress;
    uint64_t done, total;

    double fraction (size_t within) const { return total == 0 ? -1.0 : (double) (done + within) / (double) total; }

    void report (uint32_t seq, uint32_t blocks, size_t within)
    {
        if ((seq + 1) % 8 == 0 || seq + 1 == blocks)
            progress (image.name + " : écriture " + std::to_string (100 * (seq + 1) / blocks) + " %", fraction (within));
    }

    void writeDeflated()
    {
        const size_t size = image.data.size(), comp = image.deflated.size();
        const uint32_t blocks = uint32_t ((comp + kBlockSize - 1) / kBlockSize);
        const uint32_t eraseBlocks = uint32_t ((size + kBlockSize - 1) / kBlockSize);
        progress (image.name + " : effacement…", fraction (0));
        Bytes begin;
        put32 (begin, eraseBlocks * uint32_t (kBlockSize)); // la ROM attend une taille arrondie au bloc
        put32 (begin, blocks);
        put32 (begin, uint32_t (kBlockSize));
        put32 (begin, image.offset);
        check (link, "préparer " + image.name, kFlashDeflBegin, begin, 0, eraseTimeoutMs (size));
        for (uint32_t seq = 0; seq < blocks; ++seq)
        {
            const size_t start = seq * kBlockSize, len = std::min (kBlockSize, comp - start);
            Bytes payload;
            put32 (payload, uint32_t (len)); put32 (payload, seq); put32 (payload, 0); put32 (payload, 0);
            payload.insert (payload.end(), image.deflated.begin() + (long) start, image.deflated.begin() + (long) (start + len));
            check (link, "écrire " + image.name + " (bloc " + std::to_string (seq) + ")", kFlashDeflData, payload,
                   checksum (payload.data() + 16, len), kBlockTimeoutMs);
            report (seq, blocks, size * (seq + 1) / blocks);
        }
        // Pas de FLASH_DEFL_END : sur la ROM, il quitterait le bootloader (comportement d'esptool).
    }

    void writeRaw()
    {
        const size_t size = image.data.size();
        const uint32_t blocks = uint32_t ((size + kBlockSize - 1) / kBlockSize);
        progress (image.name + " : effacement…", fraction (0));
        Bytes begin;
        put32 (begin, uint32_t (size));
        put32 (begin, blocks);
        put32 (begin, uint32_t (kBlockSize));
        put32 (begin, image.offset);
        check (link, "préparer " + image.name, kFlashBegin, begin, 0, eraseTimeoutMs (size));
        for (uint32_t seq = 0; seq < blocks; ++seq)
        {
            const size_t start = seq * kBlockSize, len = std::min (kBlockSize, size - start);
            Bytes payload;
            put32 (payload, uint32_t (kBlockSize)); put32 (payload, seq); put32 (payload, 0); put32 (payload, 0);
            payload.insert (payload.end(), image.data.begin() + (long) start, image.data.begin() + (long) (start + len));
            payload.resize (16 + kBlockSize, 0xFF); // dernier bloc complété
            check (link, "écrire " + image.name + " (bloc " + std::to_string (seq) + ")", kFlashData, payload,
                   checksum (payload.data() + 16, kBlockSize), kBlockTimeoutMs);
            report (seq, blocks, std::min (size, (size_t) (seq + 1) * kBlockSize));
        }
    }

    void verify()
    {
        const size_t size = image.data.size();
        progress (image.name + " : vérification…", fraction (size));
        Bytes p;
        put32 (p, image.offset); put32 (p, uint32_t (size)); put32 (p, 0); put32 (p, 0);
        const auto data = check (link, "vérifier " + image.name, kFlashMd5, p, 0, md5TimeoutMs (size));
        std::string flashMd5;
        if (data.size() == 32) flashMd5.assign (data.begin(), data.end()); // ROM : hexadécimal ASCII
        else if (data.size() == 16)
            for (uint8_t b : data) { char two[3]; std::snprintf (two, sizeof two, "%02x", b); flashMd5 += two; }
        else throw Failure { "Réponse MD5 inattendue pour " + image.name + "." };
        auto lower = [] (std::string s) { for (auto& c : s) c = (char) std::tolower ((unsigned char) c); return s; };
        if (lower (flashMd5) != lower (image.md5))
            throw Failure { image.name + " : empreinte MD5 différente après écriture (flash " + lower (flashMd5)
                            + ", fichier " + lower (image.md5) + ")." };
    }
};
} // namespace

SerialFlasher::Result SerialFlasher::flash (const std::string& port, const std::vector<Image>& images,
                                            const Options& options, Progress progress, Cancel cancel)
{
    Result result;
    if (! progress) progress = [] (const std::string&, double) {};
    Link link (std::move (cancel));
    try
    {
        if (images.empty()) throw Failure { "Aucune image à écrire." };
        uint64_t total = 0;
        for (const auto& image : images)
        {
            if (image.data.empty() || image.md5.size() != 32) throw Failure { "Image " + image.name + " vide ou sans empreinte MD5." };
            if ((uint64_t) image.offset + image.data.size() > options.flashSize)
                throw Failure { "Image " + image.name + " hors de la flash de " + std::to_string (options.flashSize / 1048576) + " Mo." };
            if (! image.deflated.empty() && image.deflated[0] != 0x78) throw Failure { "Image " + image.name + " : compression zlib attendue." };
            total += image.data.size();
        }
        link.open (port);
        connect (link, options, progress);
        const uint32_t magic = readReg (link, kChipMagicReg);
        if (magic != kEsp32Magic)
            throw Failure { "Puce inattendue (identifiant " + hex (magic) + ") : l'oiseau utilise un ESP32 classique." };
        const uint32_t w1 = readReg (link, kEfuseBase + 4), w2 = readReg (link, kEfuseBase + 8);
        const uint8_t mac[6] = { uint8_t (w2 >> 8), uint8_t (w2), uint8_t (w1 >> 24), uint8_t (w1 >> 16), uint8_t (w1 >> 8), uint8_t (w1) };
        char macText[18];
        std::snprintf (macText, sizeof macText, "%02x:%02x:%02x:%02x:%02x:%02x", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
        result.mac = macText;
        progress ("ESP32 détecté · MAC " + result.mac, -1);
        if (options.baud != kRomBaud)
        {
            Bytes b;
            put32 (b, uint32_t (options.baud));
            put32 (b, 0); // la ROM ignore l'ancien débit (le stub le demande)
            command (link, "changer de débit", kChangeBaud, b, 0, kDefaultTimeoutMs);
            link.setBaud (options.baud);
            link.drain (50, 300); // octets parasites pendant le changement
            progress ("Débit " + std::to_string (options.baud) + " bauds", -1);
        }
        check (link, "activer la flash SPI", kSpiAttach, Bytes (8, 0), 0, kDefaultTimeoutMs);
        Bytes params;
        for (uint32_t v : { 0u, options.flashSize, 0x10000u, 0x1000u, 0x100u, 0xffffu }) put32 (params, v);
        check (link, "régler la flash SPI", kSpiSetParams, params, 0, kDefaultTimeoutMs);

        uint64_t done = 0;
        for (const auto& image : images)
        {
            Writer writer { link, image, progress, done, total };
            bool written = false;
            if (! image.deflated.empty())
            {
                try { writer.writeDeflated(); writer.verify(); written = true; }
                catch (const Failure& f)
                { progress (image.name + " : envoi compressé refusé (" + f.message + "), nouvel essai sans compression", -1); }
            }
            if (! written) { writer.writeRaw(); writer.verify(); }
            done += image.data.size();
        }
        if (options.resetLines)
        {
            progress ("Redémarrage de l'oiseau", 1.0);
            link.hardReset();
        }
        else progress ("Terminé", 1.0);
        link.close();
        result.ok = true;
    }
    catch (const Failure& f) { result.error = f.message; }
    catch (const Cancelled&) { result.error = "Opération annulée. La carte reste en mode téléchargement : relancez l'installation."; }
    return result;
}
