/*
 * Configuration du nœud.
 *  - Identité (nom, couleur) : NVS, poussée par le maître (/mapa/config).
 *  - Réseau : valeurs de menuconfig (MAPA_WIFI_*) au premier démarrage, puis
 *    NVS. Trois façons de le changer :
 *      · par la console USB (app « Configurer par USB… », ou CLI usb wifi) ;
 *      · depuis l'app ou en HTTP (POST /wifi) ;
 *      · par le fichier /sdcard/mapa.cfg, prioritaire à chaque démarrage :
 *        ssid=MAPA
 *        password=acousmonium
 *        name=Rouge-gorge        (optionnel)
 *    Les changements mettent à jour le fichier lorsqu'il existe ; sinon NVS.
 *    Sans réseau joignable, net.c ouvre un point d'accès de secours.
 */
#pragma once

#include <stdbool.h>

#include "esp_err.h"

typedef struct {
    char ssid[33];
    char password[65];
    char name[32];
    char color[10];
    char mac[18]; /* "70:4b:ca:25:4a:98" */
    /* sortie analogique (cf. /mapa/audio/out) */
    int pa;          /* ampli HP intégré 0/1 */
    int route;       /* 0 = tout, 1 = casque/ligne, 2 = HP */
    int out_vol_db;  /* -45..+4 */
} node_config_t;

extern node_config_t g_cfg;

/* À appeler après nvs_flash_init() et le montage de la SD. */
void node_config_load(void);
esp_err_t node_config_set_identity(const char *name, const char *color);
/* Source effective : sd, nvs, default ou sd-error (fichier invalide/illisible). */
const char *node_config_wifi_source(void);
/* SSID 1..32 octets UTF-8 ; mot de passe vide (réseau ouvert) ou 8..63 octets. */
bool node_config_wifi_valid(const char *ssid, const char *password);
/* Met à jour mapa.cfg s'il existe, sinon NVS (effectif au prochain démarrage).
 * Un échec d'écriture SD est une erreur, jamais un repli silencieux vers NVS. */
esp_err_t node_config_set_wifi(const char *ssid, const char *password);
/* Applique et mémorise la sortie analogique (ampli, sorties, volume codec). */
void node_config_set_audio_out(int pa, int route, int out_vol_db);
/* Applique la sortie mémorisée (au démarrage, après l'init du codec). */
void node_config_apply_audio_out(void);
