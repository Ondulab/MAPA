#pragma once
#include <JuceHeader.h>
#include "mapa_fx.h"

namespace FxSettings
{
/** Masque de modules toujours complet (31) côté app : les modules absents d'une ancienne session
 *  passent à OFF, même résultat audible, paramètres conservés. */
inline void adoptModules (mapa_fx_config_t& c)
{
    if (c.modules == MAPA_FX_ALL) return;
    if (! (c.modules & MAPA_FX_FILTERS)) c.filters_on = 0;
    if (! (c.modules & MAPA_FX_EQ)) c.eq_on = 0;
    if (! (c.modules & MAPA_FX_DELAY)) c.delay = 0;
    if (! (c.modules & MAPA_FX_REVERB)) c.reverb = 0;
    if (! (c.modules & MAPA_FX_LIMITER)) c.limiter = 0;
    c.modules = MAPA_FX_ALL;
}
inline juce::var toVar (const mapa_fx_config_t& c)
{
    auto* o = new juce::DynamicObject;
    o->setProperty ("enabled", c.enabled != 0);
    o->setProperty ("hpfHz", c.hpf_hz); o->setProperty ("lpfHz", c.lpf_hz);
    juce::Array<juce::var> bands;
    for (auto& b : c.eq) bands.add (juce::var (juce::Array<juce::var> { b.hz, b.db, b.q }));
    o->setProperty ("eq", bands);
    o->setProperty ("limiter", c.limiter != 0); o->setProperty ("ceilingDb", c.ceiling_db);
    o->setProperty ("releaseMs", c.release_ms); o->setProperty ("delay", c.delay != 0);
    o->setProperty ("delayMs", c.delay_ms); o->setProperty ("feedback", c.feedback);
    o->setProperty ("mix", c.mix); o->setProperty ("toneHz", c.tone_hz);
    o->setProperty ("reverb", c.reverb != 0); o->setProperty ("reverbDecay", c.reverb_decay);
    o->setProperty ("reverbDamping", c.reverb_damping); o->setProperty ("reverbMix", c.reverb_mix);
    o->setProperty ("reverbPredelay", c.reverb_predelay);
    o->setProperty ("filtersOn", c.filters_on != 0); o->setProperty ("eqOn", c.eq_on != 0);
    o->setProperty ("modules", c.modules);
    return juce::var (o);
}
/** Copie un module (0 filtres seuls, 1 égaliseur = filtres + EQ, 2 écho, 3 réverb, 4 limiteur ; -1 = tout) de src vers dst,
 *  masque complet. Depuis le 16/11/2026 l'interface ne connaît plus que l'égaliseur complet (1) ; 0 reste lisible. */
inline void copyModule (mapa_fx_config_t& dst, const mapa_fx_config_t& src, int module)
{
    switch (module)
    {
        case 0: dst.hpf_hz = src.hpf_hz; dst.lpf_hz = src.lpf_hz; dst.filters_on = src.filters_on; break;
        case 1: for (int i = 0; i < MAPA_FX_BANDS; ++i) dst.eq[i] = src.eq[i];
                dst.eq_on = src.eq_on; dst.hpf_hz = src.hpf_hz; dst.lpf_hz = src.lpf_hz; dst.filters_on = src.filters_on; break;
        case 2: dst.delay = src.delay; dst.delay_ms = src.delay_ms; dst.feedback = src.feedback; dst.mix = src.mix; dst.tone_hz = src.tone_hz; break;
        case 3: dst.reverb = src.reverb; dst.reverb_decay = src.reverb_decay; dst.reverb_damping = src.reverb_damping; dst.reverb_mix = src.reverb_mix; dst.reverb_predelay = src.reverb_predelay; break;
        case 4: dst.limiter = src.limiter; dst.ceiling_db = src.ceiling_db; dst.release_ms = src.release_ms; break;
        default: dst = src; break;
    }
    dst.modules = MAPA_FX_ALL;
}

/** Préréglage : un module ou la chaîne entière (module = -1), stocké dans la session (fxPresets). */
struct Preset { juce::String name; int module = -1; mapa_fx_config_t fx = mapa_fx_defaults(); };

inline mapa_fx_config_t fromVar (const juce::var& v);

/** Enveloppe d'échange (presse-papiers système, fichiers de préréglages) : {"format":"mapa-fx","module":n,"source":"…","fx":{…}}. */
inline juce::var toExchangeVar (const mapa_fx_config_t& c, int module, const juce::String& name)
{
    auto* o = new juce::DynamicObject;
    o->setProperty ("format", "mapa-fx"); o->setProperty ("module", module); o->setProperty ("source", name); o->setProperty ("fx", toVar (c));
    return juce::var (o);
}
inline bool fromExchangeVar (const juce::var& v, mapa_fx_config_t& c, int& module, juce::String& name)
{
    if (! v.isObject() || v.getProperty ("format", "").toString() != "mapa-fx" || ! v.getProperty ("fx", {}).isObject()) return false;
    module = (int) v.getProperty ("module", -1);
    if (module < -1 || module > 4) return false;
    name = v.getProperty ("source", "").toString().substring (0, 40);
    c = fromVar (v.getProperty ("fx", {}));
    return mapa_fx_valid (&c);
}
inline juce::var presetsToVar (const std::vector<Preset>& presets)
{
    juce::Array<juce::var> arr;
    for (const auto& p : presets) arr.add (toExchangeVar (p.fx, p.module, p.name));
    return arr;
}
inline std::vector<Preset> presetsFromVar (const juce::var& v)
{
    std::vector<Preset> out;
    if (auto* arr = v.getArray())
        for (const auto& e : *arr)
        {
            Preset p;
            if (fromExchangeVar (e, p.fx, p.module, p.name) && p.name.isNotEmpty()) out.push_back (p);
        }
    return out;
}

inline mapa_fx_config_t fromVar (const juce::var& v)
{
    auto c = mapa_fx_defaults();
    if (! v.isObject()) return c;
    c.enabled = (bool) v.getProperty ("enabled", true);
    c.hpf_hz = (float) v.getProperty ("hpfHz", 0); c.lpf_hz = (float) v.getProperty ("lpfHz", 0);
    const auto bands = v.getProperty ("eq", {});
    if (auto* arr = bands.getArray(); arr && arr->size() == MAPA_FX_BANDS)
        for (int i = 0; i < MAPA_FX_BANDS; ++i)
            if (auto* band = arr->getReference (i).getArray(); band && band->size() == 3)
                c.eq[i] = { (float) (*band)[0], (float) (*band)[1], (float) (*band)[2] };
    c.limiter = (bool) v.getProperty ("limiter", false);
    c.ceiling_db = (float) v.getProperty ("ceilingDb", c.ceiling_db);
    c.release_ms = (float) v.getProperty ("releaseMs", c.release_ms);
    c.delay = (bool) v.getProperty ("delay", false);
    c.delay_ms = (float) v.getProperty ("delayMs", c.delay_ms);
    c.feedback = (float) v.getProperty ("feedback", c.feedback);
    c.mix = (float) v.getProperty ("mix", c.mix); c.tone_hz = (float) v.getProperty ("toneHz", c.tone_hz);
    c.reverb = (bool) v.getProperty ("reverb", false);
    c.reverb_decay = (float) v.getProperty ("reverbDecay", c.reverb_decay);
    c.reverb_damping = (float) v.getProperty ("reverbDamping", c.reverb_damping);
    c.reverb_mix = (float) v.getProperty ("reverbMix", c.reverb_mix);
    c.reverb_predelay = (float) v.getProperty ("reverbPredelay", c.reverb_predelay);
    c.filters_on = (bool) v.getProperty ("filtersOn", true); c.eq_on = (bool) v.getProperty ("eqOn", true);
    c.modules = (int) v.getProperty ("modules", MAPA_FX_ALL);
    return mapa_fx_valid (&c) ? c : mapa_fx_defaults();
}
}
