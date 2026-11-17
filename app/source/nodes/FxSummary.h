#pragma once
#include <JuceHeader.h>
#include "nodes/FxParameters.h"
#include "nodes/FxStatus.h"
#include "core/Text.h"

/** Noms, bits et résumés lisibles de la chaîne FX, partagés par le panneau Effets et le mixer. */
namespace FxSummary
{
constexpr int kModules = 5;
constexpr int bits[kModules] { MAPA_FX_FILTERS, MAPA_FX_EQ, MAPA_FX_DELAY, MAPA_FX_REVERB, MAPA_FX_LIMITER };
constexpr int ids[kModules] { FxParameters::FiltersOn, FxParameters::EqOn, FxParameters::DelayOn, FxParameters::ReverbOn, FxParameters::LimiterOn };
constexpr int capabilityBits[kModules] { 0, 0, 2, 4, 0 }; // fx_caps : bit 2 écho, bit 4 réverbération

inline const juce::String& name (int module)
{
    static const juce::String n[kModules] { "Filtres", "Égaliseur"_u8, "Écho"_u8, "Réverbération"_u8, "Limiteur" };
    return n[juce::jlimit (0, kModules - 1, module)];
}
inline const juce::String& shortName (int module)
{
    static const juce::String n[kModules] { "Filtres", "Égaliseur"_u8, "Écho"_u8, "Réverb"_u8, "Limiteur" };
    return n[juce::jlimit (0, kModules - 1, module)];
}

/** Modules tels que l'interface les montre depuis le 16/11/2026 : l'égaliseur réunit filtres et EQ (une courbe, un ON).
 *  colonne → index de module de données (copie, préréglages, capacités) et bascule (ON / OFF, MIDI). */
constexpr int kColumns = 4;
constexpr int columnModule[kColumns] { 1, 2, 3, 4 };
constexpr int columnToggle[kColumns] { FxParameters::EqualizerOn, FxParameters::DelayOn, FxParameters::ReverbOn, FxParameters::LimiterOn };
inline const juce::String& columnTag (int column)
{
    static const juce::String n[kColumns] { "EQ", "Éc"_u8, "Rv", "Li" };
    return n[juce::jlimit (0, kColumns - 1, column)];
}

inline bool moduleOn (const mapa_fx_config_t& c, int module) { return FxParameters::isOn (c, ids[module]); }
inline bool columnOn (const mapa_fx_config_t& c, int column) { return FxParameters::isOn (c, columnToggle[column]); }
inline bool anyModuleOn (const mapa_fx_config_t& c)
{
    for (int i = 0; i < kModules; ++i) if (moduleOn (c, i)) return true;
    return false;
}
/** Le nœud annonce-t-il ce module ? (toujours vrai hors ligne ou sans protocole FX v2 : on ne sait pas) */
inline bool moduleAvailable (const NodeInfo& n, bool online, int module)
{
    if (! capabilityBits[module] || ! online || n.fxProtocol != MAPA_FX_PROTOCOL_VERSION) return true;
    return (n.fxCapabilities & capabilityBits[module]) != 0;
}

inline juce::String hzText (float hz)
{
    if (hz >= 1000) return juce::String (hz / 1000, hz >= 10000 ? 0 : 1).trimCharactersAtEnd ("0").trimCharactersAtEnd (".") + " k";
    return juce::String ((int) hz) + " Hz";
}
inline juce::String filterText (float hz) { return hz < 20 ? juce::String ("OFF") : hzText (hz); }
inline juce::String dbText (float db) { return (db > 0 ? "+" : "") + juce::String (db, 1) + " dB"; }

/** Deux lignes de résumé par module : ce qu'on doit lire sans ouvrir le détail. */
inline std::pair<juce::String, juce::String> lines (int module, const mapa_fx_config_t& c, const FxStatus::State& s)
{
    switch (module)
    {
        case 0: return { "coupe-bas " + filterText (c.hpf_hz), "coupe-haut " + filterText (c.lpf_hz) };
        case 1:
        {
            int loud = -1; float best = .05f; int flat = 0;
            for (int i = 0; i < MAPA_FX_BANDS; ++i)
            {
                if (std::abs (c.eq[i].db) < .05f) ++flat;
                else if (std::abs (c.eq[i].db) > best) { best = std::abs (c.eq[i].db); loud = i; }
            }
            if (loud < 0) return { "plat", "" };
            return { dbText (c.eq[loud].db) + " @ " + hzText (c.eq[loud].hz),
                     flat == MAPA_FX_BANDS - 1 ? juce::String (flat) + " bandes plates" : flat == 1 ? juce::String ("1 bande plate") : flat == 0 ? juce::String ("3 bandes actives") : juce::String() };
        }
        case 2: return { juce::String ((int) c.delay_ms) + " ms · "_u8 + juce::String ((int) std::round (100 * c.feedback)) + " %", "dosage " + juce::String ((int) std::round (100 * c.mix)) + " %" };
        case 3: return { juce::String (c.reverb_decay, 1) + " s · "_u8 + juce::String ((int) std::round (100 * c.reverb_mix)) + " %", "pré-délai "_u8 + juce::String ((int) c.reverb_predelay) + " ms" };
        default: return { juce::String (c.ceiling_db, 1) + " dBFS · "_u8 + juce::String ((int) c.release_ms) + " ms",
                          s.kind == FxStatus::Confirmed && s.limiterActive ? "réduction "_u8 + FxStatus::formatReduction (s.reductionDb) : juce::String() };
    }
}
/** Une seule ligne compacte (tableaux). */
inline juce::String line (int module, const mapa_fx_config_t& c, const FxStatus::State& s)
{
    switch (module)
    {
        case 0: return filterText (c.hpf_hz) + " · "_u8 + filterText (c.lpf_hz);
        case 2: return juce::String ((int) c.delay_ms) + " ms · "_u8 + juce::String ((int) std::round (100 * c.mix)) + " %";
        case 3: return juce::String (c.reverb_decay, 1) + " s · "_u8 + juce::String ((int) std::round (100 * c.reverb_mix)) + " %";
        case 4: return juce::String (c.ceiling_db, 1) + " dBFS";
        default: return lines (module, c, s).first;
    }
}
} // namespace FxSummary
