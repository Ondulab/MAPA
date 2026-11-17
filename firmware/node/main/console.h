/*
 * Console série USB (UART0, le port USB de la carte, 115200 bauds) :
 * configuration d'un nœud sans réseau, depuis l'app (« Configurer par USB… »)
 * ou `tools/mapa_cli.py usb`. Une commande par ligne, réponses préfixées
 * « @mapa » pour se distinguer du journal. Cf. protocol/PROTOCOL.md.
 */
#pragma once

#include "esp_err.h"

esp_err_t console_start(void);
