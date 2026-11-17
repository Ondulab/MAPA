#include "mapa_config.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void)
{
    char out[80];
    assert(mapa_form_field("ssid=Caf%C3%A9+%26+%2B%25%3D&password=", "ssid", out, sizeof out) == 1);
    assert(!strcmp(out, "Café & +%="));
    assert(mapa_form_field("password=", "password", out, sizeof out) == 1 && !out[0]);
    assert(mapa_form_field("ssid=MAPA", "password", out, sizeof out) == 0 && !out[0]);
    const char *bad[] = {"ssid=%", "ssid=%0", "ssid=%GG", "ssid=%00secret", "ssid=%0A", "ssid=%7F", "ssid=a&ssid=b"};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; ++i)
        assert(mapa_form_field(bad[i], "ssid", out, sizeof out) == -1 && !out[0]);
    assert(mapa_form_field("ssid=1234", "ssid", out, 4) == -1 && !out[0]);
    assert(mapa_form_field("ssid=123", "ssid", out, 4) == 1 && !strcmp(out, "123"));
    assert(mapa_wifi_valid(" MAPA ", "") && mapa_wifi_valid("Café", "&+=%abcd"));
    assert(!mapa_wifi_valid("", "12345678") && !mapa_wifi_valid("MAPA", "1234567"));
    assert(!mapa_wifi_valid("MAPA\n", "12345678"));
    char ssid[34], pass[65];
    memset(ssid, 'a', 32); ssid[32] = 0;
    memset(pass, 'b', 63); pass[63] = 0;
    assert(mapa_wifi_valid(ssid, pass));
    pass[63] = 'b'; pass[64] = 0;
    assert(!mapa_wifi_valid(ssid, pass));
    pass[63] = 0; ssid[32] = 'a'; ssid[33] = 0;
    assert(!mapa_wifi_valid(ssid, pass));
    assert(!mapa_wifi_valid("ééééééééééééééééé", "12345678"));

    mapa_serial_line_t line = {0};
    const char *cmd = "info\r\n";
    for (size_t i = 0; i < strlen(cmd) - 1; ++i) assert(mapa_serial_line_feed(&line, cmd[i]) == 0);
    assert(mapa_serial_line_feed(&line, '\n') == 1 && !strcmp(line.text, "info"));
    for (int i = 0; i < MAPA_USB_LINE_CAP + 10; ++i) assert(mapa_serial_line_feed(&line, 'x') == 0);
    // Une fin de ligne trop longue qui ressemble à une commande ne doit jamais être exécutée.
    for (const char *p = "reboot"; *p; ++p) assert(mapa_serial_line_feed(&line, *p) == 0);
    assert(mapa_serial_line_feed(&line, '\n') == -1);
    for (const char *p = "info"; *p; ++p) assert(mapa_serial_line_feed(&line, *p) == 0);
    assert(mapa_serial_line_feed(&line, '\n') == 1 && !strcmp(line.text, "info"));
    assert(mapa_serial_line_feed(&line, 0) == 0);
    assert(mapa_serial_line_feed(&line, '\n') == -1);
    puts("Formulaires Wi-Fi et cadrage USB : OK");
    return 0;
}
