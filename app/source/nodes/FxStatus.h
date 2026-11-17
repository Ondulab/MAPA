#pragma once
#include <JuceHeader.h>
#include "nodes/NodeInfo.h"
#include "core/Text.h"
#include "mapa_protocol.h"

/**
 * État de la chaîne FX d'un oiseau vu du maître, calculé sans UI pour être testable
 * (app/test/interactions.cpp) et partagé par le panneau Effets et les tranches du mixer.
 *
 * Confirmé : l'accusé (/mapa/fx/state) porte la révision courante et a moins de 1,5 s.
 * Envoi : révision en cours de transmission depuis moins de 2 s.
 * Sans réponse : plus de 2 s sans accusé de la révision courante (nœud qui refuse ou ne répond plus).
 */
namespace FxStatus
{
enum Kind { Offline, OldFirmware, Sending, NoResponse, Confirmed };
constexpr double kAckFreshMs = 1500;   // accusé considéré valable
constexpr double kNoResponseMs = 2000; // au-delà : « sans réponse »

struct State
{
    Kind kind = Offline;
    double waitingMs = 0;      // Envoi / Sans réponse : temps écoulé depuis le dernier événement sûr
    float reductionDb = 0;     // Confirmé, limiteur actif : réduction instantanée
    bool limiterActive = false;
};

inline bool limiterActive (const mapa_fx_config_t& c)
{
    return c.enabled && c.limiter && (c.modules & MAPA_FX_LIMITER);
}

inline float reductionDb (float limiterGain)
{
    return juce::jmax (0.0f, -juce::Decibels::gainToDecibels (juce::jlimit (0.0f, 1.0f, limiterGain), -60.0f));
}

inline State of (const NodeInfo& n, double nowMs, double timeoutMs)
{
    State s;
    s.limiterActive = limiterActive (n.fx);
    if (! n.isOnline (nowMs, timeoutMs)) { s.kind = Offline; return s; }
    if (n.fxProtocol != MAPA_FX_PROTOCOL_VERSION) { s.kind = OldFirmware; return s; }
    if (n.fxAck == n.fxRevision && nowMs - n.fxAckMs <= kAckFreshMs)
    {
        s.kind = Confirmed;
        s.reductionDb = s.limiterActive ? reductionDb (n.limiterGain) : 0.0f;
        return s;
    }
    s.waitingMs = juce::jmax (0.0, nowMs - juce::jmax (n.fxChangedMs, n.fxAckMs));
    s.kind = s.waitingMs > kNoResponseMs ? NoResponse : Sending;
    return s;
}

/** Maximum retenu pendant holdMs (barre de réduction : trait de crête). */
struct PeakHold
{
    float peak = 0; double untilMs = 0;
    float update (float value, double nowMs, double holdMs = 2000)
    {
        if (value >= peak || nowMs > untilMs) { peak = value; untilMs = nowMs + holdMs; }
        return peak;
    }
};

inline juce::String formatReduction (float db) { return juce::String (db, 1) + " dB"; }
inline juce::String formatSeconds (double ms) { return juce::String ((int) std::round (ms / 1000.0)) + " s"; }

/** Ligne d'état du panneau. */
inline juce::String text (const State& s)
{
    switch (s.kind)
    {
        case Offline:     return "Hors ligne"_u8;
        case OldFirmware: return "Firmware trop ancien (0.2.5 requis)"_u8;
        case Sending:     return "Envoi des réglages…"_u8;
        case NoResponse:  return "Sans réponse depuis "_u8 + formatSeconds (s.waitingMs);
        case Confirmed:   return s.limiterActive ? "Réglages confirmés · réduction "_u8 + formatReduction (s.reductionDb)
                                                 : juce::String ("Réglages confirmés"_u8);
    }
    return {};
}

/** Version courte pour les tableaux et les tranches. */
inline juce::String shortText (const State& s)
{
    switch (s.kind)
    {
        case Offline:     return "hors ligne";
        case OldFirmware: return "firmware ancien";
        case Sending:     return "envoi…"_u8;
        case NoResponse:  return "sans réponse "_u8 + formatSeconds (s.waitingMs);
        case Confirmed:   return "confirmé"_u8;
    }
    return {};
}
} // namespace FxStatus
