/*
 * MAPA — firmware nœud (ESP32-Audio-Kit V2.2 / ESP32-A1S).
 *
 * Au démarrage : codec, microSD, configuration et Wi-Fi, puis attente du maître.
 */
#include <stdio.h>

#include "audio_engine.h"
#include "codec.h"
#include "console.h"
#include "esp_app_desc.h"
#include "esp_chip_info.h"
#include "esp_event.h"
#include "esp_flash.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_psram.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "http_server.h"
#include "net.h"
#include "node_config.h"
#include "nvs_flash.h"
#include "sdcard.h"
#include "sdkconfig.h"
#include "ui.h"
#include "board.h"

static const char *TAG = "mapa";

static void report_chip(void)
{
    esp_chip_info_t chip;
    esp_chip_info(&chip);
    uint32_t flash = 0;
    esp_flash_get_size(NULL, &flash);
    const esp_app_desc_t *app = esp_app_get_description();
    ESP_LOGW(TAG, "==== MAPA nœud %s (IDF %s) ====", app->version, app->idf_ver);
    ESP_LOGI(TAG, "puce ESP32 rév. %d.%d, %d cœurs, flash %u Mo, partition %s", chip.revision / 100,
             chip.revision % 100, chip.cores, (unsigned)(flash / (1024 * 1024)),
             esp_ota_get_running_partition()->label);
    if (esp_psram_is_initialized())
        ESP_LOGW(TAG, "PSRAM : %u Ko (libre %u Ko)", (unsigned)(esp_psram_get_size() / 1024),
                 (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
    else
        ESP_LOGW(TAG, "PSRAM : ABSENTE ou non détectée");
    ESP_LOGI(TAG, "RAM interne libre : %u Ko", (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));
}

void app_main(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    report_chip();

    /* ampli HP intégré */
    gpio_config_t pa = {.pin_bit_mask = 1ULL << BOARD_PA_ENABLE, .mode = GPIO_MODE_OUTPUT};
    gpio_config(&pa);
#if CONFIG_MAPA_SPEAKER_AMP
    gpio_set_level(BOARD_PA_ENABLE, 1);
#else
    gpio_set_level(BOARD_PA_ENABLE, 0);
#endif

    /* phase 0 : codec */
    mapa_codec_t codec = codec_detect();
    net_set_codec(codec);

    sdcard_mount();

    node_config_load();
    console_start(); /* configuration par USB, même sans réseau */

    err = audio_engine_start(codec);
    node_config_apply_audio_out(); /* ampli, sorties et volume mémorisés */
    if (err == ESP_OK) {
        audio_set_gain(0.5f, 0);
    } else {
        ESP_LOGE(TAG, "audio indisponible (%s)", esp_err_to_name(err));
    }

    ui_start();
    net_start();
    http_server_start();

    /* l'image tourne : on la valide (rollback OTA) */
    esp_ota_mark_app_valid_cancel_rollback();
    ESP_LOGW(TAG, "prêt — en attente du maître (OSC :%d, HTTP :80)", MAPA_PORT_NODE_CTRL);
}
