/*
 * Partition et lecteurs de l'oiseau : réception (HTTP), vérification, mise en
 * place dans le moteur, et sauvegarde sur la SD (/sdcard/mapa/score.json,
 * players.json) pour qu'un oiseau redémarré les retrouve sans maître (R7).
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>

#define SCORE_STORE_MAX_BYTES (96 * 1024)

typedef enum { STORE_SCORE = 0, STORE_PLAYERS = 1 } store_kind_t;

/* Vérifie l'empreinte (hex, facultative : NULL ou ""), lit le JSON, l'applique
 * et l'écrit sur la SD. Retourne 0 si appliqué ; *persisted dit si la SD l'a
 * enregistré. -1 : refusé (err), -2 : moteur occupé (réessayer). */
int score_store_put(store_kind_t kind, const char *json, size_t len, const char *sha_hex, bool *persisted,
                    char sha_out[65], char *err, size_t errlen);

/* Résumé JSON de ce qui est en place. */
void score_store_summary(store_kind_t kind, char *buf, size_t len);

/* Au démarrage, après le montage de la SD et le lancement du moteur. */
void score_store_load(void);
