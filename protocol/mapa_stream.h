/*
 * MAPA — flux audio diffusé (voie C de la spatialisation, plan 0.3, lot 5).
 * Codec IMA-ADPCM mono (4:1) et paquets UDP (port MAPA_PORT_STREAM), partagés
 * par l'app (émission) et le firmware (réception). C99 portable, testé sur le Mac.
 *
 * Un paquet = mapa_stream_header_t + [ADPCM : i16 prédicteur, u8 index, u8 0]
 *             + charge utile (n_samples/2 octets en ADPCM, 2*n en PCM16).
 * Chaque paquet porte l'état du codec : il se décode seul (une perte ne se
 * propage pas). seq croît d'un paquet à l'autre ; t_master_first = date maître
 * du premier échantillon (l'émetteur la donne d'après sa propre horloge audio).
 */
#ifndef MAPA_STREAM_H
#define MAPA_STREAM_H

#include <stddef.h>
#include <stdint.h>

#include "mapa_protocol.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MAPA_STREAM_FRAMES 480 /* 10 ms à 48 kHz par paquet */
#define MAPA_STREAM_MAX_PACKET (sizeof(mapa_stream_header_t) + 4 + 2 * MAPA_STREAM_FRAMES)

typedef struct {
    int16_t predictor;
    uint8_t index;
} mapa_adpcm_state_t;

void mapa_adpcm_encode(mapa_adpcm_state_t *st, const int16_t *in, int n, uint8_t *out);  /* n pair, n/2 octets */
void mapa_adpcm_decode(mapa_adpcm_state_t *st, const uint8_t *in, int n, int16_t *out);  /* n échantillons     */

/* Construit un paquet ; retourne sa taille, 0 si `cap` est trop petit. `st` avance (état du codec). */
size_t mapa_stream_build(uint8_t *buf, size_t cap, uint32_t seq, int64_t t_master_first, uint8_t format,
                         const int16_t *pcm, int n, mapa_adpcm_state_t *st);

/* Lit un paquet : en-tête et échantillons (au plus `cap`). Retourne le nombre d'échantillons, -1 si invalide. */
int mapa_stream_parse(const uint8_t *buf, size_t len, mapa_stream_header_t *hdr, int16_t *pcm, int cap);

#ifdef __cplusplus
}
#endif

#endif
