/*
 * Serveur HTTP du nœud (port 80) :
 *   GET    /info            état JSON
 *   GET    /files           liste JSON des fichiers de la SD
 *   PUT    /files/<nom>     écrit un fichier sur la SD (via .part puis renommage)
 *   DELETE /files/<nom>
 *   POST   /ota             nouveau firmware (.bin), redémarre en cas de succès
 *   GET    /wifi            page de réglage du réseau (navigateur, AP de secours)
 *   POST   /wifi            ssid=…&password=… (formulaire), mémorise et redémarre
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "esp_err.h"
#include "mapa_config.h"

esp_err_t http_server_start(void);
