#include "stream_rx.h"

#include <math.h>
#include <string.h>

static inline uint8_t tag_of(const stream_rx_t *s, int64_t i) { return (uint8_t)(((uint64_t)i / s->cap) % 127u + 1u); }

static inline bool valid(const stream_rx_t *s, int64_t i)
{
    return i >= 0 && __atomic_load_n(&s->lap[i & (s->cap - 1)], __ATOMIC_ACQUIRE) == tag_of(s, i);
}

void stream_rx_init(stream_rx_t *s, int16_t *ring, uint8_t *lap, uint32_t cap_pow2)
{
    memset(s, 0, sizeof *s);
    s->ring = ring;
    s->lap = lap;
    s->cap = cap_pow2;
    memset(lap, 0, cap_pow2);
}

int64_t stream_rx_index(int64_t t_master_us)
{
    /* t × 48 000 / 10⁶ = t × 6 / 125, arrondi vers le bas (t peut être négatif dans les tests) */
    const int64_t q = t_master_us * 6;
    return q >= 0 ? q / 125 : -((-q + 124) / 125);
}

void stream_rx_write(stream_rx_t *s, uint32_t seq, int64_t abs, const int16_t *pcm, int n)
{
    if (n <= 0 || abs < 0)
        return;
    /* pertes = attendus (de la première à la plus grande séquence) - reçus ; supporte le désordre */
    if (!s->have_seq || seq + 1000 < s->first_seq || seq > s->last_seq + 1000) { /* émetteur relancé */
        s->first_seq = s->last_seq = seq;
        s->lost_base = s->lost;
        s->in_window = 0;
        s->have_seq = true;
    }
    if (seq > s->last_seq) s->last_seq = seq;
    if (seq < s->first_seq) s->first_seq = seq;
    s->in_window++;
    s->packets++;
    {
        const uint32_t expected = s->last_seq - s->first_seq + 1;
        s->lost = s->lost_base + (expected > s->in_window ? expected - s->in_window : 0);
    }
    const int64_t read_at = __atomic_load_n(&s->read_idx, __ATOMIC_ACQUIRE); /* 0 = lecteur non calé */
    if (read_at && abs + n <= read_at) {
        s->late++;
        return;
    }
    if (read_at && abs + n > read_at + (int64_t)s->cap - 2 * STREAM_RX_FADE) {
        s->late++; /* trop en avance : écraserait des cases à lire */
        return;
    }
    const uint32_t mask = s->cap - 1;
    for (int k = 0; k < n; ++k) {
        const int64_t i = abs + k;
        __atomic_store_n(&s->lap[i & mask], (uint8_t)0, __ATOMIC_RELAXED);
        s->ring[i & mask] = pcm[k];
        __atomic_store_n(&s->lap[i & mask], tag_of(s, i), __ATOMIC_RELEASE);
    }
    if (abs + n > s->newest)
        __atomic_store_n(&s->newest, abs + n, __ATOMIC_RELEASE);
}

bool stream_rx_mix(stream_rx_t *s, int64_t target, float *out, int n, float gain)
{
    const int64_t newest = __atomic_load_n(&s->newest, __ATOMIC_ACQUIRE);
    if (newest == 0 || target - newest > STREAM_RX_IDLE) {
        s->locked = false;
        s->env = 0.0f;
        __atomic_store_n(&s->read_idx, (int64_t)0, __ATOMIC_RELEASE);
        return false;
    }
    if (!s->locked || fabs((double)target - s->pos) > STREAM_RX_RESYNC) {
        if (s->locked)
            s->resyncs++;
        s->pos = (double)target;
        s->locked = true;
        s->env = 0.0f;
    }
    double err = ((double)target - s->pos) / 48000.0;
    if (err > 0.001) err = 0.001;
    if (err < -0.001) err = -0.001;
    const double rate = 1.0 + err;
    const float step = 1.0f / (float)STREAM_RX_FADE;
    const uint32_t mask = s->cap - 1;
    static const float scale = 1.0f / 32768.0f;
    for (int k = 0; k < n; ++k) {
        const int64_t i0 = (int64_t)floor(s->pos);
        float v;
        if (valid(s, i0) && valid(s, i0 + 1)) {
            const float f = (float)(s->pos - (double)i0);
            const float a = s->ring[i0 & mask], b = s->ring[(i0 + 1) & mask];
            v = (a + (b - a) * f) * scale;
            s->env += step;
            if (s->env > 1.0f) s->env = 1.0f;
            s->hold = v;
        } else {
            s->concealed++;
            v = s->hold;
            s->env -= step;
            if (s->env < 0.0f) s->env = 0.0f;
        }
        out[k] += v * s->env * gain;
        s->pos += rate;
    }
    __atomic_store_n(&s->read_idx, (int64_t)floor(s->pos), __ATOMIC_RELEASE);
    return true;
}
