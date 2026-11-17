#include "config_file.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void put(const char *path, const char *text)
{
    FILE *f = fopen(path, "wb"); assert(f);
    assert(fwrite(text, 1, strlen(text), f) == strlen(text));
    assert(fclose(f) == 0);
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    char path[256], backup[256], tmp[256], content[2048];
    snprintf(path, sizeof path, "%s/mapa.cfg", argv[1]);
    snprintf(backup, sizeof backup, "%s/mapa.cfg.bak", argv[1]);
    snprintf(tmp, sizeof tmp, "%s/mapa.cfg.tmp", argv[1]);
    config_file_t cfg;
    assert(config_file_read(path, &cfg) == CONFIG_FILE_ABSENT);
    assert(config_file_write_wifi(path, "MAPA", "12345678") == CONFIG_FILE_ABSENT);
    assert(access(path, F_OK) != 0); // ne crée pas de fichier absent
    put(path, "\xEF\xBB\xBF# oiseau\r\nssid=OLD\r\npassword=abcdefgh\r\nname=Merle\r\ncustom=keep");
    assert(config_file_read(path, &cfg) == CONFIG_FILE_OK && cfg.has_wifi);
    assert(!strcmp(cfg.ssid, "OLD") && !strcmp(cfg.password, "abcdefgh"));
    assert(config_file_write_wifi(path, " Café & +% ", " !secret=é ") == CONFIG_FILE_OK);
    assert(config_file_read(path, &cfg) == CONFIG_FILE_OK);
    assert(!strcmp(cfg.ssid, " Café & +% ") && !strcmp(cfg.password, " !secret=é "));
    assert(!strcmp(cfg.name, "Merle"));
    FILE *f = fopen(path, "rb"); assert(f);
    size_t n = fread(content, 1, sizeof content - 1, f); fclose(f); content[n] = 0;
    assert(strstr(content, "# oiseau\r\n") && strstr(content, "custom=keep\n"));
    assert(!strstr(content, "abcdefgh") && access(backup, F_OK) != 0);
    struct stat st; assert(stat(path, &st) == 0); const off_t size = st.st_size;
    for (int i = 0; i < 20; ++i) assert(config_file_write_wifi(path, " Café & +% ", " !secret=é ") == CONFIG_FILE_OK);
    assert(stat(path, &st) == 0 && st.st_size == size); // pas de croissance à chaque sauvegarde
    assert(config_file_write_name(path, "Rouge-gorge") == CONFIG_FILE_OK);
    assert(config_file_read(path, &cfg) == CONFIG_FILE_OK && !strcmp(cfg.name, "Rouge-gorge"));
    assert(config_file_write_wifi(path, "Open", "") == CONFIG_FILE_OK);
    assert(config_file_read(path, &cfg) == CONFIG_FILE_OK && cfg.password[0] == 0);
    assert(config_file_write_wifi(path, "MAPA", "short") == CONFIG_FILE_INVALID);
    assert(config_file_read(path, &cfg) == CONFIG_FILE_OK && !strcmp(cfg.ssid, "Open"));
    // Coupure entre les deux renommages : récupération de l'ancien fichier.
    assert(rename(path, backup) == 0); put(tmp, "ssid=unfinished");
    assert(config_file_read(path, &cfg) == CONFIG_FILE_OK && !strcmp(cfg.ssid, "Open"));
    assert(unlink(tmp) == 0);
    put(path, "ssid=BAD\nssid=duplicate\npassword=12345678\n");
    assert(config_file_read(path, &cfg) == CONFIG_FILE_INVALID);
    // Une configuration USB peut réparer les champs Wi-Fi invalides.
    assert(config_file_write_wifi(path, "MAPA", "abcdefgh") == CONFIG_FILE_OK);
    assert(config_file_read(path, &cfg) == CONFIG_FILE_OK && !strcmp(cfg.ssid, "MAPA"));
    assert(mkdir(tmp, 0700) == 0); // impossibilité d'écrire le temporaire
    assert(config_file_write_wifi(path, "NEW", "12345678") == CONFIG_FILE_IO);
    assert(config_file_read(path, &cfg) == CONFIG_FILE_OK && !strcmp(cfg.ssid, "MAPA"));
    assert(rmdir(tmp) == 0);
    put(path, "ssid=123456789012345678901234567890123\npassword=12345678\n");
    assert(config_file_read(path, &cfg) == CONFIG_FILE_INVALID);
    put(path, "password=12345678\n");
    assert(config_file_read(path, &cfg) == CONFIG_FILE_INVALID);
    put(path, "ssid=Open\n");
    assert(config_file_read(path, &cfg) == CONFIG_FILE_OK && !cfg.password[0]);
    puts("mapa.cfg : lecture, sauvegarde, récupération et erreurs OK");
    return 0;
}
