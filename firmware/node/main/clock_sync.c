#include "clock_sync.h"

#include <string.h>

#define JUMP_RESET_US 50000   /* saut d'offset => maître redémarré */
#define MAX_RTT_US    200000  /* échange trop lent : ignoré */
#define JUMP_RTT_MARGIN_US 5000 /* un saut n'est cru que sur un RTT proche du minimum */
#define MIN_VALID     4       /* échanges avant de déclarer la synchro valide */
#ifndef GATE_US
#define GATE_US       300     /* tolérance de RTT au-dessus du minimum de la fenêtre… */
#endif
#ifndef GATE_DIV
#define GATE_DIV      6       /* …ou min_rtt / GATE_DIV si c'est plus large */
#endif
#define MIN_SPAN_US   20000000 /* historique minimal pour estimer la dérive */
#ifndef SLEW_US
#define SLEW_US       15.0    /* variation max de l'estimation par échange retenu */
#endif
#define WARMUP_POINTS 16      /* pas de limite de pente avant cet historique */
#define MAX_FREQ      500e-6  /* ±500 ppm */

void clock_sync_reset(clock_sync_t *cs)
{
    uint32_t resets = cs->resets;
    memset(cs, 0, sizeof(*cs));
    cs->resets = resets + 1;
}

int64_t clock_sync_offset_at(const clock_sync_t *cs, int64_t t_local_us)
{
    if (cs->n == 0)
        return 0;
    return (int64_t)(cs->off_ref_us + cs->freq * (double)(t_local_us - cs->t_ref_us));
}

/* Régression linéaire offset = a + b * (t - t_ref) sur l'historique retenu. */
static void fit(const clock_sync_t *cs, int64_t t_ref, double *off_at_ref, double *freq)
{
    double st = 0, so = 0;
    int64_t tmin = INT64_MAX, tmax = INT64_MIN;
    const double o0 = (double)cs->h[0].offset_us; /* centrage numérique */
    for (int i = 0; i < cs->hn; ++i) {
        st += (double)(cs->h[i].t_local_us - t_ref);
        so += (double)cs->h[i].offset_us - o0;
        if (cs->h[i].t_local_us < tmin)
            tmin = cs->h[i].t_local_us;
        if (cs->h[i].t_local_us > tmax)
            tmax = cs->h[i].t_local_us;
    }
    const double mt = st / cs->hn, mo = so / cs->hn;
    double b = 0.0;
    if (tmax - tmin >= MIN_SPAN_US) {
        double sxy = 0, sxx = 0;
        for (int i = 0; i < cs->hn; ++i) {
            const double x = (double)(cs->h[i].t_local_us - t_ref) - mt;
            const double y = (double)cs->h[i].offset_us - o0 - mo;
            sxy += x * y;
            sxx += x * x;
        }
        if (sxx > 0.0)
            b = sxy / sxx;
        if (b > MAX_FREQ)
            b = MAX_FREQ;
        if (b < -MAX_FREQ)
            b = -MAX_FREQ;
    }
    *freq = b;
    *off_at_ref = o0 + mo + b * (0.0 - mt); /* valeur de la droite en t_ref */
}

