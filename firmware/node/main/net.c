#include "net.h"

#include <stdio.h>
#include <string.h>

#include "audio_engine.h"
#include "clock_sync.h"
#include "codec.h"
#include "esp_app_desc.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "mapa_osc.h"
#include "mapa_protocol.h"
#include "node_config.h"
#include "sdcard.h"
#include "ui.h"

static const char *TAG = "net";

#define MASTER_TIMEOUT_US 5000000
#define METER_PERIOD_MS   50

static esp_netif_t *s_netif;
static volatile bool s_connected;
static int s_sock = -1;
static struct sockaddr_in s_master;
static volatile bool s_has_master;
static volatile int64_t s_master_seen_us;
static mapa_codec_t s_codec_for_hello;

/* ---- Wi-Fi --------------------------------------------------------------- */
static void wifi_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        if (s_connected)
            ESP_LOGW(TAG, "Wi-Fi perdu, reconnexion…");
        s_connected = false;
        esp_wifi_connect(); /* réessaie (chaque tentative prend quelques secondes) */
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *e = (ip_event_got_ip_t *)data;
        ESP_LOGW(TAG, "Wi-Fi « %s » connecté, IP " IPSTR, g_cfg.ssid, IP2STR(&e->ip_info.ip));
        s_connected = true;
    }
}

static esp_err_t wifi_start(void)
{
    ESP_ERROR_CHECK(esp_netif_init());
    s_netif = esp_netif_create_default_wifi_sta();
    char host[24];
    snprintf(host, sizeof host, "mapa-%c%c%c%c", g_cfg.mac[12], g_cfg.mac[13], g_cfg.mac[15], g_cfg.mac[16]);
    esp_netif_set_hostname(s_netif, host);

    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_event, NULL));

    wifi_config_t wc = {0};
    /* ssid : 32 octets sans NUL obligatoire ; password : 64 octets (63 + NUL) */
    memcpy(wc.sta.ssid, g_cfg.ssid, strnlen(g_cfg.ssid, sizeof wc.sta.ssid));
    memcpy(wc.sta.password, g_cfg.password, strnlen(g_cfg.password, sizeof wc.sta.password - 1));
    wc.sta.threshold.authmode = g_cfg.password[0] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    wc.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
    wc.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wc));
    ESP_ERROR_CHECK(esp_wifi_start());
    /* Pas de modem-sleep : sinon 100 ms+ de latence et une synchro inutilisable */
    esp_wifi_set_ps(WIFI_PS_NONE);
    ESP_LOGI(TAG, "connexion au Wi-Fi « %s » (%s)…", g_cfg.ssid, host);
    return ESP_OK;
}

bool net_wifi_connected(void) { return s_connected; }

bool net_master_online(void)
{
    return s_has_master && (esp_timer_get_time() - s_master_seen_us) < MASTER_TIMEOUT_US;
}

/* ---- OSC ----------------------------------------------------------------- */
static void send_to(const struct sockaddr_in *dst, const uint8_t *buf, int len)
{
    if (s_sock >= 0 && len > 0)
        sendto(s_sock, buf, (size_t)len, 0, (const struct sockaddr *)dst, sizeof(*dst));
}

static void send_master(const uint8_t *buf, int len)
{
    if (s_has_master)
        send_to(&s_master, buf, len);
}

