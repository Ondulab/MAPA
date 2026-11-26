#include "http_server.h"

#include <ctype.h>
#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "audio_engine.h"
#include "clock_sync.h"
#include "codec.h"
#include "file_integrity.h"
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "net.h"
#include "node_config.h"
#include "score_store.h"
#include "sdcard.h"

static const char *TAG = "http";
#define IO_CHUNK 32768 /* écritures SD alignées de 32 ko */

/* décode le nom après le préfixe d'URI (%xx et '+') ; false si invalide */
static bool name_from_uri(const char *uri, const char *prefix, char *out, size_t cap)
{
    const char *p = uri + strlen(prefix);
    const char *q = strchr(p, '?');
    size_t o = 0;
    for (; *p && p != q; ++p) {
        if (o + 1 >= cap) return false;
        if (*p == '%') {
            if (!p[1] || !p[2] || !isxdigit((unsigned char)p[1]) || !isxdigit((unsigned char)p[2])) return false;
            char hex[3] = {p[1], p[2], 0};
            char decoded = (char)strtol(hex, NULL, 16);
            if ((unsigned char)decoded < 0x20) return false;
            out[o++] = decoded;
            p += 2;
        } else {
            out[o++] = *p == '+' ? ' ' : *p;
        }
    }
    out[o] = '\0';
    return sdcard_valid_name(out);
}

static void json_escape(char *dst, size_t cap, const char *src)
{
    size_t o = 0;
    for (; *src && o + 2 < cap; ++src) {
        if (*src == '"' || *src == '\\')
            dst[o++] = '\\';
        dst[o++] = *src;
    }
    dst[o] = '\0';
}

static esp_err_t info_get(httpd_req_t *req)
{
    char name[64], ssid[72], buf[800];
    json_escape(name, sizeof name, g_cfg.name);
    json_escape(ssid, sizeof ssid, g_cfg.ssid);
    uint32_t corr, sdu, i2su;
    int32_t err;
    audio_get_stats(&corr, &sdu, &i2su, &err);
    audio_stream_stats_t ss;
    audio_stream_stats(&ss);
    snprintf(buf, sizeof buf,
             "{\"mac\":\"%s\",\"name\":\"%s\",\"ssid\":\"%s\",\"cfg_source\":\"%s\",\"fw\":\"%s\",\"state\":%d,\"offset_us\":%lld,\"rtt_us\":%d,\"drift_ppm\":%.2f,"
             "\"sd_free_mb\":%d,\"sync_corrections\":%u,\"sync_error_frames\":%d,\"sd_underruns\":%u,"
             "\"i2s_underruns\":%u,\"rate_ppm\":%.1f,\"heap\":%u,\"psram_free\":%u,"
             "\"stream\":{\"active\":%s,\"packets\":%u,\"lost\":%u,\"late\":%u,\"resyncs\":%u,\"concealed\":%u}}",
             g_cfg.mac, name, ssid, node_config_wifi_source(), esp_app_get_description()->version, (int)audio_state(),
             (long long)clock_sync_global_offset_us(), (int)clock_sync_global_rtt_us(),
             (double)clock_sync_global_drift_ppm(), sdcard_free_mb(),
             (unsigned)corr, (int)err, (unsigned)sdu, (unsigned)i2su, (double)audio_get_rate_ppm(),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM), ss.active ? "true" : "false",
             (unsigned)ss.packets, (unsigned)ss.lost, (unsigned)ss.late, (unsigned)ss.resyncs, (unsigned)ss.concealed);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, buf);
}

