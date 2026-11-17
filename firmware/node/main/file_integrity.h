#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Portable POSIX helpers. 0 = success, -1 = I/O, -2 = cancelled. */
typedef bool (*mapa_file_continue_t)(void *context);
int mapa_file_sha256(const char *path, char hex[65], int64_t *size,
                     mapa_file_continue_t keep_going, void *context);
bool mapa_sha256_valid(const char *hex);
/* FAT has no rename-over-existing. Preserve the previous file until the
 * verified temporary file has been installed; recover after a power cut. */
int mapa_file_recover(const char *path, const char *backup);
int mapa_file_install(const char *temporary, const char *path, const char *backup);
