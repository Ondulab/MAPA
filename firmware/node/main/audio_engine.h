/*
 * Moteur audio du nœud (mode 1 : lecture SD synchronisée).
 *
 * - Tâche `audio_out` (cœur 1, priorité max) : rend des blocs de 5 ms,
 *   applique gain (rampe), bip d'identification, vumètre, et écrit en I2S.
 * - Tâche `sd_reader` : ouvre le WAV, remplit un anneau (PSRAM si dispo).
 *
 * Synchro : chaque trame écrite en I2S a une date de sortie connue grâce au
 * callback DMA `on_sent` (horodatage esp_timer). Le démarrage se fait à
 * l'échantillon près sur t_start (temps maître), puis une boucle fermée
 * compare la position lue à la position attendue et ajuste en continu la
 * vitesse de lecture (rééchantillonnage linéaire, ±500 ppm max, régulateur PI) :
 * aucun échantillon supprimé, donc aucun clic. Saut franc seulement au-delà
 * de 20 ms (coupure, rattrapage).
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "mapa_protocol.h"

esp_err_t audio_engine_start(mapa_codec_t codec);

/* file "" = fichier par défaut de la SD. t_start_master en us (temps maître). */
void audio_play(const char *file, int64_t t_start_master, int64_t pos_smp, bool loop);
/* t_master 0 = maintenant. */
void audio_stop(int64_t t_master, int fade_ms);
void audio_set_gain(float gain, int ramp_ms);
void audio_identify(int duration_ms);
void audio_beep(float freq_hz, int duration_ms);

mapa_state_t audio_state(void);
/* Niveau depuis le dernier appel (puis remise à zéro). */
void audio_get_meter(float *rms, float *peak);
/* Correction de vitesse de lecture en cours (ppm, asservissement de synchro). */
float audio_get_rate_ppm(void);
/* Diagnostic : mode 0 = arrêt, 1 = sinus 1 kHz à `dbfs`, 2 = 1 LSB continu. */
void audio_diag_tone(int mode, float dbfs);
/* Diagnostic : fréquence du sinus de test (défaut 1000 Hz). */
void audio_diag_tone_freq(float freq_hz);
/* Diagnostic : source d'horloge I2S (APLL ou PLL standard), appliquée à chaud. */
void audio_diag_clock(bool apll);
/* Diagnostic : variante d'interface I2S 0..5 (normale, BCLK inv., WS inv., LJ, broches permutées, MCLK inv.). */
void audio_diag_variant(int v);
int audio_diag_variant_count(void);
/* Diagnostic : relit les broches I2S et journalise le train de bits (motif connu). */
void audio_diag_probe(void);
/* Diagnostic : sauts de synchro (> 20 ms), sous-alimentations SD, sous-alimentations I2S. */
void audio_get_stats(uint32_t *sync_corrections, uint32_t *sd_underruns, uint32_t *i2s_underruns,
                     int32_t *last_error_frames);
