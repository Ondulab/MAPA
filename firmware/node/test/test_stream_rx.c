/* Tests hôte du flux diffusé (plan 0.3, lot 5, voie C) : codec IMA-ADPCM,
 * paquets, tampon de gigue indexé par le temps maître. */
#include "mapa_stream.h"
#include "stream_rx.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define N MAPA_STREAM_FRAMES
#define CAP 16384

static int16_t ring[CAP];
static uint8_t lap[CAP];

static int16_t sine(int64_t k, double hz, double amp) { return (int16_t)lrint(amp * sin(2.0 * M_PI * hz * (double)k / 48000.0)); }

static void test_adpcm(void)
{
    enum { LEN = 48000 };
    static int16_t src[LEN], dec[LEN];
    static uint8_t code[LEN / 2];
    for (int k = 0; k < LEN; ++k) src[k] = sine(k, 1000.0, 16000.0);
    mapa_adpcm_state_t e = {0, 0}, d = {0, 0};
    mapa_adpcm_encode(&e, src, LEN, code);
    mapa_adpcm_decode(&d, code, LEN, dec);
    assert(e.predictor == d.predictor && e.index == d.index);
    double sig = 0, err = 0;
    for (int k = 4800; k < LEN; ++k) { /* après la convergence du pas */
        sig += (double)src[k] * src[k];
        err += ((double)src[k] - dec[k]) * ((double)src[k] - dec[k]);
    }
    const double snr = 10.0 * log10(sig / err);
    printf("  ADPCM : RSB %.1f dB sur un sinus 1 kHz\n", snr);
    assert(snr > 25.0);
    /* extrêmes : pas de débordement */
    for (int k = 0; k < LEN; ++k) src[k] = (k / 7) & 1 ? 32767 : -32768;
    e = (mapa_adpcm_state_t){0, 0};
    d = e;
    mapa_adpcm_encode(&e, src, LEN, code);
    mapa_adpcm_decode(&d, code, LEN, dec);
    assert(e.index <= 88 && d.index <= 88);
}

static void test_packets(void)
{
    int16_t pcm[N], out[N];
    uint8_t buf[MAPA_STREAM_MAX_PACKET];
    for (int k = 0; k < N; ++k) pcm[k] = sine(k, 440.0, 8000.0);
    mapa_adpcm_state_t st = {0, 0};
    mapa_stream_header_t h;
    /* PCM16 : exact */
    size_t len = mapa_stream_build(buf, sizeof buf, 7, 123456789, MAPA_FMT_PCM16, pcm, N, &st);
    assert(len == sizeof(mapa_stream_header_t) + 2 * N);
    assert(mapa_stream_parse(buf, len, &h, out, N) == N);
    assert(h.seq == 7 && h.t_master_first == 123456789 && h.format == MAPA_FMT_PCM16);
    assert(memcmp(pcm, out, sizeof pcm) == 0);
    /* ADPCM : 4:1, chaque paquet se décode seul */
    int16_t seq_dec[3 * N], alone[N];
    uint8_t pk[3][MAPA_STREAM_MAX_PACKET];
    size_t pl[3];
    st = (mapa_adpcm_state_t){0, 0};
    static int16_t three[3 * N];
    for (int k = 0; k < 3 * N; ++k) three[k] = sine(k, 440.0, 8000.0);
    for (int p = 0; p < 3; ++p) {
        pl[p] = mapa_stream_build(pk[p], sizeof pk[p], (uint32_t)p, p * 10000, MAPA_FMT_IMAADPCM, three + p * N, N, &st);
        assert(pl[p] == sizeof(mapa_stream_header_t) + 4 + N / 2);
        assert(mapa_stream_parse(pk[p], pl[p], &h, seq_dec + p * N, N) == N);
    }
    assert(mapa_stream_parse(pk[2], pl[2], &h, alone, N) == N); /* sans les paquets 0 et 1 */
    assert(memcmp(alone, seq_dec + 2 * N, sizeof alone) == 0);
    /* paquets invalides */
    assert(mapa_stream_parse(pk[0], pl[0] - 1, &h, out, N) == -1);        /* tronqué */
    assert(mapa_stream_parse(pk[0], 10, &h, out, N) == -1);
    assert(mapa_stream_parse(pk[0], pl[0], &h, out, N / 2) == -1);        /* plus grand que la place */
    uint8_t bad[MAPA_STREAM_MAX_PACKET];
    memcpy(bad, pk[0], pl[0]);
    bad[0] ^= 1;
    assert(mapa_stream_parse(bad, pl[0], &h, out, N) == -1);              /* magie */
    memcpy(bad, pk[0], pl[0]);
    ((mapa_stream_header_t *)bad)->format = MAPA_FMT_OPUS;
    assert(mapa_stream_parse(bad, pl[0], &h, out, N) == -1);              /* format non pris en charge */
    assert(mapa_stream_build(buf, 20, 0, 0, MAPA_FMT_PCM16, pcm, N, &st) == 0);
    assert(mapa_stream_build(buf, sizeof buf, 0, 0, MAPA_FMT_PCM16, pcm, 3, &st) == 0); /* impair */
}