static void send_hello(void)
{
    uint8_t buf[320];
    int rssi = 0;
    wifi_ap_record_t ap;
    if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK)
        rssi = ap.rssi;
    int psram_kb = (int)(heap_caps_get_total_size(MALLOC_CAP_SPIRAM) / 1024);
    static char fw[48];
    if (!fw[0]) { /* « 0.2.0 · Nov 11 12:40 » : distingue deux builds de même version */
        const esp_app_desc_t *d = esp_app_get_description();
        snprintf(fw, sizeof fw, "%s · %.6s %.5s", d->version, d->date, d->time);
    }
    int len = mapa_osc_build(buf, sizeof buf, MAPA_OSC_HELLO, "ssssiiiihisiii", g_cfg.mac,
                             fw, g_cfg.name, g_cfg.color, rssi, 0,
                             sdcard_free_mb(), (int)audio_state(), (int64_t)clock_sync_global_offset_us(),
                             (int)clock_sync_global_rtt_us(), sdcard_default_file(), (int)s_codec_for_hello,
                             psram_kb, MAPA_PROTOCOL_VERSION);
    if (net_master_online()) {
        send_master(buf, len);
        return;
    }
    /* pas de maître : broadcast sur le sous-réseau */
    esp_netif_ip_info_t ip;
    if (esp_netif_get_ip_info(s_netif, &ip) != ESP_OK || ip.ip.addr == 0)
        return;
    struct sockaddr_in bc = {.sin_family = AF_INET, .sin_port = htons(MAPA_PORT_MASTER_CTRL)};
    bc.sin_addr.s_addr = ip.ip.addr | ~ip.netmask.addr;
    send_to(&bc, buf, len);
}

static void handle(const uint8_t *data, int len, const struct sockaddr_in *src, int64_t t4)
{
    mapa_osc_msg_t m;
    if (mapa_osc_parse(data, (size_t)len, &m) != 0)
        return;
    const char *a = m.address;

    if (strcmp(a, MAPA_OSC_SYNC_PONG) == 0) {
        if (s_has_master && src->sin_addr.s_addr == s_master.sin_addr.s_addr) {
            clock_sync_global_add(mapa_osc_get_i64(&m, 0, 0), mapa_osc_get_i64(&m, 1, 0),
                                  mapa_osc_get_i64(&m, 2, 0), t4);
            s_master_seen_us = t4;
        }
        return;
    }
    if (strcmp(a, MAPA_OSC_WELCOME) == 0) {
        bool changed = !s_has_master || s_master.sin_addr.s_addr != src->sin_addr.s_addr ||
                       s_master.sin_port != src->sin_port;
        if (changed) {
            s_master = *src;
            s_has_master = true;
            clock_sync_global_reset();
            ESP_LOGW(TAG, "maître : %s:%d", inet_ntoa(src->sin_addr), ntohs(src->sin_port));
        }
        s_master_seen_us = t4;
        return;
    }
    if (strcmp(a, MAPA_OSC_PLAY) == 0) {
        const char *file = mapa_osc_get_str(&m, 1, "");
        int64_t t_start = mapa_osc_get_i64(&m, 2, 0);
        ESP_LOGI(TAG, "play « %s » dans %lld ms", file[0] ? file : sdcard_default_file(),
                 (long long)((t_start - clock_master_now_us()) / 1000));
        audio_play(file, t_start, mapa_osc_get_i64(&m, 3, 0), mapa_osc_get_i32(&m, 4, 0) != 0);
    } else if (strcmp(a, MAPA_OSC_STOP) == 0) {
        audio_stop(mapa_osc_get_i64(&m, 0, 0), mapa_osc_get_i32(&m, 1, 50));
    } else if (strcmp(a, MAPA_OSC_GAIN) == 0) {
        audio_set_gain(mapa_osc_get_f32(&m, 1, 0.5f), mapa_osc_get_i32(&m, 2, 40));
    } else if (strcmp(a, MAPA_OSC_IDENTIFY) == 0) {
        int ms = mapa_osc_get_i32(&m, 0, 3000);
        audio_identify(ms);
        ui_identify(ms);
    } else if (strcmp(a, MAPA_OSC_DIAG) == 0) {
        const char *cmd = mapa_osc_get_str(&m, 0, "");
        const int arg = mapa_osc_get_i32(&m, 1, 0);
        if (strcmp(cmd, "tone") == 0)
            audio_diag_tone(arg == 0 ? 0 : 1, (float)arg);
        else if (strcmp(cmd, "lsb") == 0)
            audio_diag_tone(2, 0.0f);
        else if (strcmp(cmd, "probe") == 0)
            audio_diag_probe();
        else if (strcmp(cmd, "clk") == 0)
            audio_diag_clock(arg != 0);
        else if (strcmp(cmd, "reg") == 0) /* arg = (registre << 8) | valeur */
            codec_write_reg((uint8_t)((arg >> 8) & 0xFF), (uint8_t)(arg & 0xFF));
        else if (strcmp(cmd, "codec") == 0) {
            codec_init(s_codec_for_hello);
            codec_mute(false);
            node_config_apply_audio_out();
            ESP_LOGW(TAG, "diagnostic : codec réinitialisé");
        }
    } else if (strcmp(a, MAPA_OSC_AUDIO_OUT) == 0) {
        node_config_set_audio_out(mapa_osc_get_i32(&m, 0, 1), mapa_osc_get_i32(&m, 1, 0), mapa_osc_get_i32(&m, 2, 0));
    } else if (strcmp(a, MAPA_OSC_CONFIG) == 0) {
        node_config_set_identity(mapa_osc_get_str(&m, 0, ""), mapa_osc_get_str(&m, 1, ""));
    } else {
        ESP_LOGW(TAG, "OSC non géré : %s", a);
    }
}

