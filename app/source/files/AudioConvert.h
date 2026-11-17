#pragma once

#include <JuceHeader.h>

#include <optional>

/**
 * Import dans la bibliothèque (plan 0.3, E3) : les oiseaux lisent du WAV PCM
 * 16/24 bits à 48 kHz, mono ou stéréo. Tout autre fichier lisible par JUCE
 * (AIFF, FLAC, MP3, M4A, WAV flottant ou à 44,1 kHz…) est converti en WAV
 * 48 kHz 24 bits, rééchantillonné par sinus cardinal fenêtré, en flux (pas de
 * chargement complet en mémoire). Au-delà de 2 canaux, seuls les 2 premiers.
 */
namespace AudioConvert
{
struct Info
{
    double sampleRate = 0;
    int channels = 0, bits = 0;
    juce::int64 frames = 0;
    bool wavPcm = false; // WAV entier (pas flottant)
};

std::optional<Info> probe (juce::AudioFormatManager& formats, const juce::File& file);

/** Vrai si l'oiseau peut lire le fichier tel quel. */
bool birdReady (const Info& info, const juce::File& file);

/** Convertit `src` en WAV 48 kHz 24 bits dans `dst` (remplacé). Retourne "" ou la raison de l'échec. */
juce::String convert (juce::AudioFormatManager& formats, const juce::File& src, const juce::File& dst);

/** Dossier des fichiers convertis : ~/Library/Application Support/MAPA/Bibliotheque. */
juce::File libraryFolder();
} // namespace AudioConvert
