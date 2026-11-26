#include "voice.h"

#include <math.h>
#include <string.h>

#define CHUNK 128 /* trames par lecture du producteur (2 × 512 o sur la pile) */

/* ---- Anneau ------------------------------------------------------------- */
void voice_ring_init(voice_ring_t *r, int16_t *buf, uint32_t cap_frames)
{
    r->buf = buf;
    r->cap = cap_frames;
    voice_ring_reset(r);
}

void voice_ring_reset(voice_ring_t *r)
{
    r->wr = r->rd = 0;
    r->eof = false;
}

uint32_t voice_ring_used(const voice_ring_t *r) { return r->wr - r->rd; }

uint32_t voice_ring_space(const voice_ring_t *r) { return r->cap - (r->wr - r->rd); }

static void ring_write(voice_ring_t *r, const int16_t *src, uint32_t n)
{
    const uint32_t idx = r->wr % r->cap;
    const uint32_t first = n < r->cap - idx ? n : r->cap - idx;
    memcpy(r->buf + 2 * idx, src, (size_t)first * 2 * sizeof(int16_t));
    if (n > first)
        memcpy(r->buf, src + 2 * first, (size_t)(n - first) * 2 * sizeof(int16_t));
    __sync_synchronize(); /* données visibles avant le compteur */
    r->wr += n;
}

static inline const int16_t *ring_frame(const voice_ring_t *r, uint32_t k)
{
    return r->buf + 2 * ((r->rd + k) % r->cap);
}

/* ---- Région ------------------------------------------------------------- */
bool voice_region_normalize(voice_region_t *g)
{
    if (g->out <= g->in)
        return false;
    if (g->loop) {
        if (g->loop_out == 0) {
            g->loop_in = g->in;
            g->loop_out = g->out;
        }
        if (g->loop_out > g->out)
            g->loop_out = g->out;
        if (g->loop_out <= g->loop_in || g->loop_out <= g->in)
            g->loop = false; /* boucle impossible : lecture simple */
    }
    if (!g->loop) {
        g->loop_in = g->loop_out = 0;
        g->xfade = 0;
    } else {
        /* matière disponible avant loop_in, et pas plus d'une période */
        if (g->xfade > g->loop_in)
            g->xfade = g->loop_in;
        if (g->xfade > g->loop_out - g->loop_in)
            g->xfade = g->loop_out - g->loop_in;
    }
    return true;
}

uint64_t voice_region_length(const voice_region_t *g)
{
    return g->loop ? UINT64_MAX : (uint64_t)(g->out - g->in);
}

/* ---- Producteur --------------------------------------------------------- */
void voice_stream_start(voice_stream_t *s, const voice_region_t *reg, uint64_t offset)
{
    memset(s, 0, sizeof *s);
    s->reg = *reg;
    if (!voice_region_normalize(&s->reg)) {
        s->done = true;
        return;
    }
    const voice_region_t *g = &s->reg;
    s->end = g->loop ? g->loop_out : g->out;
    s->xf = g->xfade;
    if (!g->loop) {
        s->cursor = offset >= (uint64_t)(g->out - g->in) ? g->out : g->in + (uint32_t)offset;
        s->done = s->cursor >= g->out;
        return;
    }
    const uint64_t first = g->loop_out - g->in, period = g->loop_out - g->loop_in;
    s->cursor = offset < first ? g->in + (uint32_t)offset : g->loop_in + (uint32_t)((offset - first) % period);
}

