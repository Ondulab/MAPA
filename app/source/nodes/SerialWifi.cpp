#include "nodes/SerialWifi.h"
#include "mapa_config.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <fcntl.h>
#include <glob.h>
#include <poll.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <unistd.h>

namespace
{
std::string encode (const std::string& value)
{
    static constexpr char hex[] = "0123456789ABCDEF";
    std::string out;
    for (char raw : value)
    {
        const auto c = static_cast<unsigned char> (raw);
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.')
            out += (char) c;
        else { out += '%'; out += hex[c >> 4]; out += hex[c & 15]; }
    }
    return out;
}
}

SerialWifi::~SerialWifi() { close(); }

std::vector<std::string> SerialWifi::ports()
{
    std::vector<std::string> result;
    for (const char* pattern : { "/dev/cu.usbserial*", "/dev/cu.SLAB*", "/dev/cu.wchusbserial*", "/dev/cu.usbmodem*",
                                 "/dev/ttyUSB*", "/dev/ttyACM*" })
    {
        glob_t matches {};
        if (::glob (pattern, 0, nullptr, &matches) == 0)
            for (size_t i = 0; i < matches.gl_pathc; ++i) result.emplace_back (matches.gl_pathv[i]);
        globfree (&matches);
    }
    std::sort (result.begin(), result.end());
    result.erase (std::unique (result.begin(), result.end()), result.end());
    return result;
}

bool SerialWifi::open (const std::string& path, std::string& error)
{
    close();
    fd = ::open (path.c_str(), O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) { error = "Ouverture impossible : " + std::string (strerror (errno)); return false; }
    if (flock (fd, LOCK_EX | LOCK_NB) < 0 || ioctl (fd, TIOCEXCL) < 0)
    {
        error = "Port occupé ou verrouillage impossible. Fermez le moniteur série et réessayez.";
        ::close (fd); fd = -1;
        return false;
    }
    if (tcgetattr (fd, &previous) != 0)
    {
        error = "Ce port ne fournit pas de liaison série."; close(); return false;
    }
    havePrevious = true;
    // Ne pas rétablir HUPCL à la fermeture : cela peut réinitialiser l'ESP32.
    previous.c_cflag &= ~static_cast<tcflag_t> (HUPCL);
    auto settings = previous;
    cfmakeraw (&settings);
    cfsetispeed (&settings, B115200);
    cfsetospeed (&settings, B115200);
    settings.c_cflag &= ~static_cast<tcflag_t> (CSIZE | PARENB | CSTOPB | CRTSCTS | HUPCL);
    settings.c_cflag |= CS8 | CLOCAL | CREAD;
    settings.c_cc[VMIN] = 0;
    settings.c_cc[VTIME] = 0;
    if (tcsetattr (fd, TCSANOW, &settings) != 0 || tcflush (fd, TCIFLUSH) != 0)
    {
        error = "Réglage du port à 115200 bauds impossible."; close(); return false;
    }
    return true;
}

void SerialWifi::close()
{
    if (fd >= 0)
    {
        if (havePrevious) tcsetattr (fd, TCSANOW, &previous);
        ioctl (fd, TIOCNXCL);
        ::close (fd);
    }
    fd = -1; havePrevious = false; identified = false; pending.clear();
}