static esp_err_t fx_get(httpd_req_t *req)
{
    mapa_fx_config_t c;
    int32_t revision; float gain; uint32_t render_us;
    audio_get_fx(&c, &revision, &gain, &render_us);
    char body[1000];
    snprintf(body, sizeof body,
        "{\"protocol\":2,\"capabilities\":%d,\"revision\":%ld,\"enabled\":%ld,\"hpf_hz\":%.2f,\"lpf_hz\":%.2f,"
        "\"eq\":[[%.2f,%.2f,%.4f],[%.2f,%.2f,%.4f],[%.2f,%.2f,%.4f]],"
        "\"limiter\":%ld,\"ceiling_db\":%.2f,\"release_ms\":%.2f,\"limiter_gain\":%.5f,\"render_max_us\":%u,"
        "\"delay\":%ld,\"delay_ms\":%.2f,\"feedback\":%.4f,\"mix\":%.4f,\"tone_hz\":%.2f,\"reverb\":%ld,\"reverb_decay\":%.3f,\"reverb_damping\":%.4f,\"reverb_mix\":%.4f,\"reverb_predelay\":%.2f,\"filters_on\":%ld,\"eq_on\":%ld,\"modules\":%ld}",
        audio_fx_capabilities(), (long)revision, (long)c.enabled, (double)c.hpf_hz, (double)c.lpf_hz,
        (double)c.eq[0].hz, (double)c.eq[0].db, (double)c.eq[0].q,
        (double)c.eq[1].hz, (double)c.eq[1].db, (double)c.eq[1].q,
        (double)c.eq[2].hz, (double)c.eq[2].db, (double)c.eq[2].q,
        (long)c.limiter, (double)c.ceiling_db, (double)c.release_ms, (double)gain, (unsigned)render_us,
        (long)c.delay, (double)c.delay_ms, (double)c.feedback, (double)c.mix, (double)c.tone_hz, (long)c.reverb, (double)c.reverb_decay, (double)c.reverb_damping,
        (double)c.reverb_mix, (double)c.reverb_predelay, (long)c.filters_on, (long)c.eq_on, (long)c.modules);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, body);
}

static esp_err_t files_get(httpd_req_t *req)
{
    httpd_resp_set_type(req, "application/json");
    if (!sdcard_mounted())
        return httpd_resp_sendstr(req, "{\"checksum\":\"sha256\",\"files\":[],\"free_mb\":-1}");
    DIR *d = opendir(SDCARD_BASE);
    if (!d)
        return httpd_resp_send_500(req);
    httpd_resp_sendstr_chunk(req, "{\"checksum\":\"sha256\",\"files\":[");
    struct dirent *e;
    bool first = true;
    char path[300], esc[200], item[300];
    while ((e = readdir(d)) != NULL) {
        if (e->d_type == DT_DIR || e->d_name[0] == '.')
            continue;
        struct stat st;
        snprintf(path, sizeof path, SDCARD_BASE "/%s", e->d_name);
        if (stat(path, &st) != 0)
            continue;
        json_escape(esc, sizeof esc, e->d_name);
        snprintf(item, sizeof item, "%s{\"name\":\"%s\",\"size\":%ld}", first ? "" : ",", esc, (long)st.st_size);
        httpd_resp_sendstr_chunk(req, item);
        first = false;
    }
    closedir(d);
    json_escape(esc, sizeof esc, sdcard_default_file());
    snprintf(item, sizeof item, "],\"free_mb\":%d,\"default\":\"%s\"}", sdcard_free_mb(), esc);
    httpd_resp_sendstr_chunk(req, item);
    return httpd_resp_sendstr_chunk(req, NULL);
}

/* Hash only on demand, outside playback: directory polling stays inexpensive. */
static bool file_io_allowed(void *unused)
{
    (void)unused;
    /* R5 : transferts seulement au repos (une voix en pause garde son fichier ouvert) */
    mapa_state_t state = audio_state();
    return state != MAPA_STATE_PLAYING && state != MAPA_STATE_ARMED && state != MAPA_STATE_PAUSED;
}

static bool hash_continue(void *unused)
{
    vTaskDelay(1); /* leave time for OSC, sync and the idle watchdog */
    return file_io_allowed(unused);
}

static esp_err_t file_busy(httpd_req_t *req)
{
    httpd_resp_set_status(req, "409 Conflict");
    return httpd_resp_sendstr(req, "arrêter la lecture avant de synchroniser");
}

