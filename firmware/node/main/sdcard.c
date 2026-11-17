#include "sdcard.h"
#include "file_integrity.h"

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
        .max_files = 10, /* 4 voix + transferts, partition, mapa.cfg */
        .allocation_unit_size = 16 * 1024,
    };
    esp_err_t err = esp_vfs_fat_sdmmc_mount(SDCARD_BASE, &host, &slot, &mcfg, &s_card);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "pas de microSD montée (%s) — vérifier la carte et le DIP switch", esp_err_to_name(err));
        s_card = NULL;
        return err;
    }
    sdmmc_card_print_info(stdout, s_card);
    /* Recover an interrupted FAT rename before choosing the default WAV. */
    DIR *pending = opendir(SDCARD_BASE);
    struct dirent *entry;
    while (pending && (entry = readdir(pending)) != NULL) {
        size_t len = strlen(entry->d_name);
        if (len <= 10 || strncmp(entry->d_name, ".mapa-", 6) != 0 ||
            strcmp(entry->d_name + len - 4, ".bak") != 0 || len - 10 > 90) continue;
        char name[96], path[128], backup[144];
        memcpy(name, entry->d_name + 6, len - 10);
        name[len - 10] = 0;
        if (!sdcard_valid_name(name)) continue;
        snprintf(path, sizeof path, SDCARD_BASE "/%s", name);
        snprintf(backup, sizeof backup, SDCARD_BASE "/.mapa-%s.bak", name);
        if (mapa_file_recover(path, backup) != 0)
            ESP_LOGE(TAG, "récupération impossible : %s", name);
    }
    if (pending) closedir(pending);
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
