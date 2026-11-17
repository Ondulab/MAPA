/* Tests hôte du module de voix (plan 0.3, lot 1, tâche F1). */
#include "voice.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Fichier simulé : rampe (valeur = indice de trame), ou constante. */
typedef struct {
    uint32_t frames;
    int mode; /* 0 rampe, 1 constante 1000, 2 sinus */
} file_t;

static int16_t sample_at(const file_t *f, uint32_t k)
{
    switch (f->mode) {
    case 1: return 1000;
    case 2: return (int16_t)(12000.0 * sin(2.0 * M_PI * 441.0 * k / 48000.0));
    default: return (int16_t)(k % 30000);
    }
}

static int file_read(void *ctx, uint32_t frame, int n, int16_t *dst)
{
    const file_t *f = ctx;
    int got = 0;
    for (; got < n && frame + (uint32_t)got < f->frames; ++got) {
        const int16_t v = sample_at(f, frame + (uint32_t)got);
        dst[2 * got] = v;
        dst[2 * got + 1] = (int16_t)-v;
    }
    return got;
}

#define CAP 1024
static int16_t ring_mem[2 * CAP];

/* Lit tout le flux à plat (jusqu'à max trames) en vidant l'anneau au fur et à mesure. */
static int drain(voice_stream_t *s, voice_ring_t *r, file_t *f, int16_t *out, int max)
{
    int got = 0;
    while (got < max) {
        voice_stream_fill(s, r, file_read, f, CAP);
        const uint32_t used = voice_ring_used(r);
        if (used == 0 && r->eof)
            break;
        for (uint32_t k = 0; k < used && got < max; ++k, ++got) {
            out[got] = r->buf[2 * (r->rd % r->cap)];
            r->rd++;
        }
    }
    return got;
}

static void test_ring_and_plain_stream(void)
{
    file_t f = {.frames = 5000, .mode = 0};
    voice_ring_t r;
    voice_ring_init(&r, ring_mem, CAP);
    voice_region_t g = {.in = 100, .out = 3100};
    voice_stream_t s;
    voice_stream_start(&s, &g, 0);
    static int16_t out[8000];
    const int n = drain(&s, &r, &f, out, 8000);
    assert(n == 3000 && r.eof && !s.error);
    for (int k = 0; k < n; ++k)
        assert(out[k] == 100 + k); /* passe plusieurs fois le bord de l'anneau */
    assert(voice_region_length(&s.reg) == 3000);
}

static void test_loop_without_xfade(void)
{
    file_t f = {.frames = 5000, .mode = 0};
    voice_ring_t r;
    voice_ring_init(&r, ring_mem, CAP);
    voice_region_t g = {.in = 0, .out = 600, .loop = true, .loop_in = 200, .loop_out = 500};
    voice_stream_t s;
    voice_stream_start(&s, &g, 0);
    static int16_t out[2000];
    assert(drain(&s, &r, &f, out, 2000) == 2000 && !r.eof);
    for (int k = 0; k < 2000; ++k) {
        const int expect = k < 500 ? k : 200 + (k - 500) % 300;
        assert(out[k] == expect);
    }
}

static void test_loop_seek(void)
{
    file_t f = {.frames = 5000, .mode = 0};
    voice_ring_t r;
    voice_ring_init(&r, ring_mem, CAP);
    voice_region_t g = {.in = 0, .out = 600, .loop = true, .loop_in = 200, .loop_out = 500};
    voice_stream_t s;
    voice_stream_start(&s, &g, 500 + 300 * 3 + 50); /* 4e passage, 50 trames après loop_in */
    int16_t out[4];
    drain(&s, &r, &f, out, 4);
    assert(out[0] == 250);
}

