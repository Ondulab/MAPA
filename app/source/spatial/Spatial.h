#pragma once

#include <JuceHeader.h>

#include <vector>

/**
 * Spatialisation (plan 0.3, lot 5) : des sources placées sur le plan de la
 * salle, fixes ou suivant une trajectoire, réparties sur les oiseaux par DBAP
 * (Distance-Based Amplitude Panning, Lossius et al., 2009) : adapté aux
 * dispositions irrégulières, sans point d'écoute privilégié.
 *
 * Trois voies, de la plus robuste à la plus exposée au Wi-Fi :
 *  - Rendu  : le Mac calcule un fichier par oiseau, placé dans le montage
 *             (lecture locale, aucune perte possible, rien de modifiable en direct) ;
 *  - Matrice : le même son est sur toutes les SD ; le Mac n'envoie que les gains
 *             (30 fois par seconde), la source se déplace en direct ;
 *  - Direct : une entrée audio du Mac, mélangée par oiseau et diffusée (streaming).
 */
struct SpatialKey
{
    juce::int64 us = 0; // depuis le départ de la source
    float x = 0, y = 0; // mètres
};

struct SpatialSource
{
    enum Mode { Render = 0, Matrix, Live };

    uint32_t id = 0;
    juce::String name;
    int mode = Render;
    juce::String file;           // Rendu, Matrice : fichier de la bibliothèque (stéréo mixé en mono)
    int inputChannel = 0;        // Direct : canal d'entrée de la carte son du Mac
    int matrixChannel = 0;       // Matrice : 0..3, voie de gain sur les oiseaux
    juce::int64 startUs = 0;     // départ dans la pièce (montage)
    float x = 10, y = 7;         // position fixe (ou de départ)
    std::vector<SpatialKey> path; // trajectoire (vide = fixe)
    float rolloffDb = 6.0f;      // atténuation par doublement de distance
    float blurM = 0.5f;          // flou spatial (évite qu'un oiseau prenne tout)
    float gainDb = 0.0f;

    juce::Point<float> positionAt (juce::int64 relUs) const;
    juce::int64 pathDurationUs() const { return path.empty() ? 0 : path.back().us; }
    juce::var toVar() const;
    static SpatialSource fromVar (const juce::var&);
};

namespace Dbap
{
/** Gains (linéaires) des haut-parleurs pour une source : Σ g² = 1. */
std::vector<float> gains (juce::Point<float> source, const std::vector<juce::Point<float>>& speakers, float rolloffDb, float blurM);
}

/** Les sources de la session. Thread message. */
class SpatialScene : public juce::ChangeBroadcaster
{
public:
    std::vector<SpatialSource> sources;
    uint32_t nextId = 1;
    /** Écoute en régie du direct, retardée de la latence du flux + monitorExtraMs (distance régie → oiseaux). */
    bool monitor = false;
    int monitorExtraMs = 0;

    SpatialSource* find (uint32_t id);
    /** Sources « Direct » dans l'ordre des voies de diffusion (au plus 8, les suivantes sont ignorées). */
    std::vector<const SpatialSource*> liveSources() const;
    SpatialSource& add (const juce::String& name, int mode);
    void remove (uint32_t id);
    void changed() { sendChangeMessage(); }

    juce::var toVar() const;
    void fromVar (const juce::var&);
};