static esp_err_t checksum_get(httpd_req_t *req)
{
    char name[96], path[128], hash[65], escaped[200], body[340];
    if (!sdcard_mounted()) return httpd_resp_send_500(req);
    if (!name_from_uri(req->uri, "/checksum/", name, sizeof name))
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "nom invalide");
    if (!file_io_allowed(NULL)) return file_busy(req);
    snprintf(path, sizeof path, SDCARD_BASE "/%s", name);
    struct stat st;
    if (stat(path, &st) != 0)
        return httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "absent");
    int64_t size;
    int result = mapa_file_sha256(path, hash, &size, hash_continue, NULL);
    if (result == -2) return file_busy(req);
    if (result != 0) return httpd_resp_send_500(req);
    json_escape(escaped, sizeof escaped, name);
    snprintf(body, sizeof body, "{\"name\":\"%s\",\"size\":%lld,\"sha256\":\"%s\"}", escaped, (long long)size, hash);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, body);
}

static esp_err_t files_put(httpd_req_t *req)
{
    char name[96], path[128], tmp[144], backup[144], expected[65] = {0};
    if (!sdcard_mounted())
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "pas de SD");
    if (!name_from_uri(req->uri, "/files/", name, sizeof name))
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "nom de fichier invalide");
    if (!file_io_allowed(NULL)) return file_busy(req);
    if (httpd_req_get_hdr_value_len(req, "X-MAPA-SHA256") > 0 &&
        (httpd_req_get_hdr_value_str(req, "X-MAPA-SHA256", expected, sizeof expected) != ESP_OK ||
         !mapa_sha256_valid(expected)))
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "SHA-256 invalide");
    snprintf(path, sizeof path, SDCARD_BASE "/%s", name);
    snprintf(tmp, sizeof tmp, SDCARD_BASE "/.mapa-%s.part", name);
    snprintf(backup, sizeof backup, SDCARD_BASE "/.mapa-%s.bak", name);
    if (mapa_file_recover(path, backup) != 0) return httpd_resp_send_500(req);

    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0)
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "ouverture impossible");
    char *buf = heap_caps_malloc(IO_CHUNK, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
    size_t remaining = req->content_len, total = 0, fill = 0;
    bool ok = buf != NULL;
    int64_t t0 = esp_timer_get_time();
    while (ok && remaining > 0) {
        if (!file_io_allowed(NULL)) { ok = false; break; }
        size_t want = IO_CHUNK - fill;
        if (want > remaining) want = remaining;
        int r = httpd_req_recv(req, buf + fill, want);
        /* A timeout aborts this transaction; never hold the HTTP server forever. */
        if (r <= 0) { ok = false; break; }
        fill += (size_t)r;
        remaining -= (size_t)r;
        total += (size_t)r;
        if (fill == IO_CHUNK || remaining == 0) {
            if (write(fd, buf, fill) != (ssize_t)fill) { ok = false; break; }
            fill = 0;
        }
    }
    free(buf);
    if (ok && fsync(fd) != 0) ok = false;
    if (close(fd) != 0) ok = false;
    char hash[65] = {0};
    int64_t size = 0;
    if (ok) ok = mapa_file_sha256(tmp, hash, &size, hash_continue, NULL) == 0 && size == (int64_t)total;
    if (!ok || !file_io_allowed(NULL)) {
        unlink(tmp);
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "écriture ou vérification interrompue");
    }
    if (expected[0] && strcmp(hash, expected) != 0) {
        unlink(tmp);
        httpd_resp_set_status(req, "422 Unprocessable Content");
        return httpd_resp_sendstr(req, "SHA-256 différent : fichier précédent conservé");
    }
    if (mapa_file_install(tmp, path, backup) != 0) {
        unlink(tmp);
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "remplacement impossible");
    }
    sdcard_rescan();
    int64_t dt = esp_timer_get_time() - t0;
    ESP_LOGI(TAG, "reçu et vérifié %s (%u octets) en %.1f s", name, (unsigned)total, (double)dt / 1e6);
    char escaped[200], msg[360];
    json_escape(escaped, sizeof escaped, name);
    snprintf(msg, sizeof msg, "{\"ok\":true,\"name\":\"%s\",\"size\":%u,\"sha256\":\"%s\"}", escaped, (unsigned)total, hash);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, msg);
}