int voice_stream_fill(voice_stream_t *s, voice_ring_t *r, voice_read_fn read, void *ctx, int max_frames)
{
    int16_t a[2 * CHUNK], b[2 * CHUNK];
    int written = 0;
    while (written < max_frames && !s->done) {
        uint32_t n = voice_ring_space(r);
        if (n == 0)
            break;
        if (n > CHUNK)
            n = CHUNK;
        if (n > (uint32_t)(max_frames - written))
            n = (uint32_t)(max_frames - written);

        if (!s->reg.loop) {
            if (n > s->reg.out - s->cursor)
                n = s->reg.out - s->cursor;
            const int got = read(ctx, s->cursor, (int)n, a);
            if (got > 0) {
                ring_write(r, a, (uint32_t)got);
                s->cursor += (uint32_t)got;
                written += got;
            }
            if (got < (int)n) {
                s->error = true; /* fichier plus court que la région */
                s->done = true;
            } else if (s->cursor >= s->reg.out) {
                s->done = true;
            }
            continue;
        }

        const uint32_t xs = s->end - s->xf; /* début du fondu enchaîné */
        if (s->cursor < xs) {
            if (n > xs - s->cursor)
                n = xs - s->cursor;
            if (read(ctx, s->cursor, (int)n, a) != (int)n) {
                s->error = s->done = true;
                break;
            }
        } else {
            const uint32_t j = s->cursor - xs;
            if (n > s->end - s->cursor)
                n = s->end - s->cursor;
            if (read(ctx, s->cursor, (int)n, a) != (int)n ||
                read(ctx, s->reg.loop_in - s->xf + j, (int)n, b) != (int)n) {
                s->error = s->done = true;
                break;
            }
            for (uint32_t k = 0; k < n; ++k) {
                const float w = ((float)(j + k) + 0.5f) / (float)s->xf; /* poids de la reprise */
                for (uint32_t c = 0; c < 2; ++c) {
                    const float v = (float)a[2 * k + c] * (1.0f - w) + (float)b[2 * k + c] * w;
                    a[2 * k + c] = (int16_t)(v < 0 ? v - 0.5f : v + 0.5f);
                }
            }
        }
        ring_write(r, a, n);
        s->cursor += n;
        written += (int)n;
        if (s->cursor >= s->end)
            s->cursor = s->reg.loop_in;
    }
    if (s->done)
        r->eof = true;
    return written;
}

/* ---- Consommateur ------------------------------------------------------- */
float voice_curve(int curve, float x)
{
    if (x <= 0.0f)
        return 0.0f;
    if (x >= 1.0f)
        return 1.0f;
    switch (curve) {
    case VOICE_CURVE_POWER: return sinf(x * 1.57079632679f);
    case VOICE_CURVE_S: return 0.5f - 0.5f * cosf(x * 3.14159265359f);
    default: return x;
    }
}

void voice_init(voice_t *v, voice_ring_t *ring)
{
    memset(v, 0, sizeof *v);
    v->ring = ring;
    v->state = VOICE_IDLE;
    v->speed = 1.0f;
}

void voice_begin(voice_t *v, uint64_t total, uint64_t pos, float gain, float speed,
                 uint32_t fade_in, uint32_t fade_out, uint32_t declick)
{
    voice_ring_t *ring = v->ring;
    voice_init(v, ring);
    v->state = VOICE_PLAYING;
    v->total = total;
    v->pos = pos;
    v->gain = v->gain_target = gain;
    voice_set_speed(v, speed);
    v->fade_in = fade_in;
    v->fade_out = fade_out;
    v->env = declick ? 0.0f : 1.0f;
    v->env_step = declick ? 1.0f / (float)declick : 0.0f;
}

void voice_pause(voice_t *v, uint32_t ramp)
{
    if (v->state != VOICE_PLAYING || v->releasing)
        return;
    if (ramp == 0 || v->env <= 0.0f) {
        v->env = 0.0f;
        v->env_step = 0.0f;
        v->pausing = false;
        v->state = VOICE_PAUSED;
        return;
    }
    v->pausing = true;
    v->env_step = -v->env / (float)ramp;
}

void voice_resume(voice_t *v, uint32_t ramp)
{
    if (v->state == VOICE_PAUSED) {
        v->state = VOICE_PLAYING;
        v->env = 0.0f;
    } else if (!(v->state == VOICE_PLAYING && v->pausing)) {
        return;
    }
    v->pausing = false;
    if (ramp == 0) {
        v->env = 1.0f;
        v->env_step = 0.0f;
    } else {
        v->env_step = (1.0f - v->env) / (float)ramp;
    }
}

