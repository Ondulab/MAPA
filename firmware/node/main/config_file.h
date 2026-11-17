#pragma once

#include <stdbool.h>
#include <stddef.h>

/* Format portable de mapa.cfg ; pas de troncature ni de secret dans les erreurs. */
typedef struct {
    char ssid[33], password[64], name[32];
    bool has_wifi, has_name;
} config_file_t;

enum { CONFIG_FILE_OK = 0, CONFIG_FILE_ABSENT = 1, CONFIG_FILE_INVALID = -1, CONFIG_FILE_IO = -2 };

int config_file_read(const char *path, config_file_t *cfg);
/* Ne crée pas le fichier s'il est absent. Conserve commentaires, nom et clés inconnues.
 * Écriture temporaire + sauvegarde de l'ancien fichier (rename FAT sans écrasement).
 * En cas de coupure avant installation, read() rétablit la sauvegarde. */
int config_file_write_wifi(const char *path, const char *ssid, const char *password);
int config_file_write_name(const char *path, const char *name);
