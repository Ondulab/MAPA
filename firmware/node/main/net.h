/*
 * Réseau du nœud : Wi-Fi station (sans économie d'énergie, pour la latence),
 * socket OSC/UDP sur le port 9000, hello périodique, client de synchro
 * d'horloge, exécution des commandes du maître. Cf. protocol/PROTOCOL.md.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "esp_err.h"
#include "mapa_protocol.h"

esp_err_t net_start(void);
bool net_wifi_connected(void);
/* Réseau injoignable : point d'accès de secours « MAPA-xxxx » ouvert. */
bool net_fallback_ap_active(void);
/* Adresse IP courante (station, sinon AP de secours), chaîne vide si aucune. */
void net_ip_string(char *out, size_t cap);
/* Un maître a répondu dans les 5 dernières secondes. */
bool net_master_online(void);
void net_send_key(int key, bool pressed);
/* Codec détecté, remonté dans /mapa/hello. */
void net_set_codec(mapa_codec_t codec);