SerialWifi::Reply SerialWifi::exchange (const std::string& command, const std::string& expected,
                                       bool retry, Cancel cancel, int timeoutMs)
{
    Reply result;
    if (fd < 0) { result.error = "Aucun port USB ouvert."; return result; }
    using Clock = std::chrono::steady_clock;
    const auto deadline = Clock::now() + std::chrono::milliseconds (timeoutMs);
    auto nextSend = Clock::now();
    const std::string wire = command + "\n";
    size_t sent = 0;
    bool writing = true;
    while (Clock::now() < deadline)
    {
        if (cancel && cancel()) { result.error = "Opération annulée."; return result; }
        if (retry && !writing && Clock::now() >= nextSend) { sent = 0; writing = true; }
        pollfd p { fd, static_cast<short> (POLLIN | (writing ? POLLOUT : 0)), 0 };
        const int ready = poll (&p, 1, 50);
        if (ready < 0 && errno == EINTR) continue;
        if (ready < 0 || (p.revents & (POLLERR | POLLHUP | POLLNVAL)))
        { result.error = "Liaison USB interrompue. Vérifiez le câble, puis relisez l’oiseau."; return result; }
        if (writing && (p.revents & POLLOUT))
        {
            const auto n = ::write (fd, wire.data() + sent, wire.size() - sent);
            if (n > 0) sent += static_cast<size_t> (n);
            else if (n < 0 && errno != EAGAIN && errno != EINTR)
            { result.error = "Envoi USB impossible."; return result; }
            if (sent == wire.size()) { writing = false; nextSend = Clock::now() + std::chrono::milliseconds (750); }
        }
        if (!(p.revents & POLLIN)) continue;
        char buf[1024];
        const auto n = ::read (fd, buf, sizeof buf);
        if (n < 0 && (errno == EAGAIN || errno == EINTR)) continue;
        if (n <= 0) { result.error = "Liaison USB interrompue."; return result; }
        pending.append (buf, static_cast<size_t> (n));
        size_t end;
        while ((end = pending.find ('\n')) != std::string::npos)
        {
            auto line = pending.substr (0, end);
            pending.erase (0, end + 1);
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.rfind ("@mapa err ", 0) == 0)
            { result.error = "Enregistrement refusé : vérifiez les champs et l'écriture de mapa.cfg sur la SD (ou la mémoire de l’oiseau sans fichier)."; return result; }
            if (line.rfind (expected, 0) != 0) continue; // journaux et réponses info tardives
            if (expected == "@mapa info ")
            {
                const auto body = line.substr (expected.size());
                for (const char* key : { "proto", "mac", "name", "ssid", "fw", "ip", "ap" })
                {
                    char value[128];
                    if (mapa_form_field (body.c_str(), key, value, sizeof value) != 1)
                    { result.error = "Réponse USB MAPA invalide. Mettez le firmware à jour."; return result; }
                    result.fields[key] = value;
                }
                if (result.fields["proto"] != std::to_string (MAPA_USB_PROTOCOL_VERSION) || result.fields["mac"].size() != 17)
                { result.error = "Version de console USB incompatible. Mettez le firmware à jour."; return result; }
                char source[32];
                if (mapa_form_field (body.c_str(), "cfg_source", source, sizeof source) == 1)
                    result.fields["cfg_source"] = source;
            }
            result.ok = true;
            return result;
        }
        if (pending.size() > 8192) pending.clear();
    }
    result.error = retry ? "Aucune réponse MAPA. Vérifiez le port et le câble de données ; installez le firmware avec console USB."
                         : "Pas de confirmation. Le réglage a peut-être été reçu : relisez l’oiseau avant de réessayer.";
    return result;
}

SerialWifi::Reply SerialWifi::info (Cancel cancel, int timeoutMs)
{
    auto reply = exchange ("info", "@mapa info ", true, std::move (cancel), timeoutMs);
    identified = reply.ok;
    return reply;
}

SerialWifi::Reply SerialWifi::configure (const std::string& ssid, const std::string& password, Cancel cancel, int timeoutMs)
{
    Reply reply;
    if (!identified) { reply.error = "Lisez d’abord l’oiseau connecté."; return reply; }
    if (ssid.find ('\0') != std::string::npos || password.find ('\0') != std::string::npos || !mapa_wifi_valid (ssid.c_str(), password.c_str()))
    { reply.error = "SSID : 1 à 32 octets UTF-8 ; mot de passe : vide ou 8 à 63 octets, sans caractères de contrôle."; return reply; }
    pending.clear();
    tcflush (fd, TCIFLUSH);
    // Un seul envoi : ne jamais répéter une écriture NVS si l'accusé est perdu au redémarrage.
    reply = exchange ("config ssid=" + encode (ssid) + "&password=" + encode (password), "@mapa ok ", false, std::move (cancel), timeoutMs);
    identified = false;
    return reply;
}
