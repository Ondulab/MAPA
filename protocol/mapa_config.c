#include "mapa_config.h"
#include <string.h>

static int hex(unsigned char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

int mapa_form_field(const char *body, const char *key, char *out, size_t cap)
{
    if (!cap) return -1;
    out[0] = '\0';
    const size_t kl = strlen(key);
    bool found = false;
    for (const char *p = body; *p;) {
        const char *end = strchr(p, '&');
        if (!end) end = p + strlen(p);
        if ((size_t)(end - p) > kl && !strncmp(p, key, kl) && p[kl] == '=') {
            if (found) goto invalid;
            found = true;
            size_t n = 0;
            for (const char *q = p + kl + 1; q < end; ++q) {
                unsigned char c = (unsigned char)*q;
                if (c == '%') {
                    if (end - q < 3 || hex((unsigned char)q[1]) < 0 || hex((unsigned char)q[2]) < 0)
                        goto invalid;
                    c = (unsigned char)(16 * hex((unsigned char)q[1]) + hex((unsigned char)q[2]));
                    q += 2;
                } else if (c == '+') {
                    c = ' ';
                }
                if (c < 32 || c == 127 || n + 1 >= cap) goto invalid;
                out[n++] = (char)c;
            }
            out[n] = '\0';
        }
        p = *end ? end + 1 : end;
    }
    return found ? 1 : 0;
invalid:
    out[0] = '\0';
    return -1;
}

bool mapa_wifi_valid(const char *ssid, const char *password)
{
    const size_t ls = strlen(ssid), lp = strlen(password);
    if (ls < 1 || ls > 32 || (lp != 0 && (lp < 8 || lp > 63))) return false;
    for (const unsigned char *p = (const unsigned char *)ssid; *p; ++p)
        if (*p < 32 || *p == 127) return false;
    for (const unsigned char *p = (const unsigned char *)password; *p; ++p)
        if (*p < 32 || *p == 127) return false;
    return true;
}

int mapa_serial_line_feed(mapa_serial_line_t *line, unsigned char c)
{
    if (c == '\r') return 0;
    if (c == '\n') {
        const int result = line->discard ? -1 : (line->size ? 1 : 0);
        line->text[line->size] = '\0';
        line->size = 0;
        line->discard = false;
        return result;
    }
    if (c == 0 || line->size + 1 >= sizeof line->text) line->discard = true;
    if (!line->discard) line->text[line->size++] = (char)c;
    return 0;
}