void voice_release(voice_t *v, uint32_t ramp)
{
    if (v->state == VOICE_PAUSED || (v->state == VOICE_PLAYING && (ramp == 0 || v->env <= 0.0f))) {
        v->state = VOICE_FINISHED;
        return;
    }
    if (v->state != VOICE_PLAYING)
        return;
    v->pausing = false;
    v->releasing = true;
    v->env_step = -v->env / (float)ramp;
}

void voice_set_gain(voice_t *v, float gain, uint32_t ramp)
{
    v->gain_target = gain;
    if (ramp == 0) {
        v->gain = gain;
        v->gain_step = 0.0f;
    } else {
        v->gain_step = (gain - v->gain) / (float)ramp;
    }
}

void voice_set_speed(voice_t *v, float speed)
{
    v->speed = speed < 0.25f ? 0.25f : speed > 2.0f ? 2.0f : speed;
}

double voice_position(const voice_t *v) { return (double)v->pos + v->frac; }

uint32_t voice_skip(voice_t *v, uint32_t frames)
{
    const uint32_t avail = voice_ring_used(v->ring);
    const uint32_t k = frames < avail ? frames : avail;
    __sync_synchronize();
    v->ring->rd += k;
    v->pos += k;
    return k;
}

int voice_render(voice_t *v, float *mix, int n, double sync_ratio)
{
    if (v->state != VOICE_PLAYING)
        return 0;
    const double step = (double)v->speed * sync_ratio;
    voice_ring_t *r = v->ring;
    int i = 0;
    for (; i < n; ++i) {
        if (v->total != UINT64_MAX && (double)v->pos + v->frac >= (double)v->total) {
            v->state = VOICE_FINISHED;
            break;
        }
        const uint32_t avail = voice_ring_used(r);
        const bool eof = r->eof;
        if (avail == 0 || (avail < 2 && !eof)) {
            if (eof)
                v->state = VOICE_FINISHED;
            else
                v->underruns++;
            break;
        }
        const int16_t *s0 = ring_frame(r, 0);
        const int16_t *s1 = avail > 1 ? ring_frame(r, 1) : s0;
        const float f = (float)v->frac;
        float l = ((float)s0[0] + ((float)s1[0] - (float)s0[0]) * f) * (1.0f / 32768.0f);
        float rr = ((float)s0[1] + ((float)s1[1] - (float)s0[1]) * f) * (1.0f / 32768.0f);

        float g = v->gain * v->env;
        if (v->fade_in && v->rendered < v->fade_in)
            g *= voice_curve(v->curve_in, (float)v->rendered / (float)v->fade_in);
        if (v->fade_out && v->total != UINT64_MAX) {
            const double remaining = ((double)(v->total - v->pos) - v->frac) / step;
            if (remaining < (double)v->fade_out)
                g *= voice_curve(v->curve_out, remaining > 0 ? (float)(remaining / (double)v->fade_out) : 0.0f);
        }
        mix[2 * i] += l * g;
        mix[2 * i + 1] += rr * g;
        v->rendered++;

        v->frac += step;
        uint32_t k = (uint32_t)v->frac;
        if (k > avail)
            k = avail;
        v->frac -= k;
        __sync_synchronize();
        r->rd += k;
        v->pos += k;

        if (v->gain_step != 0.0f) {
            v->gain += v->gain_step;
            if ((v->gain_step > 0 && v->gain >= v->gain_target) || (v->gain_step < 0 && v->gain <= v->gain_target)) {
                v->gain = v->gain_target;
                v->gain_step = 0.0f;
            }
        }
        if (v->env_step != 0.0f) {
            v->env += v->env_step;
            if (v->env_step > 0 && v->env >= 1.0f) {
                v->env = 1.0f;
                v->env_step = 0.0f;
            } else if (v->env_step < 0 && v->env <= 0.0f) {
                v->env = 0.0f;
                v->env_step = 0.0f;
                if (v->releasing) {
                    v->releasing = false;
                    v->state = VOICE_FINISHED;
                } else {
                    v->pausing = false;
                    v->state = VOICE_PAUSED;
                }
                ++i;
                break;
            }
        }
    }
    return i;
}
