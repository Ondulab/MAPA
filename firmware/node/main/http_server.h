/*
 * Serveur HTTP du nœud (port 80) :
 *   GET    /info            état JSON
 *   GET    /files           liste JSON des fichiers de la SD
 *   PUT    /files/<nom>     écrit un fichier sur la SD (via .part puis renommage)
 *   DELETE /files/<nom>
 *   POST   /ota             nouveau firmware (.bin), redémarre en cas de succès
 */
#pragma once

#include "esp_err.h"

esp_err_t http_server_start(void);
