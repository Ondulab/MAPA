#include "nodes/SerialFlasher.h"

#include <atomic>
#include <fstream>
#include <iostream>
#include <iterator>
#include <sstream>

// Flash réel de l'app, exercé par app/test/test_serial_flasher.py sur pseudo-terminal (ROM simulée).
// Usage : probe <port> <bauds> <flash|cancel|hardware> <offset>:<fichier>:<md5>[:<fichier zlib>]...
namespace
{
std::vector<uint8_t> readFile (const std::string& path)
{
    std::ifstream in (path, std::ios::binary);
    return { std::istreambuf_iterator<char> (in), std::istreambuf_iterator<char>() };
}

std::vector<std::string> split (const std::string& s, char sep)
{
    std::vector<std::string> out;
    std::stringstream ss (s);
    for (std::string item; std::getline (ss, item, sep);) out.push_back (item);
    return out;
}
}

int main (int argc, char** argv)
{
    if (argc < 5) return 2;
    SerialFlasher::Options options;
    options.baud = std::stoi (argv[2]);
    const std::string mode (argv[3]);
    options.resetLines = mode == "hardware"; // pseudo-terminal sans DTR/RTS, sauf carte réelle
    std::vector<SerialFlasher::Image> images;
    for (int i = 4; i < argc; ++i)
    {
        const auto parts = split (argv[i], ':');
        if (parts.size() < 3) return 2;
        SerialFlasher::Image image;
        image.offset = static_cast<uint32_t> (std::stoul (parts[0], nullptr, 0));
        image.name = parts[1].substr (parts[1].find_last_of ('/') + 1);
        image.data = readFile (parts[1]);
        image.md5 = parts[2];
        if (parts.size() > 3) image.deflated = readFile (parts[3]);
        images.push_back (std::move (image));
    }
    std::atomic<bool> cancel { false };
    const auto result = SerialFlasher::flash (argv[1], images, options,
        [&] (const std::string& step, double fraction) {
            std::cout << "# " << step << " (" << fraction << ")\n";
            if (mode == "cancel" && step.find ("criture") != std::string::npos) cancel = true;
        },
        [&] { return cancel.load(); });
    if (! result.mac.empty()) std::cout << "MAC " << result.mac << '\n';
    if (! result.ok) { std::cerr << result.error; return 1; }
    std::cout << "OK\n";
    return 0;
}
