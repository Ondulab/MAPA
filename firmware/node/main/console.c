#include "console.h"

#include <stdio.h>
#include <string.h>

#include "driver/uart.h"
#include "esp_app_desc.h"
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mapa_config.h"
#include "net.h"
#include "node_config.h"

static const char *TAG = "console";

/* encode une valeur comme un champ de formulaire (lettres, chiffres, -._ inchangés) */
static void form_encode(char *dst, size_t cap, const char *src)
{
    size_t o = 0;
    for (; *src && o + 3 < cap; ++src) {
        const unsigned char c = (unsigned char)*src;
        if ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '-' || c == '.' ||
            c == '_')
            dst[o++] = (char)c;
        else
            o += (size_t)snprintf(dst + o, cap - o, "%%%02X", c);
    }
    dst[o] = '\0';
}

static void cmd_info(void)
{
    char name[100], ssid[100], ip[16];
    form_encode(name, sizeof name, g_cfg.name);
    form_encode(ssid, sizeof ssid, g_cfg.ssid);
    net_ip_string(ip, sizeof ip);
    printf("@mapa info proto=%d&mac=%s&name=%s&ssid=%s&fw=%s&ip=%s&ap=%d&cfg_source=%s\n", MAPA_USB_PROTOCOL_VERSION, g_cfg.mac, name, ssid,
           esp_app_get_description()->version, ip, net_fallback_ap_active() ? 1 : 0, node_config_wifi_source());
}

/* config ssid=…&password=…[&name=…] : mêmes règles que POST /wifi ; name seul = sans redémarrage */
static void cmd_config(const char *args)
{
    char ssid[40], pass[72], name[40];
    const int ss = mapa_form_field(args, "ssid", ssid, sizeof ssid);
    const int ps = mapa_form_field(args, "password", pass, sizeof pass);
    const int ns = mapa_form_field(args, "name", name, sizeof name);
    if (ss < 0 || ps < 0 || ns < 0 || (ss == 1 && ps != 1) || strlen(name) >= sizeof g_cfg.name) {
        printf("@mapa err champs invalides (ssid et password requis pour le Wi-Fi)\n");
        return;
    }
    const bool has_ssid = ss == 1, has_name = ns == 1 && name[0];
    if (!has_ssid && !has_name) {
        printf("@mapa err rien à configurer : config ssid=…&password=…[&name=…]\n");
        return;
    }
    if (has_ssid && !node_config_wifi_valid(ssid, pass)) {
        printf("@mapa err SSID de 1 à 32 octets UTF-8, mot de passe vide ou de 8 à 63 octets\n");
        return;
    }
    if (!has_ssid) {
        if (node_config_set_identity(name, g_cfg.color) != ESP_OK) {
            printf("@mapa err enregistrement du nom impossible (SD/NVS)\n");
            return;
        }
        printf("@mapa ok nom « %s » enregistré\n", g_cfg.name);
        return;
    }
    if (node_config_set_wifi(ssid, pass) != ESP_OK) {
        printf("@mapa err enregistrement impossible : vérifier mapa.cfg, la SD ou la mémoire NVS\n");
        return;
    }
    if (has_name && node_config_set_identity(name, g_cfg.color) != ESP_OK) {
        printf("@mapa err réseau enregistré, mais nom non enregistré ; redémarrer pour appliquer le Wi-Fi\n");
        return;
    }
    printf("@mapa ok réseau « %s » mémorisé%s, redémarrage\n", ssid, has_name ? " et nom enregistré" : "");
    fflush(stdout);
    vTaskDelay(pdMS_TO_TICKS(300));
    esp_restart();
}

static void handle(char *line)
{
    char *args = strchr(line, ' ');
    if (args) {
        *args++ = '\0';
        while (*args == ' ')
            ++args;
    } else {
        args = line + strlen(line);
    }
    if (strcmp(line, "info") == 0) {
        cmd_info();
    } else if (strcmp(line, "config") == 0) {
        cmd_config(args);
    } else if (strcmp(line, "reboot") == 0) {
        printf("@mapa ok redémarrage\n");
        fflush(stdout);
        vTaskDelay(pdMS_TO_TICKS(200));
        esp_restart();
    } else {
        /* aussi le cas d'une ligne tronquée pendant le démarrage : le client renvoie sa commande */
        printf("@mapa err commande inconnue\n"); /* ne jamais recopier un secret reçu */
    }
    fflush(stdout);
}

static void console_task(void *arg)
{
    (void)arg;
    mapa_serial_line_t line = {0};
    printf("@mapa ready mac=%s\n", g_cfg.mac);
    fflush(stdout);
    for (;;) {
        uint8_t c;
        if (uart_read_bytes(UART_NUM_0, &c, 1, pdMS_TO_TICKS(200)) != 1)
            continue;
        const int result = mapa_serial_line_feed(&line, c);
        if (result == 1) {
            handle(line.text);
        } else if (result < 0) {
            printf("@mapa err ligne trop longue ou invalide\n");
            fflush(stdout);
        }
    }
}

esp_err_t console_start(void)
{
    /* Le journal continue d'écrire par les fonctions ROM ; seul la réception passe par le pilote. */
    esp_err_t err = uart_driver_install(UART_NUM_0, 1024, 0, 0, NULL, 0);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "UART0 : %s", esp_err_to_name(err));
        return err;
    }
    /* Les sauvegardes de mapa.cfg passent par FATFS, comme le serveur HTTP. */
    if (xTaskCreatePinnedToCore(console_task, "console", 6144, NULL, 3, NULL, 0) != pdPASS)
        return ESP_FAIL;
    ESP_LOGI(TAG, "console série USB prête (info, config, reboot)");
    return ESP_OK;
}
