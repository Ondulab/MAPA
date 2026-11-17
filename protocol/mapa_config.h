#pragma once

#include <stdbool.h>
#include <stddef.h>
#include "mapa_protocol.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Formulaire UTF-8 : 1 = trouvé, 0 = absent, -1 = invalide (jamais tronqué).
 * Rejette aussi les doublons, % mal formés, NUL et caractères de contrôle. */
int mapa_form_field(const char *body, const char *key, char *out, size_t cap);
bool mapa_wifi_valid(const char *ssid, const char *password);

typedef struct {
    char text[MAPA_USB_LINE_CAP];
    size_t size;
    bool discard;
} mapa_serial_line_t;

/* 1 = ligne prête, -1 = ligne rejetée, 0 = en attente. Ignore CR (CRLF).
 * Une ligne trop longue est jetée EN ENTIER jusqu'au prochain LF. */
int mapa_serial_line_feed(mapa_serial_line_t *line, unsigned char c);

#ifdef __cplusplus
}
#endif
