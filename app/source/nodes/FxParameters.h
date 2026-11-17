#pragma once
#include <JuceHeader.h>
#include "mapa_fx.h"
#include "core/Text.h"

// Identifiants persistants communs au panneau et aux affectations MIDI. Ne jamais les renuméroter.
namespace FxParameters
{
// EqualizerOn (16/11/2026) : module « Égaliseur » de l'interface = filtres + EQ ensemble (les deux bits du protocole).
enum Id { Enabled=0, FiltersOn=1, EqOn=2, DelayOn=3, ReverbOn=4, LimiterOn=5, HpfOn=6, LpfOn=7, EqualizerOn=8,
          Hpf=100, Lpf=101, EqFirst=110, DelayTime=130, Feedback=131, Mix=132, Tone=133,
          Decay=140, Damping=141, ReverbMix=142, Predelay=143, Ceiling=150, Release=151 };
struct Spec { int id, module; juce::String name, unit; double low, high, step, centre; };
constexpr float kDefaultHpfHz = 80, kDefaultLpfHz = 12000; // fréquence reprise quand HpfOn / LpfOn réactive un filtre sans mémoire
constexpr double kFilterOffZone = 0.06; // part du trajet d'un contrôle de filtre réservée à la butée OFF

inline bool isFilter (int id) { return id == Hpf || id == Lpf; }
inline bool isToggle (int id) { return id >= Enabled && id <= EqualizerOn; }

inline std::vector<Spec> specs()
{
    std::vector<Spec> v {{Hpf,1,"Coupe-bas"," Hz",0,20000,1,1000}, {Lpf,1,"Coupe-haut"," Hz",0,20000,1,1000}};
    for (int i=0;i<3;++i) {
        const auto band="Bande "+juce::String(i+1);
        v.push_back({EqFirst+3*i,2,band+" · fréquence"_u8," Hz",20,20000,1,1000});
        v.push_back({EqFirst+3*i+1,2,band+" · gain"_u8," dB",-12,12,.1,0});
        v.push_back({EqFirst+3*i+2,2,band+" · largeur Q"_u8,"",.25,8,.01,1});
    }
    for (const auto& s : std::vector<Spec>{
        {DelayTime,4,"Temps"," ms",20,1000,1,250}, {Feedback,4,"Répétitions"_u8," %",0,85,1,0},
        {Mix,4,"Dosage"," %",0,60,1,0}, {Tone,4,"Tonalité"_u8," Hz",200,12000,1,3000},
        {Decay,8,"Durée"_u8," s",.2,8,.01,2}, {Damping,8,"Absorption des aigus"," %",0,100,1,0},
        {ReverbMix,8,"Dosage"," %",0,60,1,0}, {Predelay,8,"Pré-délai"_u8," ms",0,100,1,0},
        {Ceiling,16,"Plafond"," dBFS",-18,-.3,.1,0}, {Release,16,"Relâchement"_u8," ms",20,1000,1,100}}) v.push_back(s);
    return v;
}
inline const Spec* spec (int id)
{
    static const std::vector<Spec> all = specs();
    for (const auto& s : all) if (s.id == id) return &s;
    return nullptr;
}

/** Coupe-bas / coupe-haut : butée gauche = OFF (0), puis 20 Hz → 20 kHz en échelle logarithmique.
 *  Un seul contrôle, un seul geste ; 0 est la représentation protocole du filtre coupé (hpf_hz = 0). */
inline juce::NormalisableRange<double> filterRange()
{
    return juce::NormalisableRange<double> (0.0, 20000.0,
        [] (double, double, double norm) { if (norm <= kFilterOffZone) return 0.0; return 20.0 * std::pow (1000.0, (norm - kFilterOffZone) / (1.0 - kFilterOffZone)); },
        [] (double, double, double value) { if (value < 20) return 0.0; return kFilterOffZone + (1.0 - kFilterOffZone) * std::log (juce::jlimit (20.0, 20000.0, value) / 20.0) / std::log (1000.0); },
        [] (double, double, double value) { return value < 20 ? 0.0 : juce::jlimit (20.0, 20000.0, std::round (value)); });
}
inline juce::NormalisableRange<double> range(const Spec& s)
{
    if (isFilter (s.id)) return filterRange();
    juce::NormalisableRange<double> r(s.low,s.high,s.step);
    if(s.centre>s.low && s.centre<s.high && ! juce::exactlyEqual (s.centre, 0.0)) r.setSkewForCentre(s.centre);
    return r;
}
inline double get(const mapa_fx_config_t& c,int id)
{
    if(id>=EqFirst && id<EqFirst+9) { const auto& b=c.eq[(id-EqFirst)/3]; switch((id-EqFirst)%3){case 0:return b.hz;case 1:return b.db;default:return b.q;} }
    switch(id) {
        case Enabled:return c.enabled;case FiltersOn:return c.filters_on;case EqOn:return c.eq_on;
        case DelayOn:return c.delay;case ReverbOn:return c.reverb;case LimiterOn:return c.limiter;
        case HpfOn:return c.hpf_hz>0;case LpfOn:return c.lpf_hz>0;case EqualizerOn:return c.filters_on||c.eq_on;
        case Hpf:return c.hpf_hz;case Lpf:return c.lpf_hz; // 0 = OFF
        case DelayTime:return c.delay_ms;case Feedback:return 100*c.feedback;case Mix:return 100*c.mix;case Tone:return c.tone_hz;
        case Decay:return c.reverb_decay;case Damping:return 100*c.reverb_damping;case ReverbMix:return 100*c.reverb_mix;
        case Predelay:return c.reverb_predelay;case Ceiling:return c.ceiling_db;case Release:return c.release_ms;
    }
    return 0;
}
/** Bascule ou module actif : valeur non nulle (0 = OFF). */
inline bool isOn(const mapa_fx_config_t& c,int id) { return ! juce::exactlyEqual (get (c, id), 0.0); }
/** lastHpfHz / lastLpfHz : fréquence mémorisée par oiseau, reprise quand HpfOn / LpfOn réactive un filtre (identifiants MIDI conservés). */
inline void set(mapa_fx_config_t& c,int id,double value,float lastHpfHz=kDefaultHpfHz,float lastLpfHz=kDefaultLpfHz)
{
    const float f=(float)value;
    if(id>=EqFirst && id<EqFirst+9) {auto& b=c.eq[(id-EqFirst)/3];switch((id-EqFirst)%3){case 0:b.hz=f;break;case 1:b.db=f;break;default:b.q=f;}return;}
    switch(id) {
        case Enabled:c.enabled=f>=.5f;break;case FiltersOn:c.filters_on=f>=.5f;break;case EqOn:c.eq_on=f>=.5f;break;
        case EqualizerOn:c.filters_on=c.eq_on=f>=.5f;break;
        case DelayOn:c.delay=f>=.5f;break;case ReverbOn:c.reverb=f>=.5f;break;case LimiterOn:c.limiter=f>=.5f;break;
        case HpfOn:c.hpf_hz=f>=.5f ? (lastHpfHz>=20?lastHpfHz:kDefaultHpfHz) : 0;break;
        case LpfOn:c.lpf_hz=f>=.5f ? (lastLpfHz>=20?lastLpfHz:kDefaultLpfHz) : 0;break;
        case Hpf:c.hpf_hz=f<20?0:f;break;case Lpf:c.lpf_hz=f<20?0:f;break;
        case DelayTime:c.delay_ms=f;break;case Feedback:c.feedback=f/100;break;case Mix:c.mix=f/100;break;case Tone:c.tone_hz=f;break;
        case Decay:c.reverb_decay=f;break;case Damping:c.reverb_damping=f/100;break;case ReverbMix:c.reverb_mix=f/100;break;
        case Predelay:c.reverb_predelay=f;break;case Ceiling:c.ceiling_db=f;break;case Release:c.release_ms=f;break;
    }
}
inline bool setNormalized(mapa_fx_config_t& c,int id,float norm,float lastHpfHz=kDefaultHpfHz,float lastLpfHz=kDefaultLpfHz)
{
    if (const auto* s = spec (id)) { const auto r = range (*s); set(c,id,r.snapToLegalValue (r.convertFrom0to1(juce::jlimit(0.0,1.0,(double)norm))),lastHpfHz,lastLpfHz); return true; }
    return false;
}
/** Valeur normalisée 0..1 d'un paramètre (reprise douce MIDI, affichage). */
inline float normalized(const mapa_fx_config_t& c,int id)
{
    if (const auto* s = spec (id)) return (float) range (*s).convertTo0to1 (get (c, id));
    return 0;
}
}
