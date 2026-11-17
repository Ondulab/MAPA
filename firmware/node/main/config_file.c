#include "config_file.h"
#include "mapa_config.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define CFG_LIMIT 8192

static int paths(const char *path, char *tmp, char *backup, size_t cap)
{
    return snprintf(tmp, cap, "%s.tmp", path) < (int)cap &&
           snprintf(backup, cap, "%s.bak", path) < (int)cap ? 0 : CONFIG_FILE_IO;
}

static int read_text(const char *path, char **text, size_t *size)
{
    char tmp[256], backup[256];
    if (paths(path, tmp, backup, sizeof tmp)) return CONFIG_FILE_IO;
    int fd = open(path, O_RDONLY);
    if (fd < 0 && errno == ENOENT) {
        /* Un fichier installé prévaut toujours. Un .tmp seul n'est jamais accepté. */
        if (rename(backup, path) == 0) fd = open(path, O_RDONLY);
        else return errno == ENOENT ? CONFIG_FILE_ABSENT : CONFIG_FILE_IO;
    }
    if (fd < 0) return CONFIG_FILE_IO;
    struct stat st;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) { close(fd); return CONFIG_FILE_IO; }
    if (st.st_size < 0 || st.st_size > CFG_LIMIT) { close(fd); return CONFIG_FILE_INVALID; }
    char *data = malloc(CFG_LIMIT + 1);
    if (!data) { close(fd); return CONFIG_FILE_IO; }
    size_t n = 0;
    for (;;) {
        const ssize_t got = read(fd, data + n, CFG_LIMIT + 1 - n);
        if (got < 0 && errno == EINTR) continue;
        if (got < 0) { free(data); close(fd); return CONFIG_FILE_IO; }
        if (got == 0) break;
        n += (size_t)got;
        if (n > CFG_LIMIT) { free(data); close(fd); return CONFIG_FILE_INVALID; }
    }
    close(fd);
    if (memchr(data, 0, n)) { free(data); return CONFIG_FILE_INVALID; }
    data[n] = 0;
    *text = data; *size = n;
    return CONFIG_FILE_OK;
}

/* Reconnaît la clé sans toucher à la valeur : les espaces du SSID/MDP sont significatifs.
 * Les espaces autour de la clé et les fins CRLF sont acceptés. */
static int field(const char *begin, const char *end, const char **value, size_t *length)
{
    if (end - begin >= 3 && !memcmp(begin, "\xEF\xBB\xBF", 3)) begin += 3;
    while (begin < end && (*begin == ' ' || *begin == '\t')) ++begin;
    if (begin == end || *begin == '#' || *begin == ';') return 0;
    const char *eq = memchr(begin, '=', (size_t)(end - begin));
    if (!eq) return 0;
    const char *ke = eq;
    while (ke > begin && (ke[-1] == ' ' || ke[-1] == '\t')) --ke;
    int key = 0;
    if (ke - begin == 4 && !memcmp(begin, "ssid", 4)) key = 1;
    if (ke - begin == 8 && !memcmp(begin, "password", 8)) key = 2;
    if (ke - begin == 4 && !memcmp(begin, "name", 4)) key = 3;
    if (end > eq && end[-1] == '\r') --end;
    *value = eq + 1; *length = (size_t)(end - eq - 1);
    return key;
}

