#include "nodes/SerialWifi.h"
#include <iostream>

// Client réel de l'app, exercé par tools/test_mapa_usb.py sur pseudo-terminal.
int main (int argc, char** argv)
{
    if (argc < 3) return 2;
    SerialWifi client;
    std::string error;
    if (!client.open (argv[1], error)) { std::cerr << error; return 1; }
    const std::string mode (argv[2]);
    auto reply = client.info ([&] { return mode == "cancel"; }, mode == "timeout" ? 200 : 2500);
    if (!reply.ok) { std::cerr << reply.error; return 1; }
    std::cout << reply.fields["ssid"] << '\n';
    if (mode == "save" || mode == "invalid")
    {
        if (argc != 5) return 2;
        reply = client.configure (argv[3], argv[4], {}, 400);
        if (!reply.ok) { std::cerr << reply.error; return 1; }
        std::cout << "OK\n";
    }
    return 0;
}
