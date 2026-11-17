#include "ui.h"

#include "audio_engine.h"
#include "board.h"
#include "clock_sync.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "net.h"
#include "sdkconfig.h"

static const char *TAG = "ui";
static volatile int64_t s_ident_until;

static void led(bool on)
{
#if CONFIG_MAPA_LED_ACTIVE_LOW
    gpio_set_level(BOARD_LED, on ? 0 : 1);
#else
    gpio_set_level(BOARD_LED, on ? 1 : 0);
#endif
}

void ui_identify(int duration_ms) { s_ident_until = esp_timer_get_time() + (int64_t)duration_ms * 1000; }

static void ui_task(void *arg)
{
    (void)arg;
    int last = 1, stable = 1, count = 0;
    for (int tick = 0;; ++tick) {
        const int64_t now = esp_timer_get_time();
        /* LED */
        if (now < s_ident_until)
            led((tick / 3) % 2 == 0);           /* ~8 Hz */
        else if (net_fallback_ap_active())
            led((tick / 6) % 2 == 0);           /* ~4 Hz : point d'accès de secours */
        else if (!net_wifi_connected())
            led((tick / 25) % 2 == 0);          /* 1 Hz */
        else
            led(!net_master_online() ? (tick % 50) < 45 : true);

        /* KEY1 (actif bas), anti-rebond 3 x 20 ms */
        int lvl = gpio_get_level(BOARD_KEY1);
        count = (lvl == last) ? count + 1 : 0;
        last = lvl;
        if (count == 3 && lvl != stable) {
            stable = lvl;
            const bool pressed = lvl == 0;
            if (net_master_online()) {
                net_send_key(1, pressed);
            } else if (pressed) {
                /* mode secours sans réseau : play/stop local */
                if (audio_state() == MAPA_STATE_PLAYING || audio_state() == MAPA_STATE_ARMED) {
                    ESP_LOGI(TAG, "KEY1 : stop local");
                    audio_stop(0, 500);
                } else {
                    ESP_LOGI(TAG, "KEY1 : play local du fichier par défaut");
                    audio_play("", clock_master_now_us() + 200000, 0, false);
                }
            }
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}

void ui_start(void)
{
    gpio_config_t out = {.pin_bit_mask = 1ULL << BOARD_LED, .mode = GPIO_MODE_OUTPUT};
    gpio_config(&out);
    gpio_config_t in = {.pin_bit_mask = 1ULL << BOARD_KEY1, .mode = GPIO_MODE_INPUT};
    gpio_config(&in); /* GPIO36 : entrée seule, pull-up externe sur la carte */
    xTaskCreatePinnedToCore(ui_task, "ui", 3072, NULL, 3, NULL, 0);
}
