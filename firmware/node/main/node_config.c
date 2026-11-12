#include "node_config.h"

#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "esp_mac.h"
#include "nvs.h"
#include "sdcard.h"
#include "sdkconfig.h"
#include "board.h"
#include "codec.h"

static const char *TAG = "cfg";

node_config_t g_cfg;

static void copy(char *dst, size_t cap, const char *src)
{
    snprintf(dst, cap, "%s", src ? src : "");
}

/* retire espaces, tabulations, CR/LF et BOM UTF-8 en tête et en fin ; renvoie le début */
static char *strip(char *s)
{
    if ((unsigned char)s[0] == 0xEF && (unsigned char)s[1] == 0xBB && (unsigned char)s[2] == 0xBF)
        s += 3;
    while (*s == ' ' || *s == '\t')
        ++s;
    size_t l = strlen(s);
    while (l && (s[l - 1] == '\n' || s[l - 1] == '\r' || s[l - 1] == ' ' || s[l - 1] == '\t'))
        s[--l] = '\0';
    return s;
}

static void load_sd_file(void)
{
    if (!sdcard_mounted())
        return;
    FILE *f = fopen(SDCARD_BASE "/mapa.cfg", "r");
    if (!f) {
        ESP_LOGI(TAG, "pas de mapa.cfg sur la SD");
        return;
    }
    char raw[160];
    int n = 0;
    while (fgets(raw, sizeof raw, f)) {
        char *line = strip(raw);
        if (line[0] == '#' || line[0] == '\0')
            continue;
        char *eq = strchr(line, '=');
        if (!eq)
            continue;
        *eq = '\0';
        const char *k = strip(line), *v = strip(eq + 1);
        if (strcmp(k, "ssid") == 0)
            copy(g_cfg.ssid, sizeof g_cfg.ssid, v);
        else if (strcmp(k, "password") == 0)
            copy(g_cfg.password, sizeof g_cfg.password, v);
        else if (strcmp(k, "name") == 0)
            copy(g_cfg.name, sizeof g_cfg.name, v);
        else {
            ESP_LOGW(TAG, "mapa.cfg : clé inconnue « %s »", k);
            continue;
        }
        ESP_LOGI(TAG, "mapa.cfg : %s défini", k);
        ++n;
    }
    fclose(f);
    if (n == 0)
        ESP_LOGW(TAG, "mapa.cfg ne contient aucune ligne active (toutes commentées ?)");
}

void node_config_load(void)
{
    uint8_t mac[6];
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    snprintf(g_cfg.mac, sizeof g_cfg.mac, "%02x:%02x:%02x:%02x:%02x:%02x", mac[0], mac[1], mac[2], mac[3], mac[4],
             mac[5]);
    copy(g_cfg.ssid, sizeof g_cfg.ssid, CONFIG_MAPA_WIFI_SSID);
    copy(g_cfg.password, sizeof g_cfg.password, CONFIG_MAPA_WIFI_PASSWORD);

#if CONFIG_MAPA_SPEAKER_AMP
    g_cfg.pa = 1;
#else
    g_cfg.pa = 0;
#endif
    g_cfg.route = 0;
    g_cfg.out_vol_db = 0;
    nvs_handle_t h;
    if (nvs_open("mapa", NVS_READONLY, &h) == ESP_OK) {
        int32_t v;
        if (nvs_get_i32(h, "pa", &v) == ESP_OK)
            g_cfg.pa = (int)v;
        if (nvs_get_i32(h, "route", &v) == ESP_OK)
            g_cfg.route = (int)v;
        if (nvs_get_i32(h, "outvol", &v) == ESP_OK)
            g_cfg.out_vol_db = (int)v;
        size_t n = sizeof g_cfg.name;
        nvs_get_str(h, "name", g_cfg.name, &n);
        n = sizeof g_cfg.color;
        nvs_get_str(h, "color", g_cfg.color, &n);
        nvs_close(h);
    }
    load_sd_file();
    ESP_LOGI(TAG, "nœud %s, nom « %s », réseau « %s » (mot de passe : %d caractères)", g_cfg.mac, g_cfg.name,
             g_cfg.ssid, (int)strlen(g_cfg.password));
}

void node_config_set_identity(const char *name, const char *color)
{
    if (strcmp(name, g_cfg.name) == 0 && strcmp(color, g_cfg.color) == 0)
        return; /* rien à écrire : évite d'user la flash à chaque reconnexion */
    copy(g_cfg.name, sizeof g_cfg.name, name);
    copy(g_cfg.color, sizeof g_cfg.color, color);
    nvs_handle_t h;
    if (nvs_open("mapa", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_str(h, "name", g_cfg.name);
        nvs_set_str(h, "color", g_cfg.color);
        nvs_commit(h);
        nvs_close(h);
    }
    ESP_LOGI(TAG, "identité : « %s » %s", g_cfg.name, g_cfg.color);
}

void node_config_apply_audio_out(void)
{
    gpio_set_level(BOARD_PA_ENABLE, g_cfg.pa ? 1 : 0);
    codec_set_route(g_cfg.route);
    /* ES8388 : 0x1E = 0 dB, pas de 1,5 dB, 0x00 = -45 dB, 0x21 = +4,5 dB */
    int reg = 0x1E + (g_cfg.out_vol_db * 2) / 3;
    if (reg < 0)
        reg = 0;
    if (reg > 0x21)
        reg = 0x21;
    codec_set_output_volume((uint8_t)reg);
    ESP_LOGI(TAG, "sortie : ampli HP %s, sorties %s, volume codec %+d dB", g_cfg.pa ? "ON" : "OFF",
             g_cfg.route == 1 ? "casque/ligne" : g_cfg.route == 2 ? "HP" : "casque/ligne + HP", g_cfg.out_vol_db);
}

void node_config_set_audio_out(int pa, int route, int out_vol_db)
{
    pa = pa ? 1 : 0;
    if (route < 0 || route > 2)
        route = 0;
    if (out_vol_db < -45)
        out_vol_db = -45;
    if (out_vol_db > 4)
        out_vol_db = 4;
    const bool changed = pa != g_cfg.pa || route != g_cfg.route || out_vol_db != g_cfg.out_vol_db;
    g_cfg.pa = pa;
    g_cfg.route = route;
    g_cfg.out_vol_db = out_vol_db;
    node_config_apply_audio_out();
    if (!changed)
        return;
    nvs_handle_t h;
    if (nvs_open("mapa", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_i32(h, "pa", pa);
        nvs_set_i32(h, "route", route);
        nvs_set_i32(h, "outvol", out_vol_db);
        nvs_commit(h);
        nvs_close(h);
    }
}
