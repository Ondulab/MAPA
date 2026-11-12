/*
 * LED + touche KEY1.
 *  LED : clignote lentement tant que le Wi-Fi n'est pas connecté, fixe une
 *        fois connecté, clignote vite pendant /mapa/identify.
 *  KEY1 : envoie /mapa/key au maître (l'app sélectionne le nœud) ; sans
 *        maître, play/stop local du fichier par défaut (mode secours).
 */
#pragma once

void ui_start(void);
void ui_identify(int duration_ms);
