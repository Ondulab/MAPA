#include "node_config.h"

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "esp_mac.h"
#include "nvs.h"
#include "sdcard.h"
#include "sdkconfig.h"
#include "board.h"
#include "codec.h"
#include "mapa_config.h"
#include "config_file.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static const char *TAG = "cfg";

node_config_t g_cfg;
static SemaphoreHandle_t s_config_mutex;
static const char *s_wifi_source = "default";
const char *node_config_wifi_source(void) { return s_wifi_source; }

static void copy(char *dst, size_t cap, const char *src)
{
    if (dst == src) return;
    snprintf(dst, cap, "%s", src ? src : "");
}

static bool nvs_write_wifi(const char *ssid, const char *password)
{
    nvs_handle_t h;
    if (nvs_open("mapa", NVS_READWRITE, &h) != ESP_OK)
        return false;
    esp_err_t err = nvs_set_str(h, "ssid", ssid);
    if (err == ESP_OK) err = nvs_set_str(h, "pass", password);
    if (err == ESP_OK) nvs_erase_key(h, "sdsig"); /* ancienne règle de priorité supprimée */
    const bool ok = err == ESP_OK && nvs_commit(h) == ESP_OK;
    nvs_close(h);
    return ok;
}

static void nvs_write_name_color(void)
{
    nvs_handle_t h;
    if (nvs_open("mapa", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_str(h, "name", g_cfg.name);
        nvs_set_str(h, "color", g_cfg.color);
        nvs_commit(h);
        nvs_close(h);
    }
}

void node_config_load(void)
{
    s_config_mutex = xSemaphoreCreateMutex();
    configASSERT(s_config_mutex);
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
        n = sizeof g_cfg.ssid;
        if (nvs_get_str(h, "ssid", g_cfg.ssid, &n) == ESP_OK) s_wifi_source = "nvs";
        n = sizeof g_cfg.password;
        nvs_get_str(h, "pass", g_cfg.password, &n);
        nvs_close(h);
    }

    config_file_t sd;
    const int sd_result = sdcard_mounted() ? config_file_read(SDCARD_BASE "/mapa.cfg", &sd) : CONFIG_FILE_ABSENT;
    if (sd_result == CONFIG_FILE_OK) {
        if (sd.has_wifi) {
            const bool changed = strcmp(g_cfg.ssid, sd.ssid) || strcmp(g_cfg.password, sd.password);
            copy(g_cfg.ssid, sizeof g_cfg.ssid, sd.ssid);
            copy(g_cfg.password, sizeof g_cfg.password, sd.password);
            s_wifi_source = "sd";
            if (changed && !nvs_write_wifi(sd.ssid, sd.password))
                ESP_LOGW(TAG, "réseau SD appliqué ; copie de secours NVS impossible");
            ESP_LOGI(TAG, "mapa.cfg fait foi : réseau « %s »", g_cfg.ssid);
        }
        if (sd.has_name && strcmp(g_cfg.name, sd.name)) {
            copy(g_cfg.name, sizeof g_cfg.name, sd.name);
            nvs_write_name_color();
        }
    } else if (sd_result < 0) {
        /* Ne pas rejoindre silencieusement un ancien réseau si le fichier fait foi
         * mais n'est pas lisible/valide. L'USB et le point d'accès restent utilisables. */
        g_cfg.ssid[0] = g_cfg.password[0] = 0;
        s_wifi_source = "sd-error";
        ESP_LOGE(TAG, "mapa.cfg illisible ou invalide : corriger le fichier ou le Wi-Fi par USB");
    }
    ESP_LOGI(TAG, "nœud %s, nom « %s », réseau « %s » (mot de passe : %d caractères)", g_cfg.mac, g_cfg.name,
             g_cfg.ssid, (int)strlen(g_cfg.password));
}

bool node_config_wifi_valid(const char *ssid, const char *password)
{
    return mapa_wifi_valid(ssid, password);
}

esp_err_t node_config_set_wifi(const char *ssid, const char *password)
{
    if (!node_config_wifi_valid(ssid, password))
        return ESP_ERR_INVALID_ARG;
    if (xSemaphoreTake(s_config_mutex, pdMS_TO_TICKS(5000)) != pdTRUE) return ESP_ERR_TIMEOUT;
    const int sd_result = sdcard_mounted() ? config_file_write_wifi(SDCARD_BASE "/mapa.cfg", ssid, password)
                                         : CONFIG_FILE_ABSENT;
    if (sd_result < 0) {
        xSemaphoreGive(s_config_mutex);
        ESP_LOGE(TAG, "Wi-Fi non enregistré : écriture/validation de mapa.cfg impossible");
        return ESP_FAIL;
    }
    const bool nvs_ok = nvs_write_wifi(ssid, password);
    if (sd_result == CONFIG_FILE_ABSENT && !nvs_ok) {
        xSemaphoreGive(s_config_mutex);
        return ESP_FAIL;
    }
    copy(g_cfg.ssid, sizeof g_cfg.ssid, ssid);
    copy(g_cfg.password, sizeof g_cfg.password, password);
    s_wifi_source = sd_result == CONFIG_FILE_OK ? "sd" : "nvs";
    if (!nvs_ok) ESP_LOGW(TAG, "mapa.cfg enregistré ; copie de secours NVS impossible");
    ESP_LOGI(TAG, "réseau « %s » enregistré dans %s", g_cfg.ssid, sd_result == CONFIG_FILE_OK ? "mapa.cfg" : "NVS");
    xSemaphoreGive(s_config_mutex);
    return ESP_OK;
}

esp_err_t node_config_set_identity(const char *name, const char *color)
{
    if (xSemaphoreTake(s_config_mutex, pdMS_TO_TICKS(5000)) != pdTRUE) return ESP_ERR_TIMEOUT;
    if (strcmp(name, g_cfg.name) == 0 && strcmp(color, g_cfg.color) == 0) {
        xSemaphoreGive(s_config_mutex);
        return ESP_OK;
    }
    if (strcmp(name, g_cfg.name) && sdcard_mounted() &&
        config_file_write_name(SDCARD_BASE "/mapa.cfg", name) < 0) {
        xSemaphoreGive(s_config_mutex);
        ESP_LOGE(TAG, "nom non enregistré : écriture de mapa.cfg impossible");
        return ESP_FAIL;
    }
    copy(g_cfg.name, sizeof g_cfg.name, name);
    copy(g_cfg.color, sizeof g_cfg.color, color);
    nvs_write_name_color();
    ESP_LOGI(TAG, "identité : « %s » %s", g_cfg.name, g_cfg.color);
    xSemaphoreGive(s_config_mutex);
    return ESP_OK;
}

void node_config_apply_audio_out(void)
{
    /* l'ampli HP suit le réglage, quelle que soit la sortie (en jack seul, son découpage
     * peut revenir par la masse dans le casque : c'est à l'utilisateur d'en juger) */
    const bool pa = g_cfg.pa != 0;
    gpio_set_level(BOARD_PA_ENABLE, pa ? 1 : 0);
    codec_set_route(g_cfg.route);
    /* ES8388 : 0x1E = 0 dB, pas de 1,5 dB, 0x00 = -45 dB, 0x21 = +4,5 dB */
    int reg = 0x1E + (g_cfg.out_vol_db * 2) / 3;
    if (reg < 0)
        reg = 0;
    if (reg > 0x21)
        reg = 0x21;
    codec_set_output_volume((uint8_t)reg);
    ESP_LOGI(TAG, "sortie : ampli HP %s, sorties %s, volume codec %+d dB",
             pa ? "ON" : "OFF",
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
