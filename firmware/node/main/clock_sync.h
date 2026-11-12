/*
 * Synchro d'horloge nœud -> maître (type NTP simplifié, cf. PROTOCOL.md).
 *
 * Le nœud envoie /mapa/sync/ping t1 (horloge locale) ; le maître répond
 * /mapa/sync/pong t1 t2 t3 (t2/t3 horloge maître) ; le nœud note t4.
 *   rtt    = (t4 - t1) - (t3 - t2)
 *   offset = ((t2 - t1) + (t3 - t4)) / 2      (= maître - local)
 *
 * Filtrage en deux étages :
 *  1. tri : le RTT minimal des 16 derniers échanges (4 s) sert de référence ;
 *     seuls les échanges dont le RTT en est proche (peu retardés par les
 *     files d'attente Wi-Fi) sont retenus ;
 *  2. régression linéaire sur les 64 derniers échanges retenus (~1 min) :
 *     offset et dérive (ppm). L'estimation varie continûment (quelques us
 *     par échange) et s'évalue à n'importe quel instant.
 * Un saut > 50 ms (maître redémarré) réinitialise tout.
 *
 * Code portable (testé sur le Mac : firmware/node/test/test_clock_sync.c).
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define CLOCK_SYNC_WINDOW 16
#define CLOCK_SYNC_HISTORY 64

typedef struct {
    int64_t rtt_us;
    int64_t offset_us;
    int64_t t_local_us; /* t4 */
} clock_sync_sample_t;

typedef struct {
    clock_sync_sample_t s[CLOCK_SYNC_WINDOW]; /* tous les échanges récents */
    int n;
    int head;
    clock_sync_sample_t h[CLOCK_SYNC_HISTORY]; /* échanges retenus */
    int hn;
    int hhead;
    /* modèle : offset(t) = off_ref + freq * (t - t_ref) */
    double off_ref_us;
    double freq;       /* dérive maître/local, sans unité (1e-6 = 1 ppm) */
    int64_t t_ref_us;
    bool locked;
    bool valid;
    int32_t rtt_us;    /* RTT de l'échantillon retenu */
    uint32_t resets;
    uint32_t count;
} clock_sync_t;

void clock_sync_reset(clock_sync_t *cs);
/* Retourne true si l'échantillon a été accepté. */
bool clock_sync_add(clock_sync_t *cs, int64_t t1, int64_t t2, int64_t t3, int64_t t4);
/* Offset estimé (maître - local, us) à l'instant local t. */
int64_t clock_sync_offset_at(const clock_sync_t *cs, int64_t t_local_us);

/* --- Instance globale du nœud (thread-safe, firmware uniquement) -------- */
void clock_sync_global_reset(void);
void clock_sync_global_add(int64_t t1, int64_t t2, int64_t t3, int64_t t4);
bool clock_sync_global_valid(void);
/* Offset à l'instant présent. */
int64_t clock_sync_global_offset_us(void);
int32_t clock_sync_global_rtt_us(void);
float clock_sync_global_drift_ppm(void);
/* Temps maître estimé maintenant (us). Si pas de synchro : temps local. */
int64_t clock_master_now_us(void);
