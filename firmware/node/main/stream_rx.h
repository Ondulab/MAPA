/*
 * Réception du flux diffusé (voie C, plan 0.3 lot 5) : tampon de gigue indexé
 * par le temps maître. Code portable, testé sur le Mac (test/test_stream_rx.c).
 *
 * Chaque échantillon a un indice absolu = t_maître_us × 48 000 / 10⁶. Le paquet
 * reçu s'écrit à son indice dans un anneau (taille puissance de 2) ; un octet
 * « tour » par case dit à quel passage de l'anneau la case appartient, donc si
 * elle est valide. La tâche audio lit à l'indice de son instant de sortie :
 * - un curseur fractionnaire suit cet indice (correction ±1000 ppm, absorbe la
 *   dérive entre l'horloge DAC et l'horloge maître) ; écart > 20 ms = recalage ;
 * - un trou (paquet perdu ou en retard) est masqué : fondu de 1 ms vers le
 *   silence, puis fondu de 1 ms au retour des données (pas de clic) ;
 * - sans données pendant 200 ms, le flux est inactif (rien n'est mélangé).
 *
 * Un écrivain (tâche réseau) et un lecteur (tâche audio) : le tour est publié
 * après l'échantillon (barrière release/acquire).
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define STREAM_RX_FADE 48         /* 1 ms */
#define STREAM_RX_RESYNC 960      /* 20 ms */
#define STREAM_RX_IDLE 9600       /* 200 ms sans données */

typedef struct {
    int16_t *ring;
    uint8_t *lap;
    uint32_t cap; /* puissance de 2 */
    /* écrivain */
    int64_t newest;     /* indice après le dernier échantillon reçu */
    uint32_t first_seq, last_seq, in_window, lost_base;
    bool have_seq;
    /* lecteur */
    double pos;
    bool locked;
    float env;          /* masquage : 0 (silence) -> 1 */
    float hold;         /* dernier échantillon lu (masquage) */
    int64_t read_idx;   /* position publiée pour l'écrivain */
    /* compteurs (lecture libre, approximatifs) */
    uint32_t packets, lost, late, resyncs, concealed;
} stream_rx_t;

void stream_rx_init(stream_rx_t *s, int16_t *ring, uint8_t *lap, uint32_t cap_pow2);
int64_t stream_rx_index(int64_t t_master_us);
/* Écrit n échantillons à partir de l'indice abs ; seq sert à compter les pertes. */
void stream_rx_write(stream_rx_t *s, uint32_t seq, int64_t abs, const int16_t *pcm, int n);
/* Ajoute (× gain) au bus mono out[n] le flux à partir de l'indice target. Retourne true si actif. */
bool stream_rx_mix(stream_rx_t *s, int64_t target, float *out, int n, float gain);

#ifdef __cplusplus
}
#endif
