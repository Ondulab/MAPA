#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "esp_err.h"

#define SDCARD_BASE "/sdcard"

/* Monte la microSD (SDMMC 1 bit) sur /sdcard et cherche le fichier par défaut. */
esp_err_t sdcard_mount(void);
bool sdcard_mounted(void);
/* Premier .wav de la racine (ordre alphabétique), "" si aucun. */
const char *sdcard_default_file(void);
void sdcard_rescan(void);
/* Espace libre en Mo, -1 si pas de carte. */
int sdcard_free_mb(void);
/* Phase 0 : débit de lecture séquentielle (Mo/s) sur le fichier par défaut. */
float sdcard_bench_read(size_t max_bytes, size_t chunk);
/* Débit d'écriture séquentielle (Mo/s) : fichier temporaire, effacé ensuite. */
float sdcard_bench_write(size_t bytes, size_t chunk);
/* Nom de fichier sûr pour la racine de la SD (pas de '/', pas de "..") ? */
bool sdcard_valid_name(const char *name);