/* Fondu enchaîné : un signal constant reste constant ; une rampe ne saute plus. */
static void test_loop_xfade(void)
{
    voice_ring_t r;
    voice_ring_init(&r, ring_mem, CAP);
    file_t c = {.frames = 5000, .mode = 1};
    voice_region_t g = {.in = 0, .out = 600, .loop = true, .loop_in = 200, .loop_out = 500, .xfade = 100};
    voice_stream_t s;
    voice_stream_start(&s, &g, 0);
    static int16_t out[3000];
    drain(&s, &r, &c, out, 3000);
    for (int k = 0; k < 3000; ++k)
        assert(abs(out[k] - 1000) <= 1);

    voice_ring_init(&r, ring_mem, CAP);
    file_t ramp = {.frames = 5000, .mode = 0};
    voice_stream_start(&s, &g, 0);
    drain(&s, &r, &ramp, out, 3000);
    int max_jump = 0;
    for (int k = 1; k < 3000; ++k)
        if (abs(out[k] - out[k - 1]) > max_jump)
            max_jump = abs(out[k] - out[k - 1]);
    /* sans fondu : saut de 300 ; avec 100 trames : pente ≤ 1 + 300/100 */
    assert(max_jump <= 5);
    /* la période reste exactement loop_out - loop_in */
    for (int k = 600; k < 2600; ++k)
        assert(out[k] == out[k + 300]);
    /* fondu impossible au-delà de la matière avant loop_in */
    voice_region_t g2 = {.in = 0, .out = 600, .loop = true, .loop_in = 30, .loop_out = 500, .xfade = 100};
    assert(voice_region_normalize(&g2) && g2.xfade == 30);
}

/* Remplit l'anneau depuis le flux et rend n trames ; retourne les trames produites. */
static int play(voice_t *v, voice_stream_t *s, file_t *f, float *mix, int n, double ratio)
{
    int done = 0;
    while (done < n) {
        voice_stream_fill(s, v->ring, file_read, f, CAP);
        const int chunk = n - done < 240 ? n - done : 240;
        const int got = voice_render(v, mix + 2 * done, chunk, ratio);
        done += got;
        if (got < chunk)
            break;
    }
    return done;
}

static void test_speed_and_end(void)
{
    file_t f = {.frames = 5000, .mode = 0};
    voice_ring_t r;
    voice_ring_init(&r, ring_mem, CAP);
    voice_region_t g = {.in = 0, .out = 1000};
    voice_stream_t s;
    voice_stream_start(&s, &g, 0);
    voice_t v;
    voice_init(&v, &r);
    voice_begin(&v, voice_region_length(&g), 0, 1.0f, 1.0f, 0, 0, 0);
    static float mix[2 * 6000];
    memset(mix, 0, sizeof mix);
    int n = play(&v, &s, &f, mix, 6000, 1.0);
    assert(n == 1000 && v.state == VOICE_FINISHED);
    for (int k = 0; k < 1000; ++k) {
        assert(fabsf(mix[2 * k] * 32768.0f - (float)k) < 1e-3f);
        assert(fabsf(mix[2 * k + 1] * 32768.0f + (float)k) < 1e-3f);
    }

    voice_ring_init(&r, ring_mem, CAP);
    voice_stream_start(&s, &g, 0);
    voice_begin(&v, 1000, 0, 1.0f, 0.5f, 0, 0, 0);
    memset(mix, 0, sizeof mix);
    n = play(&v, &s, &f, mix, 6000, 1.0);
    assert(abs(n - 2000) <= 1); /* ×0,5 : durée doublée */
    assert(fabsf(mix[2 * 3] * 32768.0f - 1.5f) < 1e-3f); /* interpolation linéaire */

    voice_ring_init(&r, ring_mem, CAP);
    voice_stream_start(&s, &g, 0);
    voice_begin(&v, 1000, 0, 1.0f, 2.0f, 0, 0, 0);
    memset(mix, 0, sizeof mix);
    n = play(&v, &s, &f, mix, 6000, 1.0);
    assert(abs(n - 500) <= 1);

    /* correction de synchro : multiplie la vitesse */
    voice_ring_init(&r, ring_mem, CAP);
    voice_stream_start(&s, &g, 0);
    voice_begin(&v, 1000, 0, 1.0f, 1.0f, 0, 0, 0);
    memset(mix, 0, sizeof mix);
    n = play(&v, &s, &f, mix, 6000, 1.01);
    assert(n == 991); /* positions k × 1,01 < 1000 */
}

