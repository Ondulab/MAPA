/*
 * MAPA — firmware nœud (ESP32-Audio-Kit V2.2 / ESP32-A1S).
 *
 * Au démarrage, un rapport « phase 0 » est imprimé sur la console série :
 * puce, flash, PSRAM, scan I2C et codec, microSD (+ débit de lecture),
 * Wi-Fi. Puis le nœud rejoint le réseau MAPA et attend le maître.
 */
#include <stdio.h>

#include "audio_engine.h"
#include "codec.h"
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

    /* microSD + débit de lecture */
    if (sdcard_mount() == ESP_OK && sdcard_default_file()[0]) {
        float mbps = sdcard_bench_read(4 * 1024 * 1024, 32 * 1024);
        ESP_LOGW(TAG, "débit SD (lecture séquentielle, blocs 32 Ko) : %.2f Mo/s, soit ~%d pistes mono 48 kHz/16 bits",
                 mbps, (int)(mbps * 1e6f / 96000.0f));
        ESP_LOGW(TAG, "débit SD (écriture séquentielle, blocs 32 Ko) : %.2f Mo/s",
                 sdcard_bench_write(4 * 1024 * 1024, 32 * 1024));
    }

    node_config_load();

    err = audio_engine_start(codec);
    node_config_apply_audio_out(); /* ampli, sorties et volume mémorisés */
    if (err == ESP_OK) {
        audio_set_gain(0.5f, 0);
#if !CONFIG_MAPA_BOOT_NOISE_TEST
        audio_beep(880.0f, 150); /* bip de démarrage : le codec fonctionne */
#endif
    } else {
        ESP_LOGE(TAG, "audio indisponible (%s)", esp_err_to_name(err));
    }

    ui_start();
    net_start();
    http_server_start();

    /* l'image tourne : on la valide (rollback OTA) */
    esp_ota_mark_app_valid_cancel_rollback();
    ESP_LOGW(TAG, "prêt — en attente du maître (OSC :%d, HTTP :80)", MAPA_PORT_NODE_CTRL);
#if CONFIG_MAPA_I2S_PROBE_AT_BOOT
    vTaskDelay(pdMS_TO_TICKS(2000));
    audio_diag_probe();
#endif
#if CONFIG_MAPA_BOOT_NOISE_TEST
    /* Séquence de mesure (enregistrée côté Mac) : pour chaque variante v,
     * (v+1) bips de repérage à 3 kHz, puis 4 s de sinus 1 kHz -20 dBFS. */
    vTaskDelay(pdMS_TO_TICKS(1500));
    for (int v = 0; v < audio_diag_variant_count(); ++v) {
        audio_diag_variant(v);
        vTaskDelay(pdMS_TO_TICKS(1200));
        for (int k = 0; k <= v; ++k) {
            audio_diag_tone_freq(3000.0f);
            audio_diag_tone(1, -20.0f);
            vTaskDelay(pdMS_TO_TICKS(100));
            audio_diag_tone(0, 0.0f);
            vTaskDelay(pdMS_TO_TICKS(150));
        }
        vTaskDelay(pdMS_TO_TICKS(600));
        ESP_LOGW(TAG, "MESURE variante %d : sinus 1 kHz -6 dBFS", v);
        audio_diag_tone_freq(1000.0f);
        audio_diag_tone(1, -6.0f);
        vTaskDelay(pdMS_TO_TICKS(1000));
        {
            uint8_t a = 0, b = 0, c = 0;
            codec_read_reg(0x3C, &a);
            codec_read_reg(0x3D, &b);
            codec_read_reg(0x00, &c);
            ESP_LOGW(TAG, "codec pendant le sinus : 0x00=%02x 0x3C=%02x 0x3D=%02x", c, a, b);
        }
        vTaskDelay(pdMS_TO_TICKS(3000));
        audio_diag_tone(0, 0.0f);
        vTaskDelay(pdMS_TO_TICKS(600));
    }
    audio_diag_variant(0);
    ESP_LOGW(TAG, "MESURE terminée");
#endif
}