static void net_task(void *arg)
{
    (void)arg;
    s_sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    int yes = 1;
    setsockopt(s_sock, SOL_SOCKET, SO_BROADCAST, &yes, sizeof yes);
    struct timeval tv = {.tv_sec = 0, .tv_usec = 10000};
    setsockopt(s_sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    struct sockaddr_in local = {.sin_family = AF_INET, .sin_port = htons(MAPA_PORT_NODE_CTRL)};
    local.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(s_sock, (struct sockaddr *)&local, sizeof local) != 0)
        ESP_LOGE(TAG, "bind UDP %d impossible", MAPA_PORT_NODE_CTRL);

    uint8_t buf[1500];
    int64_t next_hello = 0, next_sync = 0, next_meter = 0, next_stats = 0;
    for (;;) {
        struct sockaddr_in src;
        socklen_t sl = sizeof src;
        int n = recvfrom(s_sock, buf, sizeof buf, 0, (struct sockaddr *)&src, &sl);
        const int64_t now = esp_timer_get_time();
        if (n > 0)
            handle(buf, n, &src, now);

        if (!s_connected)
            continue;
        if (now >= next_hello) {
            next_hello = now + MAPA_HELLO_PERIOD_MS * 1000;
            send_hello();
        }
        if (s_has_master && now >= next_sync) {
            next_sync = now + MAPA_SYNC_PERIOD_MS * 1000;
            uint8_t p[32];
            int k = mapa_osc_build(p, sizeof p, MAPA_OSC_SYNC_PING, "h", (int64_t)esp_timer_get_time());
            send_master(p, k);
        }
        if (net_master_online() && now >= next_meter) {
            next_meter = now + METER_PERIOD_MS * 1000;
            float rms, peak;
            audio_get_meter(&rms, &peak);
            uint8_t p[32];
            send_master(p, mapa_osc_build(p, sizeof p, MAPA_OSC_METER, "ff", (double)rms, (double)peak));
        }
        if (now >= next_stats) {
            next_stats = now + 10000000;
            uint32_t corr, sdu, i2su;
            int32_t err;
            audio_get_stats(&corr, &sdu, &i2su, &err);
            ESP_LOGI(TAG, "maître %s, offset %lld us, dérive %+.1f ppm, rtt %d us | sync : %u corr., écart %d trames | "
                          "sous-alim. SD %u, I2S %u, vitesse %+.1f ppm | heap %u, PSRAM libre %u",
                     net_master_online() ? "OK" : "absent", (long long)clock_sync_global_offset_us(),
                     (double)clock_sync_global_drift_ppm(),
                     (int)clock_sync_global_rtt_us(), (unsigned)corr, (int)err, (unsigned)sdu, (unsigned)i2su,
                     (double)audio_get_rate_ppm(), (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
        }
    }
}

void net_send_key(int key, bool pressed)
{
    uint8_t p[32];
    send_master(p, mapa_osc_build(p, sizeof p, MAPA_OSC_KEY, "ii", key, pressed ? 1 : 0));
}

esp_err_t net_start(void)
{
    wifi_start();
    xTaskCreatePinnedToCore(net_task, "net", 6144, NULL, 12, NULL, 0);
    return ESP_OK;
}

void net_set_codec(mapa_codec_t codec) { s_codec_for_hello = codec; }
