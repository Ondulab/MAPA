#include "nodes/FirmwareBundle.h"
#include "core/Text.h"

#include <algorithm>
#include <cstring>

namespace
{
constexpr uint32_t kAppDescMagic = 0xABCD5432; // esp_app_desc_t, à l'offset 0x20 d'une image d'application

uint32_t le32 (const uint8_t* p) { return uint32_t (p[0]) | uint32_t (p[1]) << 8 | uint32_t (p[2]) << 16 | uint32_t (p[3]) << 24; }

juce::String fixedString (const std::vector<uint8_t>& data, size_t offset, size_t length)
{
    if (data.size() < offset + length) return {};
    const auto* begin = reinterpret_cast<const char*> (data.data() + offset);
    return juce::String::fromUTF8 (begin, (int) strnlen (begin, length));
}
}

bool FirmwareBundle::load (const juce::File& dir, FirmwareBundle& out, juce::String& error)
{
    const auto args = dir.getChildFile ("flasher_args.json");
    if (! args.existsAsFile())
    {
        error = "flasher_args.json introuvable : choisissez le dossier build d'ESP-IDF (firmware/node/build, après ./scripts/flash_node.sh build)."_u8;
        return false;
    }
    const auto json = juce::JSON::parse (args);
    const auto chip = json.getProperty ("extra_esptool_args", juce::var()).getProperty ("chip", juce::var()).toString();
    if (chip != "esp32")
    {
        error = "Ce build vise « "_u8 + (chip.isEmpty() ? "?" : chip) + " », pas l'ESP32 de l'oiseau."_u8;
        return false;
    }
    FirmwareBundle bundle;
    bundle.sizeText = json.getProperty ("flash_settings", juce::var()).getProperty ("flash_size", juce::var()).toString().toUpperCase();
    if (bundle.sizeText.endsWith ("MB")) bundle.flashSize = (uint32_t) bundle.sizeText.dropLastCharacters (2).getIntValue() * 1048576u;
    else if (bundle.sizeText.endsWith ("KB")) bundle.flashSize = (uint32_t) bundle.sizeText.dropLastCharacters (2).getIntValue() * 1024u;
    if (bundle.flashSize == 0)
    {
        error = "Taille de flash absente de flasher_args.json."_u8;
        return false;
    }
    auto* files = json.getProperty ("flash_files", juce::var()).getDynamicObject();
    if (files == nullptr || files->getProperties().size() == 0)
    {
        error = "Aucune image (flash_files) dans flasher_args.json."_u8;
        return false;
    }
    for (const auto& entry : files->getProperties())
    {
        SerialFlasher::Image image;
        image.offset = (uint32_t) entry.name.toString().getHexValue32();
        const auto file = dir.getChildFile (entry.value.toString());
        juce::MemoryBlock raw;
        if (! file.existsAsFile() || ! file.loadFileAsData (raw) || raw.getSize() == 0)
        {
            error = file.getFileName() + " manquant ou illisible : relancez ./scripts/flash_node.sh build."_u8;
            return false;
        }
        if ((juce::int64) image.offset + (juce::int64) raw.getSize() > (juce::int64) bundle.flashSize)
        {
            error = file.getFileName() + " dépasse la flash de "_u8 + bundle.sizeText + ".";
            return false;
        }
        image.name = file.getFileName().toStdString();
        image.data.assign (static_cast<const uint8_t*> (raw.getData()), static_cast<const uint8_t*> (raw.getData()) + raw.getSize());
        image.md5 = juce::MD5 (raw).toHexString().toLowerCase().toStdString();
        juce::MemoryOutputStream packed;
        {
            juce::GZIPCompressorOutputStream deflate (packed, 9); // windowBits 0 = flux zlib, attendu par la ROM
            deflate.write (raw.getData(), raw.getSize());
            deflate.flush();
        }
        const auto* z = static_cast<const uint8_t*> (packed.getData());
        if (packed.getDataSize() > 2 && z[0] == 0x78) image.deflated.assign (z, z + packed.getDataSize());
        if (image.data.size() > 0x90 && image.data[0] == 0xE9 && le32 (&image.data[0x20]) == kAppDescMagic)
        {
            bundle.version = (fixedString (image.data, 0x50, 32) + " " + fixedString (image.data, 0x30, 32)).trim();
            bundle.built = (fixedString (image.data, 0x80, 16) + " " + fixedString (image.data, 0x70, 16)).trim();
            bundle.appFile = file;
        }
        bundle.totalBytes += (juce::int64) raw.getSize();
        bundle.images.push_back (std::move (image));
    }
    std::sort (bundle.images.begin(), bundle.images.end(), [] (const auto& a, const auto& b) { return a.offset < b.offset; });
    if (bundle.version.isEmpty()) bundle.version = bundle.images.back().name;
    out = std::move (bundle);
    return true;
}

juce::File FirmwareBundle::embeddedAppImage()
{
    const auto dir = embeddedDir();
    const auto args = dir.getChildFile ("flasher_args.json");
    if (! args.existsAsFile()) return {};
    const auto rel = juce::JSON::parse (args).getProperty ("app", juce::var()).getProperty ("file", juce::var()).toString();
    const auto bin = rel.isNotEmpty() ? dir.getChildFile (rel) : juce::File();
    return bin.existsAsFile() ? bin : juce::File();
}

juce::String FirmwareBundle::readAppVersion (const juce::File& appBin)
{
    juce::FileInputStream in (appBin);
    if (! in.openedOk()) return {};
    std::vector<uint8_t> head (0x90);
    if (in.read (head.data(), (int) head.size()) != (int) head.size() || head[0] != 0xE9 || le32 (&head[0x20]) != kAppDescMagic) return {};
    FirmwareBundle b;
    b.version = fixedString (head, 0x30, 32);
    return b.appVersion();
}

juce::String FirmwareBundle::appVersion() const
{
    for (const auto& token : juce::StringArray::fromTokens (version, " ", {}))
    {
        const auto parts = juce::StringArray::fromTokens (token, ".", {});
        if (parts.size() == 3 && token.containsOnly ("0123456789.")) return token;
    }
    return {};
}

juce::String FirmwareBundle::summary() const
{
    juce::StringArray names;
    for (auto& image : images) names.add (juce::String (image.name) + " @ 0x" + juce::String::toHexString ((int) image.offset));
    return version + " · "
           + (built.isNotEmpty() ? "compilé le "_u8 + built + " · "
              : appFile.existsAsFile() ? "compilé le "_u8 + appFile.getLastModificationTime().formatted ("%d/%m/%Y %H:%M") + " · " : juce::String())
           + juce::String (images.size()) + (images.size() > 1 ? " images · " : " image · ") + juce::String ((double) totalBytes / 1.0e6, 2) + " Mo · flash " + sizeText + "\n"
           + names.joinIntoString (", ");
}
