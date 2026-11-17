#pragma once
#include <JuceHeader.h>
#include <map>
#include <set>
#include "midi/MidiLearn.h"
#include "nodes/NodeInfo.h"
#include "nodes/FxParameters.h"
#include "nodes/FxSummary.h"

/**
 * Portée « oiseau sélectionné » des cibles MIDI et reprise douce des contrôleurs absolus.
 * Pur (sans UI) pour être testé dans app/test/interactions.cpp.
 *
 * Une cible NodeGain / NodeMute / NodeSolo / FxParameter / FxToggle dont le champ mac est vide
 * s'applique à l'oiseau sélectionné dans l'app (mixer, plan, KEY1, notes SelectNode / SelectPrev / SelectNext).
 */
namespace MidiScope
{
inline bool isScoped (MidiLearn::Target::Kind k)
{
    using K = MidiLearn::Target;
    return k == K::NodeGain || k == K::NodeMute || k == K::NodeSolo || k == K::FxParameter || k == K::FxToggle;
}
inline juce::String resolve (const MidiLearn::Target& t, const juce::String& selectedMac)
{
    return t.mac.isNotEmpty() ? t.mac : (isScoped (t.kind) ? selectedMac : juce::String());
}
/** Une bascule MIDI d'écho / réverb est refusée si l'oiseau n'annonce pas le module (sinon « sans réponse » sans fin). */
inline bool toggleAllowed (const NodeInfo& n, bool online, int parameter)
{
    if (parameter == FxParameters::DelayOn) return FxSummary::moduleAvailable (n, online, 2);
    if (parameter == FxParameters::ReverbOn) return FxSummary::moduleAvailable (n, online, 3);
    return true;
}

/** Reprise douce : après un changement d'oiseau, un contrôleur absolu n'agit que lorsqu'il a rejoint
 *  la valeur courante (±3 %) ou l'a traversée. La position physique est mémorisée par paramètre,
 *  indépendamment de l'oiseau. */
struct SoftTakeover
{
    static constexpr float kWindow = 0.03f;
    juce::String mac;
    std::map<int, float> physical;  // dernière position connue du contrôleur, par paramètre
    std::set<int> released;         // paramètres rattrapés depuis le dernier changement d'oiseau
    bool armed = false;

    void birdChanged (const juce::String& newMac) { mac = newMac; released.clear(); armed = true; }

    /** Vrai si le message doit être appliqué ; faux s'il est retenu en attendant le rattrapage. */
    bool accept (int parameter, float norm, float current)
    {
        const bool pending = armed && released.count (parameter) == 0;
        const auto it = physical.find (parameter);
        const bool crossed = it != physical.end() && (it->second - current) * (norm - current) <= 0.0f;
        physical[parameter] = norm;
        if (! pending) return true;
        if (std::abs (norm - current) <= kWindow || crossed) { released.insert (parameter); return true; }
        return false;
    }
};
} // namespace MidiScope
