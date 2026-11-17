#include "file_integrity.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "mbedtls/sha256.h"

bool mapa_sha256_valid(const char *hex)
{
    if (!hex || strlen(hex) != 64) return false;
    for (int i = 0; i < 64; ++i)
        if (!((hex[i] >= '0' && hex[i] <= '9') || (hex[i] >= 'a' && hex[i] <= 'f')))
            return false;
    return true;
}

int mapa_file_sha256(const char *path, char hex[65], int64_t *size,
                     mapa_file_continue_t keep_going, void *context)
{
    hex[0] = 0;
    *size = 0;
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    unsigned char *buf = malloc(32768), digest[32];
    mbedtls_sha256_context sha;
    mbedtls_sha256_init(&sha);
    int result = buf && mbedtls_sha256_starts(&sha, 0) == 0 ? 0 : -1;
    struct stat before, after;
    if (fstat(fileno(f), &before) != 0 || !S_ISREG(before.st_mode)) result = -1;
    while (result == 0) {
        if (keep_going && !keep_going(context)) { result = -2; break; }
        size_t n = fread(buf, 1, 32768, f);
        if (n && mbedtls_sha256_update(&sha, buf, n) != 0) { result = -1; break; }
        *size += (int64_t)n;
        if (n < 32768) {
            if (ferror(f)) result = -1;
            break;
        }
    }
    if (result == 0 && (fstat(fileno(f), &after) != 0 || *size != before.st_size ||
                       before.st_size != after.st_size || before.st_mtime != after.st_mtime)) result = -1;
    if (fclose(f) != 0) result = -1;
    if (result == 0 && mbedtls_sha256_finish(&sha, digest) != 0) result = -1;
    mbedtls_sha256_free(&sha);
    free(buf);
    if (result == 0) {
        static const char digits[] = "0123456789abcdef";
        for (int i = 0; i < 32; ++i) { hex[i * 2] = digits[digest[i] >> 4]; hex[i * 2 + 1] = digits[digest[i] & 15]; }
        hex[64] = 0;
    }
    return result;
}

int mapa_file_recover(const char *path, const char *backup)
{
    struct stat st;
    if (stat(backup, &st) != 0) return errno == ENOENT ? 0 : -1;
    if (!S_ISREG(st.st_mode)) return -1;
    if (stat(path, &st) == 0) return S_ISREG(st.st_mode) ? unlink(backup) : -1;
    return errno == ENOENT ? rename(backup, path) : -1;
}

int mapa_file_install(const char *temporary, const char *path, const char *backup)
{
    struct stat st;
    if (stat(temporary, &st) != 0 || !S_ISREG(st.st_mode)) return -1;
    if (mapa_file_recover(path, backup) != 0) return -1;
    bool had_previous = stat(path, &st) == 0;
    if (!had_previous && errno != ENOENT) return -1;
    if (had_previous && (!S_ISREG(st.st_mode) || rename(path, backup) != 0)) return -1;
    if (rename(temporary, path) != 0) {
        if (had_previous) (void)rename(backup, path); /* leave backup recoverable if restore fails */
        return -1;
    }
    /* A leftover backup is harmless and removed at the next boot. */
    if (had_previous) (void)unlink(backup);
    return 0;
}
