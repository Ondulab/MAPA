#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

/** Installation d'un firmware par le bootloader ROM de l'ESP32 (protocole série d'esptool, sans stub).
 *  POSIX, sans JUCE : appelé depuis un thread de travail uniquement. Le port est ouvert en exclusif le
 *  temps de l'opération. DTR/RTS servent au passage en mode téléchargement puis au redémarrage final ;
 *  c'est la seule fonction de l'app qui actionne ces lignes.
 *  Déroulement : synchronisation à 115200 bauds, identification ESP32, changement de débit, activation
 *  de la flash SPI, puis pour chaque image : effacement, écriture (compressée zlib si fournie, sinon
 *  brute) et vérification MD5 par la ROM. Une image compressée refusée est réécrite sans compression. */
class SerialFlasher
{
public:
    using Cancel = std::function<bool()>;
    /** step : étape en cours (UTF-8) ; fraction : avancement global de 0 à 1, négatif si indéterminé. */
    using Progress = std::function<void (const std::string& step, double fraction)>;

    struct Image
    {
        uint32_t offset = 0;
        std::string name;              // pour les messages
        std::vector<uint8_t> data;     // contenu écrit en flash
        std::vector<uint8_t> deflated; // même contenu au format zlib (en-tête 0x78) ; vide = envoi brut
        std::string md5;               // empreinte hexadécimale de data (32 caractères)
    };

    struct Options
    {
        int baud = 230400;             // débit après synchronisation (la ROM démarre à 115200)
        uint32_t flashSize = 0x400000; // 4 Mo
        bool resetLines = true;        // DTR/RTS : mode téléchargement puis redémarrage (faux sur pseudo-terminal)
    };

    struct Result
    {
        bool ok = false;
        std::string error;
        std::string mac;               // adresse de la puce (aa:bb:cc:dd:ee:ff) dès qu'elle est lue
    };

    static constexpr int kRomBaud = 115200;
    static constexpr size_t kBlockSize = 0x400; // taille d'écriture de la ROM ESP32

    static Result flash (const std::string& port, const std::vector<Image>& images,
                         const Options& options, Progress progress, Cancel cancel);
};
