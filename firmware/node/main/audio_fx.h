#pragma once
#include "mapa_fx.h"

/* No allocation, locks or OS calls; owned exclusively by the audio task. */
typedef struct {
    float b0, b1, b2, a1, a2, z1[2], z2[2];
    bool active;
} mapa_biquad_t;
typedef struct { mapa_biquad_t filters[5]; } mapa_fx_bank_t;
#define MAPA_REVERB_LINE_CAP 576
#define MAPA_REVERB_PRE_CAP 1202
#define MAPA_REVERB_DIFF_CAP 96
#define MAPA_REVERB_SAMPLES (4*MAPA_REVERB_LINE_CAP + 2*MAPA_REVERB_PRE_CAP + 4*MAPA_REVERB_DIFF_CAP)
typedef struct {
    mapa_fx_config_t current, target;
    mapa_fx_bank_t bank[2];
    int front, transition, transition_length;
    float rate, ceiling, release, limiter_gain, smooth;
    float *delay_buffer; /* supplied by owner, stereo, >= rate + 1 frames */
    int delay_capacity, delay_write, delay_valid;
    float delay_old, delay_new, delay_mix, delay_feedback, delay_tone, delay_lp[2];
    int delay_transition;
    float *reverb_buffer;
    int rev_length[4], rev_pos[4], rev_valid[4], diff_pos[4], diff_valid[4];
    int pre_pos, pre_valid, pre_old, pre_new, pre_transition;
    float rev_lp[4], rev_gain[4], rev_goal[4], rev_mix, rev_alpha;
    float rev_rate, rev_input[2][2], rev_output[2], rev_step[2];
    int rev_phase;
} mapa_audio_fx_t;

void mapa_audio_fx_init(mapa_audio_fx_t *fx, float sample_rate, const mapa_fx_config_t *config);
bool mapa_audio_fx_set(mapa_audio_fx_t *fx, const mapa_fx_config_t *config);
void mapa_audio_fx_filter(mapa_audio_fx_t *fx, float *left, float *right);
/* Called after fader/fade and identify signal, before I2S conversion. Stereo-linked. */
void mapa_audio_fx_limit(mapa_audio_fx_t *fx, float *left, float *right);

void mapa_audio_fx_delay_buffer(mapa_audio_fx_t *fx, float *buffer, int frames);
void mapa_audio_fx_reverb_buffer(mapa_audio_fx_t *fx, float *buffer, int samples);
void mapa_audio_fx_clear(mapa_audio_fx_t *fx);