bool clock_sync_add(clock_sync_t *cs, int64_t t1, int64_t t2, int64_t t3, int64_t t4)
{
    int64_t rtt = (t4 - t1) - (t3 - t2);
    int64_t off = ((t2 - t1) + (t3 - t4)) / 2;
    if (rtt < 0 || rtt > MAX_RTT_US)
        return false;

    if (cs->n > 0) {
        /* saut d'offset : seulement sur un échange peu retardé, sinon un pic de
         * latence Wi-Fi (> 100 ms aller-retour) passerait pour un redémarrage */
        int64_t d = off - clock_sync_offset_at(cs, t4);
        if ((d > JUMP_RESET_US || d < -JUMP_RESET_US) && rtt < (int64_t)cs->rtt_us + JUMP_RTT_MARGIN_US)
            clock_sync_reset(cs);
    }

    const clock_sync_sample_t smp = {.rtt_us = rtt, .offset_us = off, .t_local_us = t4};
    cs->s[cs->head] = smp;
    cs->head = (cs->head + 1) % CLOCK_SYNC_WINDOW;
    if (cs->n < CLOCK_SYNC_WINDOW)
        cs->n++;
    cs->count++;

    /* étage 1 : RTT minimal de la fenêtre = référence de qualité */
    int best = 0;
    for (int i = 1; i < cs->n; ++i)
        if (cs->s[i].rtt_us < cs->s[best].rtt_us)
            best = i;
    const int64_t min_rtt = cs->s[best].rtt_us;
    cs->rtt_us = (int32_t)min_rtt;

    if (cs->hn == 0) {
        /* acquisition : meilleur échantillon de la fenêtre, en attendant l'historique */
        cs->off_ref_us = (double)cs->s[best].offset_us;
        cs->t_ref_us = cs->s[best].t_local_us;
        cs->freq = 0.0;
        if (cs->n < MIN_VALID)
            return true;
        /* amorce l'historique avec le meilleur échantillon */
        cs->h[0] = cs->s[best];
        cs->hn = 1;
        cs->hhead = 1;
        cs->valid = true;
        cs->locked = true;
        return true;
    }

    /* étage 2 : échange peu retardé => historique + régression */
    int64_t gate = min_rtt / GATE_DIV;
    if (gate < GATE_US)
        gate = GATE_US;
    if (rtt > min_rtt + gate)
        return true;
    cs->h[cs->hhead] = smp;
    cs->hhead = (cs->hhead + 1) % CLOCK_SYNC_HISTORY;
    if (cs->hn < CLOCK_SYNC_HISTORY)
        cs->hn++;

    double target, freq;
    fit(cs, t4, &target, &freq);
    if (cs->hn >= WARMUP_POINTS) {
        /* limite de pente : l'estimation rejoint la droite sans saut */
        const double cur = cs->off_ref_us + cs->freq * (double)(t4 - cs->t_ref_us);
        double step = target - cur;
        if (step > SLEW_US)
            step = SLEW_US;
        if (step < -SLEW_US)
            step = -SLEW_US;
        target = cur + step;
    }
    cs->off_ref_us = target;
    cs->freq = freq;
    cs->t_ref_us = t4;
    return true;
}

/* ------------------------------------------------------------------------ */
#ifdef ESP_PLATFORM
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"

static clock_sync_t s_cs;
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;

void clock_sync_global_reset(void)
{
    portENTER_CRITICAL(&s_mux);
    clock_sync_reset(&s_cs);
    portEXIT_CRITICAL(&s_mux);
}

void clock_sync_global_add(int64_t t1, int64_t t2, int64_t t3, int64_t t4)
{
    portENTER_CRITICAL(&s_mux);
    clock_sync_add(&s_cs, t1, t2, t3, t4);
    portEXIT_CRITICAL(&s_mux);
}

bool clock_sync_global_valid(void)
{
    portENTER_CRITICAL(&s_mux);
    bool v = s_cs.valid;
    portEXIT_CRITICAL(&s_mux);
    return v;
}

int64_t clock_sync_global_offset_us(void)
{
    const int64_t now = esp_timer_get_time();
    portENTER_CRITICAL(&s_mux);
    int64_t o = clock_sync_offset_at(&s_cs, now);
    portEXIT_CRITICAL(&s_mux);
    return o;
}

int32_t clock_sync_global_rtt_us(void)
{
    portENTER_CRITICAL(&s_mux);
    int32_t r = s_cs.rtt_us;
    portEXIT_CRITICAL(&s_mux);
    return r;
}

float clock_sync_global_drift_ppm(void)
{
    portENTER_CRITICAL(&s_mux);
    float f = (float)(s_cs.freq * 1e6);
    portEXIT_CRITICAL(&s_mux);
    return f;
}

int64_t clock_master_now_us(void)
{
    return esp_timer_get_time() + clock_sync_global_offset_us();
}
#endif
