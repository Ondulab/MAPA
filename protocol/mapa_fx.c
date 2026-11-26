#include "mapa_fx.h"
#include "mapa_protocol.h"
#include <math.h>
#include <string.h>

mapa_fx_config_t mapa_fx_defaults(void)
{
    mapa_fx_config_t c = {0};
    c.enabled = 1;
    c.eq[0] = (mapa_eq_band_t){120, 0, 0.7071f};
    c.eq[1] = (mapa_eq_band_t){1000, 0, 1};
    c.eq[2] = (mapa_eq_band_t){6000, 0, 0.7071f};
    c.ceiling_db = -1;
    c.release_ms = 100;
    c.delay_ms = 250; c.feedback = .35f; c.mix = .25f; c.tone_hz = 5000;
    c.reverb_decay = 1.8f; c.reverb_damping = .45f; c.reverb_mix = .2f; c.reverb_predelay = 15;
    c.filters_on = c.eq_on = 1; c.modules = MAPA_FX_ALL;
    return c;
}
static bool range(float v, float lo, float hi) { return isfinite(v) && v >= lo && v <= hi; }
/* Égalité exacte voulue (identité de configuration), sans -Wfloat-equal. */
static bool same(float a, float b) { return a <= b && a >= b; }
bool mapa_fx_valid(const mapa_fx_config_t *c)
{
    if (!c || (c->enabled != 0 && c->enabled != 1) || (c->limiter != 0 && c->limiter != 1)) return false;
    if (!(same(c->hpf_hz, 0) || range(c->hpf_hz, 20, 20000)) ||
        !(same(c->lpf_hz, 0) || range(c->lpf_hz, 20, 20000))) return false;
    for (int i = 0; i < MAPA_FX_BANDS; ++i)
        if (!range(c->eq[i].hz, 20, 20000) || !range(c->eq[i].db, -12, 12) || !range(c->eq[i].q, .25f, 8)) return false;
    return range(c->ceiling_db, -18, -0.3f) && range(c->release_ms, 20, 1000)
        && (c->delay == 0 || c->delay == 1) && range(c->delay_ms, 20, 1000)
        && range(c->feedback, 0, .85f) && range(c->mix, 0, .6f) && range(c->tone_hz, 200, 12000)
        && (c->reverb == 0 || c->reverb == 1) && range(c->reverb_decay, .2f, 8)
        && range(c->reverb_damping, 0, 1) && range(c->reverb_mix, 0, .6f) && range(c->reverb_predelay, 0, 100)
        && (c->filters_on == 0 || c->filters_on == 1) && (c->eq_on == 0 || c->eq_on == 1)
        && c->modules >= 0 && (c->modules & ~MAPA_FX_ALL) == 0;
}
bool mapa_fx_equal(const mapa_fx_config_t *a, const mapa_fx_config_t *b)
{
    if (a->enabled != b->enabled || !same(a->hpf_hz, b->hpf_hz) || !same(a->lpf_hz, b->lpf_hz) ||
        a->limiter != b->limiter || !same(a->ceiling_db, b->ceiling_db) || !same(a->release_ms, b->release_ms) || a->delay != b->delay || !same(a->delay_ms, b->delay_ms) ||
        !same(a->feedback, b->feedback) || !same(a->mix, b->mix) || !same(a->tone_hz, b->tone_hz) ||
        a->reverb != b->reverb || !same(a->reverb_decay, b->reverb_decay) || !same(a->reverb_damping, b->reverb_damping) ||
        !same(a->reverb_mix, b->reverb_mix) || !same(a->reverb_predelay, b->reverb_predelay) ||
        a->filters_on != b->filters_on || a->eq_on != b->eq_on || a->modules != b->modules) return false;
    for (int i = 0; i < MAPA_FX_BANDS; ++i)
        if (!same(a->eq[i].hz, b->eq[i].hz) || !same(a->eq[i].db, b->eq[i].db) || !same(a->eq[i].q, b->eq[i].q)) return false;
    return true;
}
int mapa_fx_encode(uint8_t *out, size_t cap, int32_t revision, const mapa_fx_config_t *c)
{
    if (!mapa_fx_valid(c) || revision < 1) return -1;
    mapa_osc_arg_t args[MAPA_FX_ARG_COUNT] = {{.type='i', .v.i=revision}, {.type='i', .v.i=c->enabled},
                             {.type='f', .v.f=c->hpf_hz}, {.type='f', .v.f=c->lpf_hz}};
    for (int i = 0; i < MAPA_FX_BANDS; ++i) {
        args[4+3*i] = (mapa_osc_arg_t){.type='f', .v.f=c->eq[i].hz};
        args[5+3*i] = (mapa_osc_arg_t){.type='f', .v.f=c->eq[i].db};
        args[6+3*i] = (mapa_osc_arg_t){.type='f', .v.f=c->eq[i].q};
    }
    args[13] = (mapa_osc_arg_t){.type='i', .v.i=c->limiter};
    args[14] = (mapa_osc_arg_t){.type='f', .v.f=c->ceiling_db};
    args[15] = (mapa_osc_arg_t){.type='f', .v.f=c->release_ms};
    args[16] = (mapa_osc_arg_t){.type='i', .v.i=c->delay};
    args[17] = (mapa_osc_arg_t){.type='f', .v.f=c->delay_ms};
    args[18] = (mapa_osc_arg_t){.type='f', .v.f=c->feedback};
    args[19] = (mapa_osc_arg_t){.type='f', .v.f=c->mix};
    args[20] = (mapa_osc_arg_t){.type='f', .v.f=c->tone_hz};
    args[21] = (mapa_osc_arg_t){.type='i', .v.i=c->reverb};
    args[22] = (mapa_osc_arg_t){.type='f', .v.f=c->reverb_decay};
    args[23] = (mapa_osc_arg_t){.type='f', .v.f=c->reverb_damping};
    args[24] = (mapa_osc_arg_t){.type='f', .v.f=c->reverb_mix};
    args[25] = (mapa_osc_arg_t){.type='f', .v.f=c->reverb_predelay};
    args[26] = (mapa_osc_arg_t){.type='i', .v.i=c->filters_on};
    args[27] = (mapa_osc_arg_t){.type='i', .v.i=c->eq_on};
    args[28] = (mapa_osc_arg_t){.type='i', .v.i=c->modules};
    return mapa_osc_build_argv(out, cap, MAPA_OSC_FX_SET, args, MAPA_FX_ARG_COUNT);
}
bool mapa_fx_decode(const mapa_osc_msg_t *m, int32_t *revision, mapa_fx_config_t *config)
{
    /* Legacy clients can still send v1; they cannot change the new modules. */
    if (strcmp(m->address, MAPA_OSC_FX_SET) || (m->argc != 21 && m->argc != MAPA_FX_ARG_COUNT)) return false;
    for (int i = 0; i < m->argc; ++i)
        if (m->argv[i].type != ((i == 0 || i == 1 || i == 13 || i == 16 || i == 21 || i >= 26) ? 'i' : 'f')) return false;
    mapa_fx_config_t c = mapa_fx_defaults();
    c.enabled = m->argv[1].v.i; c.hpf_hz = m->argv[2].v.f; c.lpf_hz = m->argv[3].v.f;
    for (int i = 0; i < MAPA_FX_BANDS; ++i)
        c.eq[i] = (mapa_eq_band_t){m->argv[4+3*i].v.f, m->argv[5+3*i].v.f, m->argv[6+3*i].v.f};
    c.limiter = m->argv[13].v.i; c.ceiling_db = m->argv[14].v.f; c.release_ms = m->argv[15].v.f;
    c.delay=m->argv[16].v.i; c.delay_ms=m->argv[17].v.f; c.feedback=m->argv[18].v.f;
    c.mix=m->argv[19].v.f; c.tone_hz=m->argv[20].v.f;
    if (m->argc == MAPA_FX_ARG_COUNT) {
        c.reverb=m->argv[21].v.i; c.reverb_decay=m->argv[22].v.f; c.reverb_damping=m->argv[23].v.f;
        c.reverb_mix=m->argv[24].v.f; c.reverb_predelay=m->argv[25].v.f;
        c.filters_on=m->argv[26].v.i; c.eq_on=m->argv[27].v.i; c.modules=m->argv[28].v.i;
    }
    if (!mapa_fx_valid(&c) || m->argv[0].v.i < 1) return false;
    *revision = m->argv[0].v.i; *config = c;
    return true;
}