/* Émetteur simulé : paquet p couvre les indices base + p*N ... */
static void send(stream_rx_t *s, int64_t base, int p, double hz)
{
    int16_t pcm[N];
    for (int k = 0; k < N; ++k) pcm[k] = sine(base + (int64_t)p * N + k, hz, 10000.0);
    stream_rx_write(s, (uint32_t)p, base + (int64_t)p * N, pcm, N);
}

static void test_jitter_in_order_and_shuffled(void)
{
    stream_rx_t s;
    stream_rx_init(&s, ring, lap, CAP);
    assert(stream_rx_index(1000000) == 48000 && stream_rx_index(125) == 6 && stream_rx_index(-1) == -1);
    const int64_t base = 480000; /* t = 10 s */
    /* arrivée désordonnée : 1 0 3 2 5 4 ... */
    for (int p = 0; p < 30; p += 2) { /* 14 400 échantillons < anneau */
        send(&s, base, p + 1, 440.0);
        send(&s, base, p, 440.0);
    }
    assert(s.packets == 30 && s.lost == 0);
    float out[240];
    double maxerr = 0;
    int64_t t = base;
    for (int b = 0; b < 55; ++b, t += 240) {
        memset(out, 0, sizeof out);
        assert(stream_rx_mix(&s, t, out, 240, 1.0f));
        for (int k = 0; k < 240; ++k) {
            const double want = sine(t + k, 440.0, 10000.0) / 32768.0;
            if (t + k - base >= STREAM_RX_FADE) /* après le fondu d'entrée */
                maxerr = fmax(maxerr, fabs(out[k] - want));
        }
    }
    printf("  gigue : écart max %.2e après le fondu d'entrée\n", maxerr);
    assert(maxerr < 1e-4);
    assert(s.concealed == 0 && s.resyncs == 0);
}

static void test_loss_and_late(void)
{
    stream_rx_t s;
    stream_rx_init(&s, ring, lap, CAP);
    const int64_t base = 96000;
    for (int p = 0; p < 30; ++p)
        if (p != 10) send(&s, base, p, 300.0);
    assert(s.lost == 1);
    float out[30 * N];
    memset(out, 0, sizeof out);
    for (int b = 0; b < 30 * N / 240; ++b)
        stream_rx_mix(&s, base + b * 240, out + b * 240, 240, 1.0f);
    assert(s.concealed >= N - 1 && s.concealed <= N + 2);
    /* masquage : pas de saut > celui d'un sinus de 300 Hz + marge (pas de clic) */
    const double slope = 2.0 * M_PI * 300.0 / 48000.0 * 10000.0 / 32768.0;
    double maxjump = 0;
    for (int k = 1; k < 30 * N; ++k) maxjump = fmax(maxjump, fabs(out[k] - out[k - 1]));
    printf("  perte : %u échantillons masqués, saut max %.4f (pente du sinus %.4f)\n", s.concealed, maxjump, slope);
    assert(maxjump < slope * 1.5 + 1.0 / STREAM_RX_FADE * 0.31);
    /* silence au milieu du trou */
    assert(fabsf(out[10 * N + N / 2]) < 1e-6f);
    /* le son revient après le trou */
    assert(fabsf(out[12 * N + 100]) > 0.0f || fabsf(out[12 * N + 101]) > 0.0f);
    /* paquet en retard (déjà lu) : écarté */
    const uint32_t late0 = s.late;
    send(&s, base, 10, 300.0);
    assert(s.late == late0 + 1);
}

static void test_drift_idle_resync(void)
{
    stream_rx_t s;
    stream_rx_init(&s, ring, lap, CAP);
    const int64_t base = 48000;
    /* le maître avance 200 ppm plus vite que la sortie : le curseur suit sans recalage ;
     * l'émetteur garde 150 ms d'avance (latence du flux) */
    float out[240];
    double t = (double)base;
    int sent = 0;
    for (int b = 0; b < 700; ++b) {
        while (base + (int64_t)sent * N < (int64_t)t + 7200) send(&s, base, sent++, 200.0);
        memset(out, 0, sizeof out);
        stream_rx_mix(&s, (int64_t)t, out, 240, 1.0f);
        t += 240.0 * 1.0002;
    }
    printf("  dérive 200 ppm : curseur %.1f, cible %.1f, recalages %u, masqués %u\n", s.pos, t, s.resyncs, s.concealed);
    assert(s.resyncs == 0 && s.concealed == 0);
    assert(fabs(s.pos - t) < 48.0 * 3);
    /* saut de l'horloge maître (> 20 ms) : recalage, fondu */
    stream_rx_mix(&s, (int64_t)t + 4800, out, 240, 1.0f);
    assert(s.resyncs == 1);
    /* plus de données pendant 200 ms : inactif */
    assert(!stream_rx_mix(&s, base + (int64_t)sent * N + STREAM_RX_IDLE + 1, out, 240, 1.0f));
    assert(!s.locked);
}

int main(void)
{
    test_adpcm();
    test_packets();
    test_jitter_in_order_and_shuffled();
    test_loss_and_late();
    test_drift_idle_resync();
    puts("flux diffusé : OK");
    return 0;
}
