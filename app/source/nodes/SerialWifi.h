#pragma once

#include <functional>
#include <map>
#include <string>
#include <termios.h>
#include <vector>

/** Client USB POSIX, sans JUCE : appelé depuis un thread de travail uniquement.
 * Conserve le port ouvert entre identification et configuration. Aucun reset DTR/RTS. */
class SerialWifi
{
public:
    using Cancel = std::function<bool()>;
    struct Reply
    {
        bool ok = false;
        std::string error;
        std::map<std::string, std::string> fields;
    };

    ~SerialWifi();
    SerialWifi() = default;
    SerialWifi (const SerialWifi&) = delete;
    SerialWifi& operator= (const SerialWifi&) = delete;
    static std::vector<std::string> ports();
    bool open (const std::string& path, std::string& error);
    void close();
    Reply info (Cancel cancel = {}, int timeoutMs = 15000);
    Reply configure (const std::string& ssid, const std::string& password, Cancel cancel = {}, int timeoutMs = 6000);

private:
    Reply exchange (const std::string& command, const std::string& expected, bool retry, Cancel, int timeoutMs);
    int fd = -1;
    termios previous {};
    bool havePrevious = false, identified = false;
    std::string pending;
};
