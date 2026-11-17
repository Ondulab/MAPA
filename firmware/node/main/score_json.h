/*
 * Lecture des formats JSON `mapa-score` et `mapa-players` (docs/SPEC_0.3.md §5)
 * vers les structures du moteur. Portable (cJSON d'ESP-IDF), testé sur le Mac
 * (firmware/node/test/test_score_json.c). Toute valeur hors bornes refuse le
 * document entier : rien n'est appliqué à moitié.
 */
#pragma once

#include <stddef.h>

#include "playback.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Remplit `out` (clips dans out->clips, capacité out->cap). Retourne 0, ou -1
 * avec un message en français dans err. `max_voices` borne voices_reserved. */
int pb_score_parse(const char *json, size_t len, pb_score_t *out, int max_voices, char *err, size_t errlen);

/* Remplit les PB_PLAYERS définitions (absentes = non définies) et, si seqs n'est pas NULL, les séquences
 * (tableau de PB_PLAYERS, à allouer par l'appelant : ~2,5 Kio chacune, jamais sur une petite pile). */
int pb_players_parse(const char *json, size_t len, pb_player_def_t out[PB_PLAYERS], pb_sequence_t *seqs, char *err,
                     size_t errlen);

/* Nom de fichier acceptable à la racine de la SD (pas de chemin). */
int pb_valid_file_name(const char *name);

#ifdef __cplusplus
}
#endif
