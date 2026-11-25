#pragma once

#include <JuceHeader.h>
#include "ui/MapaTheme.h"
#include "ui/MidiControls.h"

/** Icônes de transport (⏮ ▶ ❚❚ ■) dessinées en vecteurs sur une même grille. Les caractères de police
 *  n'ont ni la même taille ni la même ligne de base selon le glyphe (■ minuscule et bas, ❚❚ massif) :
 *  on ne les utilise plus pour le transport. */
namespace TransportIcons
{
enum class Icon { Rewind, Play, Pause, Stop };

/** Dessine l'icône dans un carré de côté `size`, centré dans `area`, avec des corrections optiques :
 *  le triangle est décalé vers la droite (son centre visuel est à gauche de sa boîte) et le carré
 *  d'arrêt est réduit (à côté égal, une surface pleine paraît plus grosse qu'un triangle). */
inline void draw (juce::Graphics& g, juce::Rectangle<float> area, Icon icon, juce::Colour colour, float size)
{
    const float s = std::round (size);
    const auto box = juce::Rectangle<float> (s, s).withCentre (area.getCentre());
    juce::Path p;
    switch (icon)
    {
        case Icon::Play:
        {
            const auto r = box.withSizeKeepingCentre (s * 0.88f, s).translated (s * 0.08f, 0.0f);
            p.addTriangle (r.getX(), r.getY(), r.getX(), r.getBottom(), r.getRight(), r.getCentreY());
            break;
        }
        case Icon::Pause:
        {
            const float w = s * 0.30f, inset = s * 0.10f;
            p.addRoundedRectangle (box.getX() + inset, box.getY(), w, s, s * 0.06f);
            p.addRoundedRectangle (box.getRight() - inset - w, box.getY(), w, s, s * 0.06f);
            break;
        }
        case Icon::Stop:
            p.addRoundedRectangle (box.reduced (s * 0.08f), s * 0.08f);
            break;
        case Icon::Rewind:
        {
            // barre de butée puis deux triangles pointés vers la gauche, sur la largeur du carré
            const float bar = s * 0.16f, gap = s * 0.04f, tw = (s - bar - gap) / 2.0f;
            p.addRectangle (box.getX(), box.getY(), bar, s);
            const float x0 = box.getX() + bar + gap;
            p.addTriangle (x0, box.getCentreY(), x0 + tw, box.getY(), x0 + tw, box.getBottom());
            p.addTriangle (x0 + tw, box.getCentreY(), x0 + 2 * tw, box.getY(), x0 + 2 * tw, box.getBottom());
            break;
        }
    }
    g.setColour (colour);
    g.fillPath (p);
}

/** Taille d'icône commune pour un contrôle de hauteur h (10 px pour kControlH = 26). */
inline float sizeFor (int h) { return std::round ((float) h * 0.40f); }
} // namespace TransportIcons

/** Bouton de transport : fond et bordure de la charte (LookAndFeel), icône vectorielle à la place du texte,
 *  clic droit MIDI conservé (MidiButton). Le libellé sert de titre d'accessibilité. */
class TransportButton : public MidiButton
{
public:
    TransportButton (TransportIcons::Icon i, const juce::String& title) : MidiButton (title), icon (i)
    {
        setButtonText ({});
        setTitle (title);
    }

    void paintButton (juce::Graphics& g, bool highlighted, bool down) override
    {
        const bool on = getToggleState();
        getLookAndFeel().drawButtonBackground (g, *this, findColour (on ? buttonOnColourId : buttonColourId), highlighted, down);
        const auto colour = findColour (on ? textColourOnId : textColourOffId).withMultipliedAlpha (isEnabled() ? 1.0f : 0.5f);
        TransportIcons::draw (g, getLocalBounds().toFloat(), icon, colour, TransportIcons::sizeFor (juce::jmin (getHeight(), MapaTheme::kControlH)));
    }

private:
    TransportIcons::Icon icon;
};