/* Pause sans rampe : la suite rendue est identique à une lecture continue. */
static void test_pause_exact(void)
{
    file_t f = {.frames = 20000, .mode = 2};
    voice_region_t g = {.in = 0, .out = 6000};
    voice_ring_t r;
    voice_stream_t s;
    voice_t v;
    static float ref[2 * 6000], got[2 * 6000], tmp[2 * 600];

    voice_ring_init(&r, ring_mem, CAP);
    voice_stream_start(&s, &g, 0);
    voice_init(&v, &r);
    voice_begin(&v, 6000, 0, 0.8f, 0.75f, 0, 0, 0);
    memset(ref, 0, sizeof ref);
    const int nref = play(&v, &s, &f, ref, 6000, 1.0);

    voice_ring_init(&r, ring_mem, CAP);
    voice_stream_start(&s, &g, 0);
    voice_begin(&v, 6000, 0, 0.8f, 0.75f, 0, 0, 0);
    memset(got, 0, sizeof got);
    int n = play(&v, &s, &f, got, 1234, 1.0);
    voice_pause(&v, 0);
    const double at = voice_position(&v);
    memset(tmp, 0, sizeof tmp);
    assert(play(&v, &s, &f, tmp, 600, 1.0) == 0 && v.state == VOICE_PAUSED);
    for (int k = 0; k < 1200; ++k)
        assert(tmp[k] == 0.0f);
    assert(voice_position(&v) == at);
    voice_resume(&v, 0);
    n += play(&v, &s, &f, got + 2 * n, 6000 - n, 1.0);
    assert(n == nref);
    for (int k = 0; k < 2 * n; ++k)
        assert(got[k] == ref[k]);
}

/* Pause et reprise avec rampe : enveloppe monotone, position continue. */
static void test_pause_ramp_and_release(void)
{
    file_t f = {.frames = 20000, .mode = 1};
    voice_region_t g = {.in = 0, .out = 20000};
    voice_ring_t r;
    voice_stream_t s;
    voice_t v;
    static float mix[2 * 2000];
    voice_ring_init(&r, ring_mem, CAP);
    voice_stream_start(&s, &g, 0);
    voice_init(&v, &r);
    voice_begin(&v, 20000, 0, 1.0f, 1.0f, 0, 0, 0);
    memset(mix, 0, sizeof mix);
    play(&v, &s, &f, mix, 100, 1.0);
    voice_pause(&v, 480);
    memset(mix, 0, sizeof mix);
    int n = play(&v, &s, &f, mix, 2000, 1.0);
    assert(abs(n - 480) <= 1 && v.state == VOICE_PAUSED);
    for (int k = 1; k < n; ++k)
        assert(mix[2 * k] <= mix[2 * (k - 1)] + 1e-7f);
    const double at = voice_position(&v);
    assert(fabs(at - (100 + n)) < 1e-9);
    voice_resume(&v, 480);
    memset(mix, 0, sizeof mix);
    n = play(&v, &s, &f, mix, 1000, 1.0);
    assert(n == 1000);
    for (int k = 1; k < 480; ++k)
        assert(mix[2 * k] >= mix[2 * (k - 1)] - 1e-7f);
    assert(fabsf(mix[2 * 600] * 32768.0f - 1000.0f) < 0.01f);

    voice_release(&v, 240);
    memset(mix, 0, sizeof mix);
    n = play(&v, &s, &f, mix, 1000, 1.0);
    assert(abs(n - 240) <= 1 && v.state == VOICE_FINISHED);
    assert(play(&v, &s, &f, mix, 100, 1.0) == 0);

    /* pause en cours annulée par une reprise */
    voice_ring_init(&r, ring_mem, CAP);
    voice_stream_start(&s, &g, 0);
    voice_begin(&v, 20000, 0, 1.0f, 1.0f, 0, 0, 0);
    voice_pause(&v, 480);
    play(&v, &s, &f, mix, 100, 1.0);
    voice_resume(&v, 100);
    assert(play(&v, &s, &f, mix, 1000, 1.0) == 1000 && v.state == VOICE_PLAYING && v.env == 1.0f);
}