static esp_err_t files_delete(httpd_req_t *req)
{
    char name[96], path[128];
    if (!name_from_uri(req->uri, "/files/", name, sizeof name))
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "nom de fichier invalide");
    snprintf(path, sizeof path, SDCARD_BASE "/%s", name);
    if (unlink(path) != 0)
        return httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "absent");
    sdcard_rescan();
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

static void reboot_task(void *arg)
{
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(500));
    esp_restart();
}

static esp_err_t ota_post(httpd_req_t *req)
{
    const esp_partition_t *part = esp_ota_get_next_update_partition(NULL);
    if (!part)
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "pas de partition OTA");
    audio_stop(0, 100);
    esp_ota_handle_t h;
    if (esp_ota_begin(part, OTA_WITH_SEQUENTIAL_WRITES, &h) != ESP_OK)
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "esp_ota_begin");
    char *buf = heap_caps_malloc(IO_CHUNK, MALLOC_CAP_INTERNAL);
    size_t remaining = req->content_len;
    bool ok = buf != NULL;
    while (ok && remaining > 0) {
        int r = httpd_req_recv(req, buf, remaining < IO_CHUNK ? remaining : IO_CHUNK);
        if (r == HTTPD_SOCK_ERR_TIMEOUT)
            continue;
        if (r <= 0 || esp_ota_write(h, buf, (size_t)r) != ESP_OK)
            ok = false;
        else
            remaining -= (size_t)r;
    }
    free(buf);
    if (!ok || esp_ota_end(h) != ESP_OK || esp_ota_set_boot_partition(part) != ESP_OK) {
        if (ok)
            ESP_LOGE(TAG, "image OTA invalide");
        else
            esp_ota_abort(h);
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "échec OTA");
    }
    ESP_LOGW(TAG, "OTA OK vers %s, redémarrage", part->label);
    httpd_resp_sendstr(req, "{\"ok\":true,\"reboot\":true}");
    xTaskCreate(reboot_task, "reboot", 2048, NULL, 5, NULL);
    return ESP_OK;
}

/* ---- réglage du réseau Wi-Fi (app, mapa_cli.py wifi, ou navigateur sur l'AP de secours) ---- */

static void html_escape(char *dst, size_t cap, const char *src)
{
    size_t o = 0;
    for (; *src && o + 7 < cap; ++src) {
        const char *rep = *src == '&' ? "&amp;" : *src == '<' ? "&lt;" : *src == '>' ? "&gt;" : *src == '"' ? "&quot;" : NULL;
        if (rep) {
            o += (size_t)snprintf(dst + o, cap - o, "%s", rep);
        } else {
            dst[o++] = *src;
        }
    }
    dst[o] = '\0';
}

static esp_err_t wifi_get(httpd_req_t *req)
{
    char ssid[200], name[200], page[1400];
    html_escape(ssid, sizeof ssid, g_cfg.ssid);
    html_escape(name, sizeof name, g_cfg.name);
    snprintf(page, sizeof page,
             "<!doctype html><html lang=\"fr\"><head><meta charset=\"utf-8\">"
             "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\"><title>MAPA · réseau</title>"
             "<style>body{font-family:-apple-system,sans-serif;max-width:28em;margin:2em auto;padding:0 1em;"
             "color:#eee;background:#1c1c1e}input{width:100%%;font-size:1.1em;padding:.4em;margin:.2em 0 1em;"
             "box-sizing:border-box}button{font-size:1.1em;padding:.5em 1.2em}p{color:#aaa}</style></head><body>"
             "<h1>MAPA · %s</h1><p>Nœud %s · firmware %s%s</p>"
             "<form method=\"post\" action=\"/wifi\">"
             "<label>Réseau Wi-Fi (SSID)<input name=\"ssid\" value=\"%s\" maxlength=\"32\" required></label>"
             "<label>Mot de passe<input name=\"password\" type=\"password\" maxlength=\"63\" "
             "placeholder=\"vide = réseau ouvert\"></label>"
             "<button>Enregistrer et redémarrer</button></form></body></html>",
             name, g_cfg.mac, esp_app_get_description()->version,
             net_fallback_ap_active() ? " · <b>réseau injoignable, point d'accès de secours</b>" : "", ssid);
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_sendstr(req, page);
}

