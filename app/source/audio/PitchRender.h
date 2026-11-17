#pragma once

#include <JuceHeader.h>

#include <functional>

/**
 * Hauteur indépendante de la vitesse (plan 0.3, lot 4, Q5) : sur l'oiseau, la
 * hauteur suit la vitesse (rééchantillonnage, comme une bande). Pour changer
 * l'une sans l'autre, le Mac calcule hors ligne un fichier dérivé avec Rubber
 * Band (GPL, compatible avec la licence de MAPA ; moteur R3 « finer »), ajouté
 * à la bibliothèque et envoyé aux oiseaux comme les autres.
 */
namespace PitchRender
{
/** Faux si l'app a été compilée sans Rubber Band. */
bool available();

/** Rend `src` dans `dst` (WAV 48 kHz 24 bits) : tempo × (durée divisée d'autant), hauteur + demi-tons.
 *  progress (0..1) peut retourner false pour annuler. Retourne "" ou la raison de l'échec. */
juce::String render (const juce::File& src, const juce::File& dst, double tempo, double semitones,
                     std::function<bool (float)> progress = {});

/** Nom du fichier dérivé : « nom_t0.75_p+3.0.wav ». */
juce::String derivedName (const juce::String& name, double tempo, double semitones);
} // namespace PitchRender
