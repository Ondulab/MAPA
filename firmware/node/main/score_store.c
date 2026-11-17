#include "score_store.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "audio_engine.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "file_integrity.h"
#include "mbedtls/sha256.h"
#include "score_json.h"
#include "sdcard.h"

static const char *TAG = "partition";

#define DIR_PATH SDCARD_BASE "/mapa"
static const char *const FILES[2] = {DIR_PATH "/score.json", DIR_PATH "/players.json"};
static const char *const TMPS[2] = {DIR_PATH "/score.tmp", DIR_PATH "/players.tmp"};
static const char *const BAKS[2] = {DIR_PATH "/score.bak", DIR_PATH "/players.bak"};

static char s_sha[2][65];

static void sha_hex(const char *data, size_t len, char out[65])
{
    unsigned char h[32];
    mbedtls_sha256((const unsigned char *)data, len, h, 0);
    for (int i = 0; i < 32; ++i)
        snprintf(out + 2 * i, 3, "%02x", h[i]);
}

static bool write_file(store_kind_t kind, const char *json, size_t len)
{
    if (!sdcard_mounted())
        return false;
    mkdir(DIR_PATH, 0775);
    FILE *f = fopen(TMPS[kind], "wb");
    if (!f)
        return false;
    const bool ok = fwrite(json, 1, len, f) == len && fflush(f) == 0;
    fclose(f);
    if (!ok || mapa_file_install(TMPS[kind], FILES[kind], BAKS[kind]) != 0) {
        remove(TMPS[kind]);
        return false;
    }
    return true;
}

static int apply(store_kind_t kind, const char *json, size_t len, const char *sha, char *err, size_t errlen)
{
    if (kind == STORE_PLAYERS) {
        /* séquences : ~20 Kio pour 8 lecteurs, jamais sur la pile de la tâche HTTP */
        pb_player_def_t *defs = heap_caps_calloc(PB_PLAYERS, sizeof *defs, MALLOC_CAP_8BIT);
        pb_sequence_t *seqs = heap_caps_calloc(PB_PLAYERS, sizeof *seqs, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!seqs)
            seqs = calloc(PB_PLAYERS, sizeof *seqs);
        int rc = -1;
        if (!defs || !seqs)
            snprintf(err, errlen, "mémoire insuffisante");
        else if (pb_players_parse(json, len, defs, seqs, err, errlen) == 0) {
            rc = -2;
            for (int tries = 0; tries < 50 && rc != 0; ++tries) { /* les précédents s'appliquent au bloc suivant */
                if (audio_players_submit(defs, seqs))
                    rc = 0;
                else
                    vTaskDelay(pdMS_TO_TICKS(5));
            }
            if (rc)
                snprintf(err, errlen, "lecteurs précédents en cours de mise en place, réessayer");
        }
        free(defs);
        free(seqs);
        if (rc == 0)
            snprintf(s_sha[kind], sizeof s_sha[kind], "%s", sha);
        return rc;
    }
    pb_score_t *s = audio_score_acquire();
    if (!s) {
        snprintf(err, errlen, "partition précédente en cours de mise en place, réessayer");
        return -2;
    }
    if (pb_score_parse(json, len, s, audio_voices(), err, errlen) != 0) {
        audio_score_release(s);
        return -1;
    }
    snprintf(s->sha, sizeof s->sha, "%s", sha);
    audio_score_submit(s);
    snprintf(s_sha[kind], sizeof s_sha[kind], "%s", sha);
    return 0;
}

int score_store_put(store_kind_t kind, const char *json, size_t len, const char *expected, bool *persisted,
                    char sha[65], char *err, size_t errlen)
{
    sha_hex(json, len, sha);
    if (expected && expected[0] && strcasecmp(expected, sha) != 0) {
        snprintf(err, errlen, "empreinte SHA-256 différente : contenu altéré pendant l'envoi");
        return -1;
    }
    const int rc = apply(kind, json, len, sha, err, errlen);
    if (rc != 0)
        return rc;
    *persisted = write_file(kind, json, len);
    if (!*persisted)
        ESP_LOGW(TAG, "%s appliqué en mémoire seulement (SD absente ou en erreur)", kind ? "lecteurs" : "partition");
    return 0;
}

void score_store_summary(store_kind_t kind, char *buf, size_t len)
{
    pb_status_t st;
    audio_status(&st);
    if (kind == STORE_SCORE)
        snprintf(buf, len, "{\"sha256\":\"%s\",\"clips\":%d,\"voices\":%d}", st.score_sha, st.score_clips,
                 audio_voices());
    else
        snprintf(buf, len, "{\"sha256\":\"%s\",\"players\":%d}", s_sha[STORE_PLAYERS], PB_PLAYERS);
}

void score_store_load(void)
{
    if (!sdcard_mounted())
        return;
    for (int kind = 0; kind < 2; ++kind) {
        mapa_file_recover(FILES[kind], BAKS[kind]);
        FILE *f = fopen(FILES[kind], "rb");
        if (!f)
            continue;
        fseek(f, 0, SEEK_END);
        const long size = ftell(f);
        fseek(f, 0, SEEK_SET);
        char *buf = size > 0 && size <= SCORE_STORE_MAX_BYTES ? heap_caps_malloc((size_t)size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) : NULL;
        if (!buf && size > 0 && size <= SCORE_STORE_MAX_BYTES)
            buf = malloc((size_t)size);
        char err[120] = "";
        if (buf && fread(buf, 1, (size_t)size, f) == (size_t)size) {
            char sha[65];
            sha_hex(buf, (size_t)size, sha);
            if (apply((store_kind_t)kind, buf, (size_t)size, sha, err, sizeof err) == 0)
                ESP_LOGI(TAG, "%s rechargé depuis la SD", kind ? "lecteurs" : "partition");
            else
                ESP_LOGW(TAG, "%s sur la SD ignoré : %s", kind ? "lecteurs" : "partition", err);
        }
        free(buf);
        fclose(f);
    }
}
