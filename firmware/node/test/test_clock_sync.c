/* Test hôte du filtre de synchro : cc -I../main test_clock_sync.c ../main/clock_sync.c -lm */
#include "clock_sync.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

static double urand(void) { return (double)rand() / ((double)RAND_MAX + 1.0); }

/* délai Wi-Fi : base + file d'attente exponentielle + pics occasionnels */
static int64_t wifi_delay(void)
{
    double d = 1500.0 - 2500.0 * log(1.0 - urand());
    if (urand() < 0.05)
        d += 20000.0 + 60000.0 * urand();
    return (int64_t)d;
}

typedef struct {
    double max_err, rms_err, max_jump, mean_err;
} stats_t;

/* drift_ppm : dérive maître/local ; retourne erreurs après 30 s de convergence */
static stats_t run(double drift_ppm, unsigned seed, bool raw_min_rtt)
{
    clock_sync_t cs = {0};
    srand(seed);
    const double off0 = 1234567.0;
    stats_t st = {0};
    double prev_err = 0.0, sum2 = 0.0, sum = 0.0;
    int n = 0;
    for (int k = 0; k < 2400; ++k) { /* 10 min à 4 Hz */
        int64_t t1 = 1000000 + (int64_t)k * 250000;
        double true_off_t1 = off0 + drift_ppm * 1e-6 * (double)t1;
        int64_t up = wifi_delay(), down = wifi_delay();
        int64_t t2 = t1 + (int64_t)true_off_t1 + up;
        int64_t t3 = t2 + 80;
        double true_off_t3 = off0 + drift_ppm * 1e-6 * (double)(t3 - (int64_t)true_off_t1);
        int64_t t4 = t3 - (int64_t)true_off_t3 + down;
        clock_sync_add(&cs, t1, t2, t3, t4);
        if (k < 120)
            continue; /* 30 s de convergence */
        double est = raw_min_rtt ? (double)cs.s[0].offset_us : (double)clock_sync_offset_at(&cs, t4);
        if (raw_min_rtt) { /* référence : ancien filtre, RTT minimal brut */
            int b = 0;
            for (int i = 1; i < cs.n; ++i)
                if (cs.s[i].rtt_us < cs.s[b].rtt_us)
                    b = i;
            est = (double)cs.s[b].offset_us;
        }
        double truth = off0 + drift_ppm * 1e-6 * (double)t4;
        double err = est - truth;
        if (fabs(err) > st.max_err)
            st.max_err = fabs(err);
        if (n > 0 && k >= 240 && fabs(err - prev_err) > st.max_jump) /* sauts : après 1 min */
            st.max_jump = fabs(err - prev_err);
        prev_err = err;
        sum2 += err * err;
        sum += err;
        ++n;
    }
    st.rms_err = sqrt(sum2 / n);
    if (!raw_min_rtt)
        printf("  (réinitialisations : %u)\n", cs.resets);
    st.mean_err = sum / n;
    return st;
}

int main(void)
{
    const double drifts[] = {0.0, 40.0, -120.0};
    for (size_t i = 0; i < sizeof drifts / sizeof drifts[0]; ++i) {
        stats_t a = run(drifts[i], 7, true);
        stats_t b = run(drifts[i], 7, false);
        printf("dérive %+6.0f ppm | RTT min brut : max %5.0f us, rms %4.0f us, saut max %4.0f us"
               " | filtre MAPA : max %4.0f us, rms %4.0f us, moy. %+4.0f us, saut max %3.0f us\n",
               drifts[i], a.max_err, a.rms_err, a.max_jump, b.max_err, b.rms_err, b.mean_err, b.max_jump);
        assert(b.max_err < 400.0);  /* < 0,4 ms dans le pire cas sur 10 min */
        assert(b.rms_err < 120.0);
        assert(b.max_jump < 60.0);  /* évolution lisse : pas de saut audible */
        assert(b.max_jump < a.max_jump / 3.0);
    }

    /* drift estimée */
    {
        clock_sync_t cs = {0};
        srand(3);
        for (int k = 0; k < 2400; ++k) {
            int64_t t1 = (int64_t)k * 250000;
            int64_t off = 500000 + (int64_t)(25e-6 * (double)t1);
            int64_t t2 = t1 + off + wifi_delay(), t3 = t2 + 50, t4 = t3 - off + wifi_delay();
            clock_sync_add(&cs, t1, t2, t3, t4);
        }
        printf("dérive vraie 25 ppm, estimée %.1f ppm\n", cs.freq * 1e6);
        assert(fabs(cs.freq * 1e6 - 25.0) < 5.0);
    }

    /* maître redémarré : saut d'offset, réinitialisation puis reverrouillage */
    {
        clock_sync_t cs = {0};
        for (int k = 0; k < 40; ++k)
            clock_sync_add(&cs, k * 250000, k * 250000 + 1000000 + 2000, k * 250000 + 1000000 + 2050,
                           k * 250000 + 4050);
        uint32_t resets = cs.resets;
        int64_t t = 40 * 250000;
        clock_sync_add(&cs, t, t - 5000000 + 2000, t - 5000000 + 2050, t + 4050);
        assert(cs.resets == resets + 1 && !cs.valid);
        for (int k = 41; k < 50; ++k)
            clock_sync_add(&cs, k * 250000, k * 250000 - 5000000 + 2000, k * 250000 - 5000000 + 2050,
                           k * 250000 + 4050);
        assert(cs.valid && llabs(clock_sync_offset_at(&cs, 50 * 250000) + 5000000) < 100);
    }

    /* échange aberrant rejeté */
    {
        clock_sync_t cs = {0};
        assert(!clock_sync_add(&cs, 0, 0, 0, 500000));
    }
    printf("test_clock_sync: OK\n");
    return 0;
}
