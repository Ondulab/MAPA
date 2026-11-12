/*
 * Configuration du nœud.
 *  - Identité (nom, couleur) : NVS, poussée par le maître (/mapa/config).
 *  - Réseau : valeurs de menuconfig (MAPA_WIFI_*), remplacées par le fichier
 *    /sdcard/mapa.cfg s'il existe :
 *        ssid=MAPA
 *        password=acousmonium
 *        name=Rouge-gorge        (optionnel)
 */
#pragma once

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
void node_config_set_identity(const char *name, const char *color);
/* Applique et mémorise la sortie analogique (ampli, sorties, volume codec). */
void node_config_set_audio_out(int pa, int route, int out_vol_db);
/* Applique la sortie mémorisée (au démarrage, après l'init du codec). */
void node_config_apply_audio_out(void);
