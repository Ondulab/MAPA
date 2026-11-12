#include "sdcard.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <fcntl.h>
#include <unistd.h>

#include "driver/sdmmc_host.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_vfs_fat.h"
#include "sdmmc_cmd.h"

static const char *TAG = "sd";

static sdmmc_card_t *s_card;
static char s_default[96];

esp_err_t sdcard_mount(void)
{
    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    host.max_freq_khz = SDMMC_FREQ_HIGHSPEED; /* 40 MHz, retombe à 20 si la carte refuse */

    sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
    slot.width = 1; /* mode 1 bit : CLK 14, CMD 15, D0 2 */
    slot.flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP;

    esp_vfs_fat_sdmmc_mount_config_t mcfg = {
        .format_if_mount_failed = false,
        .max_files = 6,
        .allocation_unit_size = 16 * 1024,
    };
    esp_err_t err = esp_vfs_fat_sdmmc_mount(SDCARD_BASE, &host, &slot, &mcfg, &s_card);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "pas de microSD montée (%s) — vérifier la carte et le DIP switch", esp_err_to_name(err));
        s_card = NULL;
        return err;
    }
    sdmmc_card_print_info(stdout, s_card);
    sdcard_rescan();
    ESP_LOGI(TAG, "libre : %d Mo, fichier par défaut : %s", sdcard_free_mb(), s_default[0] ? s_default : "(aucun .wav)");
    return ESP_OK;
}

bool sdcard_mounted(void) { return s_card != NULL; }

const char *sdcard_default_file(void) { return s_default; }

static bool is_wav(const char *n)
{
    size_t l = strlen(n);
    return l > 4 && strcasecmp(n + l - 4, ".wav") == 0 && n[0] != '.';
}

void sdcard_rescan(void)
{
    s_default[0] = '\0';
    if (!s_card)
        return;
    DIR *d = opendir(SDCARD_BASE);
    if (!d)
        return;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (e->d_type == DT_DIR || !is_wav(e->d_name) || strlen(e->d_name) >= sizeof s_default)
            continue;
        if (!s_default[0] || strcasecmp(e->d_name, s_default) < 0)
            strcpy(s_default, e->d_name);
    }
    closedir(d);
}

int sdcard_free_mb(void)
{
    if (!s_card)
        return -1;
    uint64_t total = 0, freeb = 0;
    if (esp_vfs_fat_info(SDCARD_BASE, &total, &freeb) != ESP_OK)
        return -1;
    return (int)(freeb / (1024 * 1024));
}

float sdcard_bench_read(size_t max_bytes, size_t chunk)
{
    if (!s_card || !s_default[0])
        return 0.0f;
    char path[128];
    snprintf(path, sizeof path, SDCARD_BASE "/%s", s_default);
    int fd = open(path, O_RDONLY);
    if (fd < 0)
        return 0.0f;
    uint8_t *buf = heap_caps_malloc(chunk, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    if (!buf) {
        close(fd);
        return 0.0f;
    }
    size_t total = 0;
    int64_t t0 = esp_timer_get_time();
    while (total < max_bytes) {
        ssize_t n = read(fd, buf, chunk);
        if (n <= 0)
            break;
        total += (size_t)n;
    }
    int64_t dt = esp_timer_get_time() - t0;
    free(buf);
    close(fd);
    return dt > 0 ? (float)total / (float)dt : 0.0f; /* octets/us = Mo/s */
}

float sdcard_bench_write(size_t bytes, size_t chunk)
{
    if (!s_card)
        return 0.0f;
    const char *path = SDCARD_BASE "/.mapa_bench.tmp";
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0)
        return 0.0f;
    uint8_t *buf = heap_caps_malloc(chunk, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    if (!buf) {
        close(fd);
        return 0.0f;
    }
    memset(buf, 0x5A, chunk);
    size_t total = 0;
    int64_t t0 = esp_timer_get_time();
    while (total < bytes && write(fd, buf, chunk) == (ssize_t)chunk)
        total += chunk;
    close(fd); /* inclut la mise à jour de la FAT */
    int64_t dt = esp_timer_get_time() - t0;
    free(buf);
    unlink(path);
    return dt > 0 ? (float)total / (float)dt : 0.0f;
}

bool sdcard_valid_name(const char *name)
{
    size_t l = name ? strlen(name) : 0;
    if (l == 0 || l > 90 || name[0] == '.')
        return false;
    for (size_t i = 0; i < l; ++i) {
        unsigned char c = (unsigned char)name[i];
        if (c < 0x20 || c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' ||
            c == '>' || c == '|')
            return false;
    }
    return strstr(name, "..") == NULL;
}
