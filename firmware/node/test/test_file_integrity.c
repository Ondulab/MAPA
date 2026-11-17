#include "file_integrity.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>

static void put(const char *p, const char *text)
{
    FILE *f = fopen(p, "wb"); assert(f);
    assert(fwrite(text, 1, strlen(text), f) == strlen(text)); assert(fclose(f) == 0);
}
static bool cancel(void *unused) { (void)unused; return false; }
int main(int argc, char **argv)
{
    assert(argc == 2);
    char path[512], temporary[512], backup[512], hash[65], first[65]; int64_t size;
    snprintf(path, sizeof path, "%s/audio.wav", argv[1]);
    snprintf(temporary, sizeof temporary, "%s/audio.part", argv[1]);
    snprintf(backup, sizeof backup, "%s/audio.bak", argv[1]);
    put(path, "abc");
    assert(mapa_file_sha256(path, hash, &size, NULL, NULL) == 0 && size == 3);
    assert(strcmp(hash, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad") == 0);
    strcpy(first, hash);
    assert(mapa_sha256_valid(hash) && !mapa_sha256_valid("ab") && !mapa_sha256_valid(NULL));
    assert(mapa_file_sha256(path, hash, &size, cancel, NULL) == -2 && hash[0] == 0);
    assert(mapa_file_sha256(temporary, hash, &size, NULL, NULL) == -1);
    assert(mapa_file_install(temporary, path, backup) == -1); /* missing replacement preserves old */
    assert(mapa_file_sha256(path, hash, &size, NULL, NULL) == 0 && strcmp(hash, first) == 0);
    put(temporary, "abd");
    assert(mapa_file_sha256(temporary, hash, &size, NULL, NULL) == 0 && size == 3 && strcmp(hash, first) != 0);
    assert(mapa_file_install(temporary, path, backup) == 0 && access(backup, F_OK) != 0);
    assert(mapa_file_sha256(path, first, &size, NULL, NULL) == 0 && strcmp(first, hash) == 0);
    assert(rename(path, backup) == 0); /* cut after old -> backup */
    assert(mapa_file_recover(path, backup) == 0 && access(backup, F_OK) != 0);
    assert(mapa_file_sha256(path, first, &size, NULL, NULL) == 0 && strcmp(first, hash) == 0);
    put(backup, "previous"); /* cut after new -> destination */
    assert(mapa_file_recover(path, backup) == 0 && access(backup, F_OK) != 0);
    assert(mapa_file_sha256(path, first, &size, NULL, NULL) == 0 && strcmp(first, hash) == 0);
    put(temporary, "");
    assert(mapa_file_sha256(temporary, hash, &size, NULL, NULL) == 0 && size == 0);
    assert(strcmp(hash, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855") == 0);
    puts("file integrity: SHA-256, cancellation, equal-size changes, replacement, recovery OK");
    return 0;
}
