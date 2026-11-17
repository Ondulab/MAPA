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
    juce::File appFile;                       // image d'application reconnue, si présente
    juce::int64 totalBytes = 0;

    /** Lit flasher_args.json et toutes ses images ; faux avec un message en cas d'erreur. */
    static bool load (const juce::File& dir, FirmwareBundle& out, juce::String& error);
    /** Deux lignes pour l'interface : version, date, nombre d'images, taille, liste. */
    juce::String summary() const;
};
