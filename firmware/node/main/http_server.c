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
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "node_config.h"
#include "sdcard.h"

static const char *TAG = "http";
#define IO_CHUNK 32768 /* écritures SD alignées de 32 ko */

/* décode le nom après le préfixe d'URI (%xx et '+') ; false si invalide */
static bool name_from_uri(const char *uri, const char *prefix, char *out, size_t cap)
{
    const char *p = uri + strlen(prefix);
    const char *q = strchr(p, '?');
    size_t o = 0;
    for (; *p && p != q && o + 1 < cap; ++p) {
        if (*p == '%' && isxdigit((unsigned char)p[1]) && isxdigit((unsigned char)p[2])) {
            char hex[3] = {p[1], p[2], 0};
            out[o++] = (char)strtol(hex, NULL, 16);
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
    char name[64], buf[512];
    json_escape(name, sizeof name, g_cfg.name);
    uint32_t corr, sdu, i2su;
    int32_t err;
    audio_get_stats(&corr, &sdu, &i2su, &err);
    snprintf(buf, sizeof buf,
             "{\"mac\":\"%s\",\"name\":\"%s\",\"fw\":\"%s\",\"state\":%d,\"offset_us\":%lld,\"rtt_us\":%d,\"drift_ppm\":%.2f,"
             "\"sd_free_mb\":%d,\"sync_corrections\":%u,\"sync_error_frames\":%d,\"sd_underruns\":%u,"
             "\"i2s_underruns\":%u,\"rate_ppm\":%.1f,\"heap\":%u,\"psram_free\":%u}",
             g_cfg.mac, name, esp_app_get_description()->version, (int)audio_state(),
             (long long)clock_sync_global_offset_us(), (int)clock_sync_global_rtt_us(),
             (double)clock_sync_global_drift_ppm(), sdcard_free_mb(),
             (unsigned)corr, (int)err, (unsigned)sdu, (unsigned)i2su, (double)audio_get_rate_ppm(),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, buf);
}

static esp_err_t files_get(httpd_req_t *req)
{
    httpd_resp_set_type(req, "application/json");
    if (!sdcard_mounted())
        return httpd_resp_sendstr(req, "{\"files\":[],\"free_mb\":-1}");
    DIR *d = opendir(SDCARD_BASE);
    if (!d)
        return httpd_resp_send_500(req);
    httpd_resp_sendstr_chunk(req, "{\"files\":[");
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

static esp_err_t files_put(httpd_req_t *req)
{
    char name[96], path[128], tmp[136];
    if (!sdcard_mounted())
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "pas de SD");
    if (!name_from_uri(req->uri, "/files/", name, sizeof name))
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "nom de fichier invalide");
    snprintf(path, sizeof path, SDCARD_BASE "/%s", name);
    snprintf(tmp, sizeof tmp, "%s.part", path);

    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0)
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "ouverture impossible");
    char *buf = heap_caps_malloc(IO_CHUNK, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
    if (!buf) {
        close(fd);
        return httpd_resp_send_500(req);
    }
    size_t remaining = req->content_len, total = 0, fill = 0;
    bool ok = true;
    int64_t t0 = esp_timer_get_time();
    while (remaining > 0) {
        /* remplit le tampon (plusieurs recv) avant d'écrire : la SD préfère les gros blocs */
        size_t want = IO_CHUNK - fill;
        if (want > remaining)
            want = remaining;
        int r = httpd_req_recv(req, buf + fill, want);
        if (r == HTTPD_SOCK_ERR_TIMEOUT)
            continue;
        if (r <= 0) {
            ok = false;
            break;
        }
        fill += (size_t)r;
        remaining -= (size_t)r;
        total += (size_t)r;
        if (fill == IO_CHUNK || remaining == 0) {
            if (write(fd, buf, fill) != (ssize_t)fill) {
                ok = false;
                break;
            }
            fill = 0;
        }
    }
    free(buf);
    close(fd);
    if (!ok) {
        unlink(tmp);
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "écriture interrompue");
    }
    unlink(path);
    rename(tmp, path);
    sdcard_rescan();
    int64_t dt = esp_timer_get_time() - t0;
    ESP_LOGI(TAG, "reçu %s (%u octets) en %.1f s, %.2f Mo/s", name, (unsigned)total, (double)dt / 1e6,
             dt > 0 ? (double)total / (double)dt : 0.0);
    char msg[160];
    snprintf(msg, sizeof msg, "{\"ok\":true,\"name\":\"%s\",\"size\":%u}", name, (unsigned)total);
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

esp_err_t http_server_start(void)
{
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.uri_match_fn = httpd_uri_match_wildcard;
    cfg.recv_wait_timeout = 10;
    cfg.stack_size = 6144;
    cfg.core_id = 0;
    httpd_handle_t srv = NULL;
    esp_err_t err = httpd_start(&srv, &cfg);
    if (err != ESP_OK)
        return err;
    const httpd_uri_t uris[] = {
        {.uri = "/info", .method = HTTP_GET, .handler = info_get},
        {.uri = "/files", .method = HTTP_GET, .handler = files_get},
        {.uri = "/files/*", .method = HTTP_PUT, .handler = files_put},
        {.uri = "/files/*", .method = HTTP_DELETE, .handler = files_delete},
        {.uri = "/ota", .method = HTTP_POST, .handler = ota_post},
    };
    for (size_t i = 0; i < sizeof uris / sizeof uris[0]; ++i)
        httpd_register_uri_handler(srv, &uris[i]);
    ESP_LOGI(TAG, "serveur HTTP prêt (port %d)", cfg.server_port);
    return ESP_OK;
}