static esp_err_t wifi_post(httpd_req_t *req)
{
    char body[MAPA_USB_LINE_CAP];
    if (req->content_len >= sizeof body)
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "corps trop long");
    size_t got = 0;
    while (got < req->content_len) {
        int r = httpd_req_recv(req, body + got, req->content_len - got);
        if (r == HTTPD_SOCK_ERR_TIMEOUT)
            continue;
        if (r <= 0)
            return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "lecture du corps");
        got += (size_t)r;
    }
    body[got] = '\0';
    char ssid[40], pass[72];
    const int has_ssid = mapa_form_field(body, "ssid", ssid, sizeof ssid);
    const int has_pass = mapa_form_field(body, "password", pass, sizeof pass);
    if (has_ssid != 1 || has_pass < 0 || !node_config_wifi_valid(ssid, pass))
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST,
                                   "SSID de 1 à 32 caractères, mot de passe vide ou de 8 à 63 caractères");
    if (node_config_set_wifi(ssid, pass) != ESP_OK)
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "enregistrement impossible : vérifier mapa.cfg, la SD ou la mémoire NVS");
    char msg[120];
    snprintf(msg, sizeof msg, "Réseau « %s » mémorisé, le nœud redémarre.\n", ssid);
    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    httpd_resp_sendstr(req, msg);
    ESP_LOGW(TAG, "nouveau réseau « %s », redémarrage", ssid);
    audio_stop(0, 100);
    xTaskCreate(reboot_task, "reboot", 2048, NULL, 5, NULL);
    return ESP_OK;
}

/* ---- Partition et lecteurs (v2) : PUT = JSON + X-MAPA-SHA256, GET = résumé */
static esp_err_t store_put(httpd_req_t *req, store_kind_t kind)
{
    if (req->content_len == 0 || req->content_len > SCORE_STORE_MAX_BYTES)
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "corps vide ou trop long (96 Kio au plus)");
    char expected[65] = "";
    if (httpd_req_get_hdr_value_len(req, "X-MAPA-SHA256") > 0 &&
        (httpd_req_get_hdr_value_str(req, "X-MAPA-SHA256", expected, sizeof expected) != ESP_OK ||
         !mapa_sha256_valid(expected)))
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "X-MAPA-SHA256 invalide");
    char *body = heap_caps_malloc(req->content_len, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!body)
        body = malloc(req->content_len);
    if (!body)
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "mémoire insuffisante");
    size_t got = 0;
    while (got < req->content_len) {
        const int r = httpd_req_recv(req, body + got, req->content_len - got);
        if (r == HTTPD_SOCK_ERR_TIMEOUT)
            continue;
        if (r <= 0) {
            free(body);
            return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "lecture du corps");
        }
        got += (size_t)r;
    }
    char err[160] = "", sha[65] = "";
    bool persisted = false;
    const int rc = score_store_put(kind, body, got, expected, &persisted, sha, err, sizeof err);
    free(body);
    if (rc == -2) {
        httpd_resp_set_status(req, "503 Service Unavailable");
        httpd_resp_set_type(req, "text/plain; charset=utf-8");
        return httpd_resp_sendstr(req, err);
    }
    if (rc != 0)
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, err);
    char msg[200];
    snprintf(msg, sizeof msg, "{\"ok\":true,\"persisted\":%s,\"sha256\":\"%s\"}", persisted ? "true" : "false", sha);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, msg);
}

static esp_err_t score_put(httpd_req_t *req) { return store_put(req, STORE_SCORE); }
static esp_err_t players_put(httpd_req_t *req) { return store_put(req, STORE_PLAYERS); }

static esp_err_t store_get(httpd_req_t *req, store_kind_t kind)
{
    char summary[200];
    score_store_summary(kind, summary, sizeof summary);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, summary);
}
static esp_err_t score_get(httpd_req_t *req) { return store_get(req, STORE_SCORE); }
static esp_err_t players_get(httpd_req_t *req) { return store_get(req, STORE_PLAYERS); }

