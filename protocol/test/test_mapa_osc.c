/* Host unit test for the shared OSC codec: cc -I.. test_mapa_osc.c ../mapa_osc.c */
#include "mapa_osc.h"
#include "mapa_protocol.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void)
{
    uint8_t buf[256];
    mapa_osc_msg_t m;
    int n;

    /* round trip, every type */
    n = mapa_osc_build(buf, sizeof buf, MAPA_OSC_PLAY, "ishhi", 0, "merle.wav",
                       (int64_t)1234567890123LL, (int64_t)-5, 1);
    assert(n > 0 && (n % 4) == 0);
    assert(mapa_osc_parse(buf, (size_t)n, &m) == 0);
    assert(strcmp(m.address, "/mapa/play") == 0);
    assert(strcmp(m.types, "ishhi") == 0 && m.argc == 5);
    assert(mapa_osc_get_i32(&m, 0, -1) == 0);
    assert(strcmp(mapa_osc_get_str(&m, 1, ""), "merle.wav") == 0);
    assert(mapa_osc_get_i64(&m, 2, 0) == 1234567890123LL);
    assert(mapa_osc_get_i64(&m, 3, 0) == -5);
    assert(mapa_osc_get_i32(&m, 4, 0) == 1);

    n = mapa_osc_build(buf, sizeof buf, MAPA_OSC_GAIN, "ifi", 0, 0.5, 40);
    assert(mapa_osc_parse(buf, (size_t)n, &m) == 0);
    assert(mapa_osc_get_f32(&m, 1, 0.f) == 0.5f);
    assert(mapa_osc_get_f32(&m, 2, 0.f) == 40.f); /* coercion i->f */

    /* known encoding: "/a" ",i" 1 => 12 bytes */
    n = mapa_osc_build(buf, sizeof buf, "/a", "i", 1);
    assert(n == 12);
    assert(memcmp(buf, "/a\0\0,i\0\0\0\0\0\x01", 12) == 0);

    /* empty string arg and no args */
    n = mapa_osc_build(buf, sizeof buf, "/mapa/welcome", "");
    assert(n == 16 + 4);
    assert(mapa_osc_parse(buf, (size_t)n, &m) == 0 && m.argc == 0);
    n = mapa_osc_build(buf, sizeof buf, "/x", "s", "");
    assert(mapa_osc_parse(buf, (size_t)n, &m) == 0 && strcmp(mapa_osc_get_str(&m, 0, "?"), "") == 0);

    /* overflow and malformed input */
    assert(mapa_osc_build(buf, 8, "/mapa/hello", "") == -1);
    assert(mapa_osc_parse((const uint8_t *)"/ab", 3, &m) == -1);
    n = mapa_osc_build(buf, sizeof buf, "/x", "h", (int64_t)1);
    assert(mapa_osc_parse(buf, (size_t)n - 4, &m) == -1); /* truncated */
    buf[0] = 'x';
    assert(mapa_osc_parse(buf, (size_t)n, &m) == -1);

    /* defaults on out-of-range */
    assert(mapa_osc_get_i32(&m, 99, 7) == 7);

    assert(sizeof(mapa_stream_header_t) == 24);
    printf("test_mapa_osc: OK\n");
    return 0;
}