int config_file_read(const char *path, config_file_t *cfg)
{
    memset(cfg, 0, sizeof *cfg);
    char *text = NULL; size_t size = 0;
    int result = read_text(path, &text, &size);
    if (result != CONFIG_FILE_OK) return result;
    bool seen[4] = {false};
    for (const char *p = text; p < text + size;) {
        const char *end = strchr(p, '\n');
        if (!end) end = text + size;
        const char *value; size_t n;
        const int key = field(p, end, &value, &n);
        if (key) {
            char *dst = key == 1 ? cfg->ssid : key == 2 ? cfg->password : cfg->name;
            const size_t cap = key == 1 ? sizeof cfg->ssid : key == 2 ? sizeof cfg->password : sizeof cfg->name;
            if (seen[key] || n >= cap) { result = CONFIG_FILE_INVALID; break; }
            for (size_t i = 0; i < n; ++i)
                if ((unsigned char)value[i] < 32 || (unsigned char)value[i] == 127) result = CONFIG_FILE_INVALID;
            if (result != CONFIG_FILE_OK) break;
            memcpy(dst, value, n); dst[n] = 0; seen[key] = true;
        }
        p = *end ? end + 1 : end;
    }
    free(text);
    cfg->has_wifi = seen[1]; cfg->has_name = seen[3];
    /* password absent avec ssid = réseau ouvert ; password seul = fichier invalide. */
    if ((seen[2] && !seen[1]) || (seen[1] && !mapa_wifi_valid(cfg->ssid, cfg->password))) result = CONFIG_FILE_INVALID;
    if (result != CONFIG_FILE_OK) memset(cfg, 0, sizeof *cfg);
    return result;
}

static int write_all(int fd, const char *data, size_t size)
{
    while (size) {
        const ssize_t n = write(fd, data, size);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return CONFIG_FILE_IO;
        data += n; size -= (size_t)n;
    }
    return CONFIG_FILE_OK;
}

static int update(const char *path, const char *ssid, const char *password, const char *name)
{
    char *text = NULL; size_t size = 0;
    int result = read_text(path, &text, &size);
    if (result != CONFIG_FILE_OK) return result;
    char tmp[256], backup[256];
    if (paths(path, tmp, backup, sizeof tmp)) { free(text); return CONFIG_FILE_IO; }
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0) { free(text); return CONFIG_FILE_IO; }
    bool needs_newline = false;
    /* Remplace toutes les occurrences actives des champs visés, sans recopier l'ancien secret. */
    for (const char *p = text; p < text + size && result == CONFIG_FILE_OK;) {
        const char *end = strchr(p, '\n');
        if (!end) end = text + size;
        const char *value; size_t n;
        const int key = field(p, end, &value, &n);
        if (!((ssid && (key == 1 || key == 2)) || (name && key == 3))) {
            result = write_all(fd, p, (size_t)(end - p) + (*end ? 1 : 0));
            needs_newline = !*end && end > p;
        }
        p = *end ? end + 1 : end;
    }
    free(text);
    char line[256];
    int n = ssid ? snprintf(line, sizeof line, "%sssid=%s\npassword=%s\n", needs_newline ? "\n" : "", ssid, password)
                 : snprintf(line, sizeof line, "%sname=%s\n", needs_newline ? "\n" : "", name);
    if (result == CONFIG_FILE_OK) result = write_all(fd, line, (size_t)n);
    if (result == CONFIG_FILE_OK && fsync(fd) != 0) result = CONFIG_FILE_IO;
    if (close(fd) != 0) result = CONFIG_FILE_IO;
    if (result != CONFIG_FILE_OK) { unlink(tmp); return result; }
    /* Valide le fichier entier avant de remplacer l'original. */
    config_file_t check;
    result = config_file_read(tmp, &check);
    if (result != CONFIG_FILE_OK) { unlink(tmp); return result; }
    if (unlink(backup) != 0 && errno != ENOENT) { unlink(tmp); return CONFIG_FILE_IO; }
    if (rename(path, backup) != 0) { unlink(tmp); return CONFIG_FILE_IO; }
    if (rename(tmp, path) != 0) {
        rename(backup, path);
        unlink(tmp);
        return CONFIG_FILE_IO;
    }
    /* Ne conserve pas en clair l'ancien mot de passe après une mise à jour réussie. */
    unlink(backup);
    return CONFIG_FILE_OK;
}

int config_file_write_wifi(const char *path, const char *ssid, const char *password)
{
    if (!mapa_wifi_valid(ssid, password)) return CONFIG_FILE_INVALID;
    return update(path, ssid, password, NULL);
}

int config_file_write_name(const char *path, const char *name)
{
    if (strlen(name) > 31) return CONFIG_FILE_INVALID;
    for (const unsigned char *p = (const unsigned char *)name; *p; ++p)
        if (*p < 32 || *p == 127) return CONFIG_FILE_INVALID;
    return update(path, NULL, NULL, name);
}
