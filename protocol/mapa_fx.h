#ifndef MAPA_FX_H
#define MAPA_FX_H
#include <stdbool.h>
#include <stdint.h>
#include "mapa_osc.h"
#ifdef __cplusplus
extern "C" {
#endif

#define MAPA_FX_BANDS 3
#define MAPA_FX_FILTERS 1
#define MAPA_FX_EQ 2
#define MAPA_FX_DELAY 4
#define MAPA_FX_REVERB 8
#define MAPA_FX_LIMITER 16
#define MAPA_FX_ALL 31
#define MAPA_FX_ARG_COUNT 29
typedef struct { float hz, db, q; } mapa_eq_band_t;
typedef struct {
    int32_t enabled;
    float hpf_hz, lpf_hz; /* 0 = désactivé, sinon 20..20000 Hz */
    mapa_eq_band_t eq[MAPA_FX_BANDS];
    int32_t limiter;
    float ceiling_db, release_ms;
    int32_t delay;
    float delay_ms, feedback, mix, tone_hz;
    int32_t reverb;
    float reverb_decay, reverb_damping, reverb_mix, reverb_predelay;
    int32_t filters_on, eq_on, modules;
} mapa_fx_config_t;

mapa_fx_config_t mapa_fx_defaults(void);
bool mapa_fx_valid(const mapa_fx_config_t *config);
bool mapa_fx_equal(const mapa_fx_config_t *a, const mapa_fx_config_t *b);
/* Paquet complet, validé avant toute modification : pas de configuration partielle. */
int mapa_fx_encode(uint8_t *out, size_t cap, int32_t revision, const mapa_fx_config_t *config);
bool mapa_fx_decode(const mapa_osc_msg_t *message, int32_t *revision, mapa_fx_config_t *config);
#ifdef __cplusplus
}
#endif
#endif
