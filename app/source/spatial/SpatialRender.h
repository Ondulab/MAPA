#pragma once

#include <JuceHeader.h>

#include <functional>

#include "spatial/Spatial.h"

/**
 * Voie A de la spatialisation (plan 0.3, E27) : le Mac rend, pour chaque oiseau,
 * un fichier mono 48 kHz = la source (mixée en mono) × son gain DBAP, interpolé
 * toutes les 10 ms le long de la trajectoire. Les fichiers vont dans la
 * bibliothèque puis dans le montage : la lecture reste locale sur chaque oiseau.
 */
namespace SpatialRender
{
struct Speaker
{
    juce::String mac, name;
    juce::Point<float> position;
};

struct Result
{
    juce::String error;
    std::vector<std::pair<juce::String, juce::File>> files; // oiseau -> fichier rendu
    juce::int64 frames = 0;
};

Result render (const SpatialSource& source, const juce::File& sourceFile, const std::vector<Speaker>& speakers,
               const juce::File& folder, std::function<bool (float)> progress = {});

/** Nom du fichier rendu pour un oiseau : « source · oiseau.wav » rendu sûr pour la SD. */
juce::String fileName (const juce::String& source, const juce::String& bird);
} // namespace SpatialRender
