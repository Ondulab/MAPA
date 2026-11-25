/*
 * Moteur audio du nœud (firmware 0.3 : voix multiples, lecteurs, partition).
 *
 * - Tâche `audio_out` (cœur 1, priorité max) : rend des blocs de 5 ms. Le
 *   mélange des voix vient de playback.c (portable, testé sur le Mac) ; ici
 *   s'ajoutent effets, gain (rampe), bip d'identification, vumètre, I2S.
 * - Tâche `sd_reader` : ouvre les WAV demandés par les voix et remplit leurs
 *   anneaux (PSRAM).
 *
 * Synchro : chaque trame écrite en I2S a une date de sortie connue grâce au
 * callback DMA `on_sent` (horodatage esp_timer) ; playback.c compare son
 * horloge de pièce au temps maître et ajuste en continu la vitesse de lecture
 * (±500 ppm, régulateur PI), sans supprimer d'échantillon. Saut franc au-delà
 * de 20 ms (coupure, rattrapage).
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "mapa_fx.h"
#include "mapa_protocol.h"
#include "playback.h"

esp_err_t audio_engine_start(mapa_codec_t codec);

/* Compatibilité v1 : un fichier ("" = défaut de la SD) joué comme une
 * partition à un clip ; t_start_master en us (temps maître). */
void audio_play(const char *file, int64_t t_start_master, int64_t pos_smp, bool loop);
/* t_master 0 = maintenant. */
void audio_stop(int64_t t_master, int fade_ms);
void audio_set_gain(float gain, int ramp_ms);
void audio_identify(int duration_ms);

/* v2 : commandes (transport, lecteurs), état, partition, lecteurs. */
bool audio_post(const pb_cmd_t *cmd);
void audio_status(pb_status_t *out);
pb_score_t *audio_score_acquire(void);
void audio_score_submit(pb_score_t *score);
void audio_score_release(pb_score_t *score);
bool audio_players_submit(const pb_player_def_t defs[PB_PLAYERS], const pb_sequence_t *seqs);
int audio_voices(void);

/* Flux diffusé (voie C, UDP MAPA_PORT_STREAM) : paquet décodé -> tampon de gigue. */
typedef struct {
    bool active;
    uint32_t packets, lost, late, resyncs, concealed;
} audio_stream_stats_t;
void audio_stream_write(uint32_t seq, int64_t t_master_first, const int16_t *pcm, int n);
void audio_stream_stats(audio_stream_stats_t *out);

mapa_state_t audio_state(void);
/* Niveau depuis le dernier appel (puis remise à zéro). */
void audio_get_meter(float *rms, float *peak);
/* Correction de vitesse de lecture en cours (ppm, asservissement de synchro). */
float audio_get_rate_ppm(void);
void audio_get_stats(uint32_t *sync_corrections, uint32_t *sd_underruns, uint32_t *i2s_underruns,
                     int32_t *last_error_frames);

/* Configurations atomiques en RAM, restaurées par le maître depuis la session. */
bool audio_set_fx(const mapa_fx_config_t *config, int32_t revision);
void audio_get_fx(mapa_fx_config_t *config, int32_t *revision, float *limiter_gain, uint32_t *render_max_us);
/* Durée de rendu maximale d'un bloc de 5 ms (us) depuis l'appel précédent, et moyenne
 * dans *mean_us, puis remise à zéro. */
uint32_t audio_take_render_window_max(uint32_t *mean_us);
/* Pile minimale restée libre (octets) de la tâche audio depuis son démarrage. */
uint32_t audio_stack_free_min(void);

int audio_fx_capabilities(void);
/* Écrit les effets sur la SD s'ils ont changé (appelé toutes les 2 s par la tâche réseau). */
void audio_fx_save_if_changed(void); /* bit 0 : correction, bit 1 : délai (PSRAM) */