static void test_fades_gain_underrun(void)
{
    file_t f = {.frames = 20000, .mode = 1};
    voice_region_t g = {.in = 0, .out = 4800};
    voice_ring_t r;
    voice_stream_t s;
    voice_t v;
    static float mix[2 * 6000];
    voice_ring_init(&r, ring_mem, CAP);
    voice_stream_start(&s, &g, 0);
    voice_init(&v, &r);
    voice_begin(&v, 4800, 0, 1.0f, 1.0f, 960, 1440, 0);
    memset(mix, 0, sizeof mix);
    const int n = play(&v, &s, &f, mix, 6000, 1.0);
    assert(n == 4800);
    assert(mix[0] == 0.0f);
    for (int k = 1; k < 960; ++k)
        assert(mix[2 * k] > mix[2 * (k - 1)]);
    assert(fabsf(mix[2 * 2000] * 32768.0f - 1000.0f) < 0.01f);
    for (int k = 4800 - 1440 + 1; k < 4800; ++k)
        assert(mix[2 * k] < mix[2 * (k - 1)]);
    assert(mix[2 * 4799] * 32768.0f < 1.0f);

    /* gain par rampe */
    voice_ring_init(&r, ring_mem, CAP);
    voice_stream_start(&s, &g, 0);
    voice_begin(&v, 4800, 0, 1.0f, 1.0f, 0, 0, 0);
    voice_set_gain(&v, 0.5f, 100);
    memset(mix, 0, sizeof mix);
    play(&v, &s, &f, mix, 300, 1.0);
    assert(fabsf(mix[2 * 200] * 32768.0f - 500.0f) < 0.01f && v.gain == 0.5f);

    /* anneau vide sans fin de flux : sous-alimentation comptée, pas d'avance */
    voice_ring_init(&r, ring_mem, CAP);
    voice_begin(&v, 4800, 0, 1.0f, 1.0f, 0, 0, 0);
    assert(voice_render(&v, mix, 240, 1.0) == 0 && v.underruns == 1 && v.pos == 0 && v.state == VOICE_PLAYING);

    /* région invalide : flux terminé d'emblée */
    voice_region_t bad = {.in = 50, .out = 50};
    voice_stream_start(&s, &bad, 0);
    assert(s.done);

    /* fichier plus court que la région : fin signalée comme erreur, pas de blocage */
    file_t short_file = {.frames = 300, .mode = 1};
    voice_region_t g2 = {.in = 0, .out = 1000};
    voice_ring_init(&r, ring_mem, CAP);
    voice_stream_start(&s, &g2, 0);
    voice_begin(&v, 1000, 0, 1.0f, 1.0f, 0, 0, 0);
    assert(play(&v, &s, &short_file, mix, 2000, 1.0) == 300 && s.error && v.state == VOICE_FINISHED);
}

static void test_curves(void)
{
    for (int c = 0; c <= 2; ++c) {
        assert(voice_curve(c, 0.0f) == 0.0f && voice_curve(c, 1.0f) == 1.0f);
        for (int k = 1; k < 100; ++k)
            assert(voice_curve(c, k / 100.0f) > voice_curve(c, (k - 1) / 100.0f));
    }
    assert(fabsf(voice_curve(VOICE_CURVE_POWER, 0.5f) - 0.7071f) < 1e-3f); /* égale puissance */
    assert(fabsf(voice_curve(VOICE_CURVE_S, 0.5f) - 0.5f) < 1e-6f);
}

int main(void)
{
    test_curves();
    test_ring_and_plain_stream();
    test_loop_without_xfade();
    test_loop_seek();
    test_loop_xfade();
    test_speed_and_end();
    test_pause_exact();
    test_pause_ramp_and_release();
    test_fades_gain_underrun();
    printf("Voix : anneau, boucle et fondu enchaîné, vitesse, pause exacte, rampes, fondus, sous-alimentation OK\n");
    return 0;
}
