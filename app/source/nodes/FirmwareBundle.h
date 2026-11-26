#pragma once
#include <JuceHeader.h>
#include "nodes/SerialFlasher.h"

/** Images d'un dossier build ESP-IDF (flasher_args.json), prêtes pour SerialFlasher : contenu brut,
 *  flux zlib et MD5 calculés avec JUCE. Sans interface ; testé par app/test/file_sync_probe.cpp. */
struct FirmwareBundle
{
    std::vector<SerialFlasher::Image> images; // triées par offset
    uint32_t flashSize = 0;
    juce::String sizeText;                    // « 4MB »
    juce::String version;                     // « mapa_node 0.2.5 » (esp_app_desc_t), sinon nom du fichier
    juce::String built;                       // « Nov 26 2026 10:12:03 » (esp_app_desc_t), vide sinon
    juce::File appFile;                       // image d'application reconnue, si présente
    juce::int64 totalBytes = 0;

    /** Firmware intégré à l'app diffusée (Contents/Resources/firmware, copié par le CI) ; peut ne pas exister. */
    static juce::File embeddedDir()
    {
        return juce::File::getSpecialLocation (juce::File::currentApplicationFile).getChildFile ("Contents/Resources/firmware");
    }
    /** Image d'application (OTA Wi-Fi) du firmware intégré, d'après flasher_args.json ; File() si absente. */
    static juce::File embeddedAppImage();
    /** Version x.y.z lue dans l'en-tête d'une image d'application (esp_app_desc_t), vide si illisible. */
    static juce::String readAppVersion (const juce::File& appBin);
    /** Version x.y.z de l'image d'application (« 0.3.1 »), vide si inconnue. */
    juce::String appVersion() const;
    /** Lit flasher_args.json et toutes ses images ; faux avec un message en cas d'erreur. */
    static bool load (const juce::File& dir, FirmwareBundle& out, juce::String& error);
    /** Deux lignes pour l'interface : version, date, nombre d'images, taille, liste. */
    juce::String summary() const;
};