/* Diagnostic du codec : GET = tous les registres, POST ?reg=0x00&val=0x16 = écriture non mémorisée. */
static esp_err_t codec_get(httpd_req_t *req)
{
    char buf[400];
    int n = snprintf(buf, sizeof buf, "{\"codec\":\"es8388\",\"regs\":[");
    for (int r = 0; r <= CODEC_REG_LAST; ++r) {
        uint8_t v = 0;
        if (codec_read_reg((uint8_t)r, &v) != ESP_OK)
            return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "lecture du codec impossible");
        n += snprintf(buf + n, sizeof buf - (size_t)n, "%s%u", r ? "," : "", (unsigned)v);
    }
    snprintf(buf + n, sizeof buf - (size_t)n, "]}");
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, buf);
}

static esp_err_t codec_post(httpd_req_t *req)
{
    char query[64], reg_s[12], val_s[12];
    if (httpd_req_get_url_query_str(req, query, sizeof query) != ESP_OK
        || httpd_query_key_value(query, "reg", reg_s, sizeof reg_s) != ESP_OK
        || httpd_query_key_value(query, "val", val_s, sizeof val_s) != ESP_OK)
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "attendu : ?reg=…&val=…");
    char *end1 = NULL, *end2 = NULL;
    const long reg = strtol(reg_s, &end1, 0), val = strtol(val_s, &end2, 0);
    if (*end1 || *end2 || reg < 0 || reg > CODEC_REG_LAST || val < 0 || val > 0xFF)
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "registre 0x00..0x34, valeur 0..255");
    uint8_t back = 0;
    if (codec_write_reg((uint8_t)reg, (uint8_t)val) != ESP_OK || codec_read_reg((uint8_t)reg, &back) != ESP_OK)
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "écriture du codec impossible");
    char msg[64];
    snprintf(msg, sizeof msg, "{\"reg\":%ld,\"val\":%u}", reg, (unsigned)back);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, msg);
}

esp_err_t http_server_start(void)
{
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.uri_match_fn = httpd_uri_match_wildcard;
    cfg.max_uri_handlers = 15;
    cfg.recv_wait_timeout = 10;
    cfg.stack_size = 6144;
    cfg.core_id = 0;
    httpd_handle_t srv = NULL;
    esp_err_t err = httpd_start(&srv, &cfg);
    if (err != ESP_OK)
        return err;
    const httpd_uri_t uris[] = {
        {.uri = "/info", .method = HTTP_GET, .handler = info_get},
        {.uri = "/fx", .method = HTTP_GET, .handler = fx_get},
        {.uri = "/files", .method = HTTP_GET, .handler = files_get},
        {.uri = "/checksum/*", .method = HTTP_GET, .handler = checksum_get},
        {.uri = "/files/*", .method = HTTP_PUT, .handler = files_put},
        {.uri = "/files/*", .method = HTTP_DELETE, .handler = files_delete},
        {.uri = "/ota", .method = HTTP_POST, .handler = ota_post},
        {.uri = "/wifi", .method = HTTP_GET, .handler = wifi_get},
        {.uri = "/wifi", .method = HTTP_POST, .handler = wifi_post},
        {.uri = MAPA_HTTP_SCORE, .method = HTTP_PUT, .handler = score_put},
        {.uri = MAPA_HTTP_SCORE, .method = HTTP_GET, .handler = score_get},
        {.uri = MAPA_HTTP_PLAYERS, .method = HTTP_PUT, .handler = players_put},
        {.uri = MAPA_HTTP_PLAYERS, .method = HTTP_GET, .handler = players_get},
        {.uri = "/codec", .method = HTTP_GET, .handler = codec_get},
        {.uri = "/codec", .method = HTTP_POST, .handler = codec_post},
    };
    for (size_t i = 0; i < sizeof uris / sizeof uris[0]; ++i)
        httpd_register_uri_handler(srv, &uris[i]);
    ESP_LOGI(TAG, "serveur HTTP prêt (port %d)", cfg.server_port);
    return ESP_OK;
}
