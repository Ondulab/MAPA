#include "playback.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

/* Asservissement (mêmes constantes que le moteur 0.2.x) */
#define RATE_KP 4e-6
#define RATE_KI 1e-9
#define RATE_MAX 500e-6
#define ERR_SMOOTH 0.1

static void lk(pb_t *pb)
{
    if (pb->lock.lock)
        pb->lock.lock(pb->lock.ctx);
}
static void ulk(pb_t *pb)
{
    if (pb->lock.unlock)
        pb->lock.unlock(pb->lock.ctx);
}

static double us_to_frames(int64_t us) { return (double)us * (double)PB_RATE / 1e6; }
static int64_t frames_to_us(double f) { return (int64_t)llround(f * 1e6 / (double)PB_RATE); }
static uint32_t ms_to_frames(uint32_t ms) { return ms * (PB_RATE / 1000); }

static void copy_name(char *dst, const char *src)
{
    size_t n = src ? strnlen(src, PB_NAME - 1) : 0;
    if (n)
        memmove(dst, src, n);
    dst[n] = 0;
}

double pb_clip_duration(const pb_clip_t *c)
{
    if (c->loop || c->len == 0)
        return INFINITY;
    return (double)c->len / (c->speed > 0.0f ? (double)c->speed : 1.0);
}

void pb_init(pb_t *pb, int16_t *rings[PB_VOICES], uint32_t ring_frames, pb_score_t *score_a, pb_score_t *score_b,
             uint8_t *clip_done, const pb_lock_t *lock)
{
    memset(pb, 0, sizeof *pb);
    if (lock)
        pb->lock = *lock;
    for (int i = 0; i < PB_VOICES; ++i) {
        voice_ring_init(&pb->voices[i].ring, rings[i], ring_frames);
        voice_init(&pb->voices[i].v, &pb->voices[i].ring);
    }
    for (int p = 0; p < PB_PLAYERS; ++p)
        pb->player_voice[p] = -1;
    pb->score_buf[0] = score_a;
    pb->score_buf[1] = score_b;
    pb->v1_score.clips = &pb->v1_clip;
    pb->v1_score.cap = 1;
    pb->clip_done = clip_done;
    pb->clip_done_cap = score_a ? score_a->cap : 1;
    if (pb->clip_done_cap < 1)
        pb->clip_done_cap = 1;
    pb->ratio = 1.0;
    pb->hold = -1;
    for (int k = 0; k < PB_MATRIX; ++k)
        pb->matrix[k] = 1.0f;
}

/* ======================================================================== */
/* Voix                                                                     */
/* ======================================================================== */
static void pv_request(pb_voice_t *pv, const char *file, const voice_region_t *reg, uint64_t offset)
{
    copy_name(pv->req_file, file);
    pv->req_region = *reg;
    pv->req_offset = offset;
    voice_init(&pv->v, &pv->ring);
    pv->phase = PV_LOADING;
    pv->paused_by_transport = false;
    __atomic_store_n(&pv->req_gen, pv->req_gen + 1, __ATOMIC_RELEASE);
}

static void pv_free(pb_t *pb, int i)
{
    pb_voice_t *pv = &pb->voices[i];
    if (pv->owner == PV_OWN_PLAYER && pb->player_voice[pv->owner_id] == i) {
        pb->player_voice[pv->owner_id] = -1;
        pb->player_paused[pv->owner_id] = false;
    }
    pv->req_file[0] = 0;
    voice_init(&pv->v, &pv->ring);
    pv->phase = PV_FREE;
    pv->owner = PV_OWN_NONE;
    pv->paused_by_transport = false;
    __atomic_store_n(&pv->req_gen, pv->req_gen + 1, __ATOMIC_RELEASE);
}

/* Relâche une voix : elle quitte son propriétaire et s'éteint (ou se libère). */
static void pv_release(pb_t *pb, int i, uint32_t ramp)
{
    pb_voice_t *pv = &pb->voices[i];
    if (pv->phase == PV_FREE)
        return;
    if (pv->phase != PV_ACTIVE) {
        pv_free(pb, i);
        return;
    }
    if (pv->owner == PV_OWN_PLAYER && pb->player_voice[pv->owner_id] == i) {
        pb->player_voice[pv->owner_id] = -1;
        pb->player_paused[pv->owner_id] = false;
    }
    pv->owner = PV_OWN_NONE;
    pv->paused_by_transport = false;
    voice_release(&pv->v, ramp);
    if (pv->v.state == VOICE_FINISHED)
        pv_free(pb, i);
}

static int free_voice(const pb_t *pb)
{
    for (int i = 0; i < PB_VOICES; ++i)
        if (pb->voices[i].phase == PV_FREE)
            return i;
    return -1;
}

static int count_free(const pb_t *pb)
{
    int n = 0;
    for (int i = 0; i < PB_VOICES; ++i)
        n += pb->voices[i].phase == PV_FREE;
    return n;
}

static int count_clip_voices(const pb_t *pb)
{
    int n = 0;
    for (int i = 0; i < PB_VOICES; ++i)
        n += pb->voices[i].owner == PV_OWN_CLIP;
    return n;
}

static int voice_of_clip(const pb_t *pb, uint32_t id)
{
    for (int i = 0; i < PB_VOICES; ++i)
        if (pb->voices[i].owner == PV_OWN_CLIP && pb->voices[i].owner_id == id)
            return i;
    return -1;
}

/* Voix libre pour un lecteur, sans entamer la réserve de la partition. */
static int player_voice_slot(const pb_t *pb)
{
    const int reserved = pb->score ? pb->score->voices_reserved : 0;
    int still_reserved = reserved - count_clip_voices(pb);
    if (still_reserved < 0)
        still_reserved = 0;
    if (count_free(pb) - still_reserved <= 0)
        return -1;
    return free_voice(pb);
}

static void voice_go(pb_t *pb, pb_voice_t *pv, uint32_t skip)
{
    const float rate_ratio = pv->ready_rate ? (float)pv->ready_rate / (float)PB_RATE : 1.0f;
    const uint32_t declick = (pv->req_offset > 0 || skip > 0) ? PB_DECLICK : 0;
    const float m = pv->owner == PV_OWN_CLIP && pv->matrix >= 0 && pv->matrix < PB_MATRIX ? pb->matrix[pv->matrix] : 1.0f;
    voice_begin(&pv->v, pv->ready_total, pv->req_offset, pv->gain * m, pv->speed * rate_ratio, pv->fade_in, pv->fade_out,
                declick);
    /* fondu d'entrée : reprend la courbe là où le départ décalé la place */
    pv->v.curve_in = pv->curve_in;
    pv->v.curve_out = pv->curve_out;
    if (pv->req_offset > 0 && pv->speed > 0.0f)
        pv->v.rendered = (uint64_t)((double)pv->req_offset / (double)pv->speed);
    if (skip)
        voice_skip(&pv->v, skip);
    pv->phase = PV_ACTIVE;
}

/* ======================================================================== */
/* Partition                                                                */
/* ======================================================================== */
static void clear_done(pb_t *pb)
{
    if (pb->clip_done)
        memset(pb->clip_done, 0, (size_t)pb->clip_done_cap);
}

static int clip_index(const pb_t *pb, uint32_t id)
{
    if (!pb->score)
        return -1;
    for (int k = 0; k < pb->score->n_clips; ++k)
        if (pb->score->clips[k].id == id)
            return k;
    return -1;
}

static void seek_to(pb_t *pb, double p)
{
    for (int i = 0; i < PB_VOICES; ++i)
        if (pb->voices[i].owner == PV_OWN_CLIP)
            pv_release(pb, i, PB_DECLICK);
    pb->piece_pos = p < 0 ? 0 : p;
    clear_done(pb);
}

static void schedule(pb_t *pb)
{
    const pb_score_t *s = pb->score;
    if (!s)
        return;
    const bool preparing = pb->pending.active && pb->pending.state == PB_PLAY;
    if (pb->transport == PB_STOP && !preparing)
        return;
    const double pp = pb->piece_pos, horizon = pp + us_to_frames(PB_LOOKAHEAD_US);
    for (int k = 0; k < s->n_clips && k < pb->clip_done_cap; ++k) {
        const pb_clip_t *c = &s->clips[k];
        if (pb->clip_done[k])
            continue;
        const double a = us_to_frames(c->at_us), d = pb_clip_duration(c);
        const bool desired = a < horizon && a + d > pp + 0.5;
        const int vi = voice_of_clip(pb, c->id);
        if (desired && vi < 0) {
            const int i = free_voice(pb);
            if (i < 0)
                continue; /* pas de voix libre : nouvel essai au bloc suivant */
            const double start = a >= pp ? a : (pb->running ? pp + us_to_frames(PB_LATE_PREROLL_US) : pp);
            const uint64_t offset = (uint64_t)((start - a) * (double)c->speed);
            if (!c->loop && c->len && offset >= c->len) {
                pb->clip_done[k] = 1;
                continue;
            }
            voice_region_t reg = {.in = c->in, .out = c->len ? c->in + c->len : 0, .loop = c->loop};
            pb_voice_t *pv = &pb->voices[i];
            pv_request(pv, c->file, &reg, offset);
            pv->owner = PV_OWN_CLIP;
            pv->owner_id = c->id;
            pv->start_piece = start;
            pv->start_t_master = 0;
            pv->gain = c->gain;
            pv->speed = c->speed > 0.0f ? c->speed : 1.0f;
            pv->fade_in = ms_to_frames(c->fade_in_ms);
            pv->fade_out = ms_to_frames(c->fade_out_ms);
            pv->curve_in = c->curve_in;
            pv->curve_out = c->curve_out;
            pv->matrix = c->matrix;
        } else if (!desired && vi >= 0 && pb->voices[vi].phase != PV_ACTIVE) {
            pv_free(pb, vi);
        }
    }
}

static int clips_equal_for_playback(const pb_clip_t *a, const pb_clip_t *b)
{
    return strcmp(a->file, b->file) == 0 && a->at_us == b->at_us && a->in == b->in && a->len == b->len &&
           a->loop == b->loop && a->speed <= b->speed && a->speed >= b->speed; /* égalité exacte */
}

/* Remplacement de partition : les clips identiques en cours continuent. */
static void swap_score(pb_t *pb, pb_score_t *next)
{
    for (int i = 0; i < PB_VOICES; ++i) {
        pb_voice_t *pv = &pb->voices[i];
        if (pv->owner != PV_OWN_CLIP)
            continue;
        const pb_clip_t *old = NULL, *nw = NULL;
        if (pb->score)
            for (int k = 0; k < pb->score->n_clips; ++k)
                if (pb->score->clips[k].id == pv->owner_id)
                    old = &pb->score->clips[k];
        if (next)
            for (int k = 0; k < next->n_clips; ++k)
                if (next->clips[k].id == pv->owner_id)
                    nw = &next->clips[k];
        if (old && nw && clips_equal_for_playback(old, nw)) {
            pv->gain = nw->gain;
            pv->fade_out = ms_to_frames(nw->fade_out_ms);
            pv->curve_out = nw->curve_out;
            if (pv->phase == PV_ACTIVE) {
                voice_set_gain(&pv->v, nw->gain, PB_DECLICK * 2);
                pv->v.fade_out = pv->fade_out;
                pv->v.curve_out = pv->curve_out;
            }
        } else {
            pv_release(pb, i, PB_DECLICK);
        }
    }
    pb->score = next;
    clear_done(pb);
    pb->hold = -1;
}

/* ======================================================================== */
/* Transport                                                                */
/* ======================================================================== */
static void pause_voices(pb_t *pb, uint32_t ramp)
{
    for (int i = 0; i < PB_VOICES; ++i) {
        pb_voice_t *pv = &pb->voices[i];
        if (pv->phase != PV_ACTIVE || pv->owner == PV_OWN_NONE || pv->v.state != VOICE_PLAYING)
            continue;
        if (pv->owner == PV_OWN_PLAYER && pb->player_paused[pv->owner_id])
            continue;
        voice_pause(&pv->v, ramp);
        pv->paused_by_transport = true;
    }
}

static void transport_apply(pb_t *pb, const pb_pending_transport_t *t, int64_t t_at)
{
    const uint32_t ramp = t->fade_ms > 0 ? ms_to_frames((uint32_t)t->fade_ms) : PB_DECLICK;
    switch (t->state) {
    case PB_PLAY: {
        double p = us_to_frames(t->pos_us);
        if (t->t_master && t_at > t->t_master)
            p += us_to_frames(t_at - t->t_master); /* rattrapage */
        /* préparé à l'acceptation (accept_transport) : déplacement seulement si loin */
        if (fabs(p - pb->piece_pos) > PB_HARD_ERR_FRAMES)
            seek_to(pb, p);
        pb->transport = PB_PLAY;
        pb->running = true;
        pb->freezing = false;
        if (t->t_master) {
            pb->anchor_t = t->t_master;
            pb->anchor_pos_us = t->pos_us;
        } else {
            pb->anchor_t = t_at;
            pb->anchor_pos_us = frames_to_us(pb->piece_pos);
        }
        pb->err_f = 0.0;
        pb->hold = -1;
        for (int i = 0; i < PB_VOICES; ++i) {
            pb_voice_t *pv = &pb->voices[i];
            if (pv->phase == PV_ACTIVE && pv->paused_by_transport) {
                voice_resume(&pv->v, PB_DECLICK);
                pv->paused_by_transport = false;
            }
        }
        break;
    }
    case PB_PAUSE: {
        /* Le son s'éteint pendant `ramp` et continue d'avancer : l'horloge de
         * pièce avance avec lui et se fige à la fin du fondu. `pos_us` (si >= 0)
         * est la position de gel annoncée par le maître ; trop éloignée = déplacement. */
        const double target = pb->running ? pb->piece_pos + (double)ramp * pb->ratio : pb->piece_pos;
        pb->transport = PB_PAUSE;
        pb->hold = -1;
        if (t->pos_us >= 0 && fabs(us_to_frames(t->pos_us) - target) > PB_HARD_ERR_FRAMES) {
            pause_voices(pb, PB_DECLICK);
            pb->running = false;
            pb->freezing = false;
            seek_to(pb, us_to_frames(t->pos_us));
        } else if (pb->running) {
            pause_voices(pb, ramp);
            pb->freezing = true;
            pb->freeze_at = target;
        } else {
            pause_voices(pb, ramp); /* pièce à l'arrêt : seuls les lecteurs sonnent */
        }
        break;
    }
    default: /* STOP */
        for (int p = 0; p < PB_PLAYERS; ++p)
            pb->seq_rt[p].running = false;
        for (int i = 0; i < PB_VOICES; ++i)
            pv_release(pb, i, ramp);
        pb->running = false;
        pb->freezing = false;
        pb->transport = PB_STOP;
        pb->piece_pos = 0;
        pb->hold = -1;
        clear_done(pb);
        break;
    }
}

static void accept_transport(pb_t *pb, const pb_cmd_t *c)
{
    if (!c->force) {
        if (c->rev <= pb->transport_rev)
            return;
        pb->transport_rev = c->rev;
    }
    pb->pending.active = true;
    pb->pending.state = c->state;
    pb->pending.t_master = c->t_master;
    pb->pending.pos_us = c->pos_us;
    pb->pending.fade_ms = c->fade_ms;
    /* départ annoncé à l'arrêt ou en pause : on prépare tout de suite les voix */
    if (c->state == PB_PLAY && !pb->running) {
        const double p = us_to_frames(c->pos_us);
        if (pb->transport == PB_STOP || fabs(p - pb->piece_pos) > PB_HARD_ERR_FRAMES)
            seek_to(pb, p);
    }
}

/* ======================================================================== */
/* Lecteurs                                                                 */
/* ======================================================================== */
static uint32_t player_fade_out(const pb_player_def_t *d)
{
    return d->fade_out_ms ? ms_to_frames(d->fade_out_ms) : PB_DECLICK;
}

/* Démarre une voix pour le lecteur p (fichier et paramètres donnés). Retourne l'indice de voix, -1 si refusé. */
static int start_player_voice(pb_t *pb, int p, const char *file, const voice_region_t *reg, float gain, float speed,
                              uint32_t fade_in_ms, uint32_t fade_out_ms, int64_t t_master)
{
    const int i = player_voice_slot(pb);
    if (i < 0) {
        pb->refused++;
        return -1;
    }
    pb_voice_t *pv = &pb->voices[i];
    pv_request(pv, file, reg, 0);
    pv->owner = PV_OWN_PLAYER;
    pv->owner_id = (uint32_t)p;
    pv->start_t_master = t_master;
    pv->gain = gain;
    pv->speed = speed > 0.0f ? speed : 1.0f;
    pv->fade_in = ms_to_frames(fade_in_ms);
    pv->fade_out = ms_to_frames(fade_out_ms);
    pv->curve_in = pv->curve_out = VOICE_CURVE_LINEAR;
    pv->matrix = -1;
    pb->player_voice[p] = i;
    pb->player_paused[p] = false;
    return i;
}

static void player_start(pb_t *pb, int p, float vel, int64_t t_master)
{
    const pb_player_def_t *d = &pb->players[p];
    if (!d->defined)
        return;
    if (d->group > 0)
        for (int q = 0; q < PB_PLAYERS; ++q)
            if (q != p && pb->players[q].group == d->group) {
                if (pb->player_voice[q] >= 0)
                    pv_release(pb, pb->player_voice[q], player_fade_out(&pb->players[q]));
                pb->seq_rt[q].running = false;
            }
    if (d->is_seq) {
        pb_seq_rt_t *rt = &pb->seq_rt[p];
        const uint32_t seed = pb->seqs[p].seed;
        memset(rt, 0, sizeof *rt);
        rt->running = true;
        rt->chosen = rt->last_choice = -1;
        rt->rng = seed ? seed : (uint32_t)(0x9e3779b9u ^ (uint32_t)pb->trig_rev ^ (uint32_t)(pb->piece_pos * 7.0));
        if (rt->rng == 0)
            rt->rng = 1;
        pb->player_paused[p] = false;
        return;
    }
    voice_region_t reg = {.in = d->in,
                          .out = d->out,
                          .loop = d->loop,
                          .loop_in = d->loop_in,
                          .loop_out = d->loop_out,
                          .xfade = ms_to_frames(d->xfade_ms)};
    start_player_voice(pb, p, d->file, &reg, d->gain * (vel > 0.0f ? vel : 1.0f), d->speed, d->fade_in_ms, d->fade_out_ms,
                       t_master);
}

/* ---- Interprète de séquences ------------------------------------------- */
static uint32_t seq_rand(pb_seq_rt_t *rt)
{
    uint32_t x = rt->rng; /* xorshift32 */
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rt->rng = x ? x : 1;
    return rt->rng;
}

static float seq_uniform(pb_seq_rt_t *rt, float lo, float hi)
{
    const float u = (float)(seq_rand(rt) >> 8) / 16777216.0f;
    return lo + (hi - lo) * u;
}

static bool seq_active(const pb_t *pb, int p)
{
    return pb->seq_rt[p].running || pb->player_voice[p] >= 0;
}

static void seq_stop(pb_t *pb, int p, uint32_t ramp)
{
    pb->seq_rt[p].running = false;
    if (pb->player_voice[p] >= 0)
        pv_release(pb, pb->player_voice[p], ramp);
}

/* Avance la séquence du lecteur p jusqu'à la prochaine instruction bloquante. */
static void seq_step(pb_t *pb, int p)
{
    pb_seq_rt_t *rt = &pb->seq_rt[p];
    const pb_sequence_t *sq = &pb->seqs[p];
    for (int guard = 0; guard < 64 && rt->running; ++guard) {
        if (rt->waiting_voice) {
            if (pb->player_voice[p] >= 0)
                return;          /* le son joue encore */
            rt->waiting_voice = false;
        }
        if (rt->wake > rt->clock)
            return;
        if (rt->pc < 0 || rt->pc >= sq->n_ops) {
            rt->running = false;
            return;
        }
        const pb_seq_op_t *op = &sq->ops[rt->pc];
        switch (op->op) {
        case PB_OP_PLAY: {
            const int f = op->file >= 0 ? op->file : rt->chosen;
            if (f < 0 || f >= sq->n_files) {
                rt->pc++;
                break;
            }
            const float speed = seq_uniform(rt, op->a, op->b), gain = seq_uniform(rt, op->c, op->d);
            voice_region_t reg = {.in = 0, .out = 0};
            if (start_player_voice(pb, p, sq->files[f], &reg, gain * pb->players[p].gain, speed, op->fade_in_ms,
                                   op->fade_out_ms, 0) < 0)
                return; /* pas de voix libre : nouvel essai au bloc suivant */
            rt->waiting_voice = true;
            rt->pc++;
            return;
        }
        case PB_OP_WAIT:
            rt->wake = rt->clock + (uint64_t)(seq_uniform(rt, op->a, op->b) * (float)(PB_RATE / 1000));
            rt->pc++;
            return;
        case PB_OP_CHOOSE: {
            if (op->choices == 0) {
                rt->pc++;
                break;
            }
            int k = 0;
            if (op->mode == PB_CHOOSE_ORDER) {
                k = rt->order_pos++ % op->choices;
            } else if (op->mode == PB_CHOOSE_WEIGHTED) {
                uint32_t total = 0;
                for (int i = 0; i < op->choices; ++i)
                    total += op->weight[i] ? op->weight[i] : 1;
                uint32_t r = seq_rand(rt) % total;
                for (k = 0; k < op->choices - 1; ++k) {
                    const uint32_t w = op->weight[k] ? op->weight[k] : 1;
                    if (r < w)
                        break;
                    r -= w;
                }
            } else {
                k = (int)(seq_rand(rt) % op->choices);
                if (op->mode == PB_CHOOSE_NOREPEAT && op->choices > 1 && op->choice[k] == rt->last_choice)
                    k = (k + 1 + (int)(seq_rand(rt) % (uint32_t)(op->choices - 1))) % op->choices;
            }
            rt->chosen = rt->last_choice = op->choice[k];
            rt->pc++;
            break;
        }
        case PB_OP_REPEAT:
            rt->loops[rt->pc] = op->count;
            rt->pc++;
            break;
        case PB_OP_LOOP_END: {
            const int head = op->jump;
            if (head < 0 || head >= sq->n_ops) {
                rt->pc++;
                break;
            }
            if (sq->ops[head].count == 0 || --rt->loops[head] > 0)
                rt->pc = head + 1;
            else
                rt->pc++;
            break;
        }
        case PB_OP_MAYBE:
            rt->pc = seq_uniform(rt, 0.0f, 1.0f) < op->a ? rt->pc + 1 : op->jump;
            break;
        default: /* END */
            rt->running = false;
            return;
        }
    }
}

/* Une fois par bloc : horloge des séquences (figée en pause), puis exécution. */
static void seq_tick(pb_t *pb, int n)
{
    for (int p = 0; p < PB_PLAYERS; ++p) {
        pb_seq_rt_t *rt = &pb->seq_rt[p];
        if (!rt->running)
            continue;
        if (pb->player_paused[p] || pb->transport == PB_PAUSE)
            continue;
        rt->clock += (uint64_t)n;
        seq_step(pb, p);
    }
}

static void apply_trig(pb_t *pb, const pb_cmd_t *c)
{
    if (c->rev <= pb->trig_rev)
        return; /* répétition d'un événement déjà appliqué */
    pb->trig_rev = c->rev;
    const int p = c->player;
    if (p < 0 || p >= PB_PLAYERS)
        return;
    const pb_player_def_t *d = &pb->players[p];
    const int vi = pb->player_voice[p];
    if (d->defined && d->is_seq) {
        /* séquence : appui = lancer / arrêter ; pause et reprise figent aussi ses attentes */
        switch (c->action) {
        case PB_ACT_PRESS:
            if (seq_active(pb, p))
                seq_stop(pb, p, player_fade_out(d));
            else
                player_start(pb, p, c->gain, c->t_master);
            break;
        case PB_ACT_STOP:
        case PB_ACT_REWIND:
            seq_stop(pb, p, c->action == PB_ACT_STOP ? player_fade_out(d) : PB_DECLICK);
            break;
        case PB_ACT_PAUSE:
            pb->player_paused[p] = true;
            if (vi >= 0 && pb->voices[vi].phase == PV_ACTIVE)
                voice_pause(&pb->voices[vi].v, PB_DECLICK);
            break;
        case PB_ACT_RESUME:
            pb->player_paused[p] = false;
            if (vi >= 0 && pb->voices[vi].phase == PV_ACTIVE)
                voice_resume(&pb->voices[vi].v, PB_DECLICK);
            break;
        default:
            break;
        }
        return;
    }
    switch (c->action) {
    case PB_ACT_PRESS:
        switch (d->mode) {
        case PB_MODE_TOGGLE:
            if (vi >= 0)
                pv_release(pb, vi, player_fade_out(d));
            else
                player_start(pb, p, c->gain, c->t_master);
            break;
        case PB_MODE_RETRIGGER:
            if (vi >= 0) {
                pv_release(pb, vi, PB_DECLICK);
                if (player_voice_slot(pb) < 0)
                    pv_free(pb, vi); /* plus de voix : on reprend la sienne */
            }
            player_start(pb, p, c->gain, c->t_master);
            break;
        case PB_MODE_GATE:
        case PB_MODE_ONESHOT:
            if (vi < 0)
                player_start(pb, p, c->gain, c->t_master);
            break;
        }
        break;
    case PB_ACT_RELEASE:
        if (d->mode == PB_MODE_GATE && vi >= 0)
            pv_release(pb, vi, player_fade_out(d));
        break;
    case PB_ACT_STOP:
        if (vi >= 0)
            pv_release(pb, vi, player_fade_out(d));
        break;
    case PB_ACT_PAUSE:
        if (vi >= 0) {
            pb->player_paused[p] = true;
            if (pb->voices[vi].phase == PV_ACTIVE) {
                voice_pause(&pb->voices[vi].v, PB_DECLICK);
                pb->voices[vi].paused_by_transport = false;
            }
        }
        break;
    case PB_ACT_RESUME:
        if (vi >= 0 && pb->player_paused[p]) {
            pb->player_paused[p] = false;
            if (pb->voices[vi].phase == PV_ACTIVE)
                voice_resume(&pb->voices[vi].v, PB_DECLICK);
        }
        break;
    case PB_ACT_REWIND:
        if (vi >= 0)
            pv_release(pb, vi, PB_DECLICK);
        break;
    default:
        break;
    }
}

static void apply_set(pb_t *pb, const pb_cmd_t *c)
{
    const int p = c->player;
    if (p < 0 || p >= PB_PLAYERS)
        return;
    pb_player_def_t *d = &pb->players[p];
    d->gain = c->gain;
    if (c->speed > 0.0f)
        d->speed = c->speed;
    const int vi = pb->player_voice[p];
    if (vi >= 0) {
        pb_voice_t *pv = &pb->voices[vi];
        pv->gain = c->gain;
        if (c->speed > 0.0f)
            pv->speed = c->speed;
        if (pv->phase == PV_ACTIVE) {
            voice_set_gain(&pv->v, c->gain, ms_to_frames(c->ramp_ms > 0 ? (uint32_t)c->ramp_ms : 0));
            if (c->speed > 0.0f) {
                const float rr = pv->ready_rate ? (float)pv->ready_rate / (float)PB_RATE : 1.0f;
                voice_set_speed(&pv->v, c->speed * rr);
            }
        }
    }
}

/* Matrice de gains (spatialisation en direct) : les voix des clips concernés suivent en 25 ms. */
static void apply_matrix(pb_t *pb, const pb_cmd_t *c)
{
    for (int k = 0; k < PB_MATRIX; ++k)
        pb->matrix[k] = c->matrix[k] >= 0.0f && c->matrix[k] <= 4.0f ? c->matrix[k] : pb->matrix[k];
    for (int i = 0; i < PB_VOICES; ++i) {
        pb_voice_t *pv = &pb->voices[i];
        if (pv->phase == PV_ACTIVE && pv->owner == PV_OWN_CLIP && pv->matrix >= 0 && pv->matrix < PB_MATRIX)
            voice_set_gain(&pv->v, pv->gain * pb->matrix[pv->matrix], 1200);
    }
}

static void apply_v1_play(pb_t *pb, const pb_cmd_t *c)
{
    pb_clip_t *clip = &pb->v1_clip;
    memset(clip, 0, sizeof *clip);
    clip->id = 1;
    copy_name(clip->file, c->file[0] ? c->file : PB_DEFAULT_FILE);
    clip->loop = c->loop;
    clip->speed = 1.0f;
    clip->gain = 1.0f;
    clip->matrix = -1;
    pb->v1_score.n_clips = 1;
    pb->v1_score.n_holds = 0;
    pb->v1_score.voices_reserved = 1;
    snprintf(pb->v1_score.sha, sizeof pb->v1_score.sha, "v1");
    if (pb->score != &pb->v1_score)
        swap_score(pb, &pb->v1_score);
    pb_cmd_t t = *c;
    t.kind = PB_CMD_TRANSPORT;
    t.state = PB_PLAY;
    t.force = true;
    accept_transport(pb, &t);
}

/* ======================================================================== */
/* Commandes                                                                */
/* ======================================================================== */
bool pb_post(pb_t *pb, const pb_cmd_t *cmd)
{
    bool ok = false;
    lk(pb);
    if (pb->q_wr - pb->q_rd < PB_CMD_QUEUE) {
        pb->queue[pb->q_wr % PB_CMD_QUEUE] = *cmd;
        pb->q_wr++;
        ok = true;
    }
    ulk(pb);
    return ok;
}

pb_score_t *pb_score_acquire(pb_t *pb)
{
    pb_score_t *out = NULL;
    lk(pb);
    if (!pb->score_next && !pb->score_writing)
        for (int k = 0; k < 2; ++k)
            if (pb->score_buf[k] && pb->score_buf[k] != pb->score) {
                out = pb->score_buf[k];
                break;
            }
    pb->score_writing = out;
    ulk(pb);
    if (out) {
        out->n_clips = 0;
        out->n_holds = 0;
        out->voices_reserved = 0;
        out->end_us = 0;
        out->sha[0] = 0;
    }
    return out;
}

void pb_score_submit(pb_t *pb, pb_score_t *score)
{
    lk(pb);
    if (pb->score_writing == score) {
        pb->score_writing = NULL;
        pb->score_next = score;
    }
    ulk(pb);
}

void pb_score_release(pb_t *pb, pb_score_t *score)
{
    lk(pb);
    if (pb->score_writing == score)
        pb->score_writing = NULL;
    ulk(pb);
}

bool pb_players_submit(pb_t *pb, const pb_player_def_t players[PB_PLAYERS], const pb_sequence_t *seqs)
{
    bool busy;
    lk(pb);
    busy = pb->players_pending;
    ulk(pb);
    if (busy)
        return false; /* la tâche audio n'a pas encore pris les précédentes */
    /* hors verrou : la tâche audio ne lit players_next / seqs_next qu'une fois le drapeau levé */
    memcpy(pb->players_next, players, sizeof pb->players_next);
    if (seqs)
        memcpy(pb->seqs_next, seqs, sizeof pb->seqs_next);
    else
        memset(pb->seqs_next, 0, sizeof pb->seqs_next);
    lk(pb);
    pb->players_pending = true;
    ulk(pb);
    return true;
}

void pb_status(pb_t *pb, pb_status_t *out)
{
    lk(pb);
    *out = pb->status;
    ulk(pb);
}

static void drain(pb_t *pb)
{
    pb_cmd_t *cmds = pb->drained;
    int n = 0;
    pb_score_t *next = NULL;
    bool players;
    lk(pb);
    while (pb->q_rd != pb->q_wr && n < PB_CMD_QUEUE)
        cmds[n++] = pb->queue[pb->q_rd++ % PB_CMD_QUEUE];
    if (pb->score_next) {
        next = pb->score_next;
        pb->score_next = NULL;
    }
    players = pb->players_pending;
    ulk(pb);
    if (players) {
        /* les voix en cours gardent leur fichier ; une séquence dont le programme change s'arrête */
        for (int p = 0; p < PB_PLAYERS; ++p)
            if (pb->seq_rt[p].running &&
                (!pb->players_next[p].is_seq || memcmp(&pb->seqs[p], &pb->seqs_next[p], sizeof pb->seqs[p]) != 0))
                seq_stop(pb, p, PB_DECLICK);
        memcpy(pb->players, pb->players_next, sizeof pb->players);
        memcpy(pb->seqs, pb->seqs_next, sizeof pb->seqs);
        lk(pb);
        pb->players_pending = false;
        ulk(pb);
    }
    if (next)
        swap_score(pb, next);
    for (int k = 0; k < n; ++k) {
        switch (cmds[k].kind) {
        case PB_CMD_TRANSPORT: accept_transport(pb, &cmds[k]); break;
        case PB_CMD_TRIG: apply_trig(pb, &cmds[k]); break;
        case PB_CMD_SET: apply_set(pb, &cmds[k]); break;
        case PB_CMD_V1_PLAY: apply_v1_play(pb, &cmds[k]); break;
        case PB_CMD_MATRIX: apply_matrix(pb, &cmds[k]); break;
        }
    }
}

/* ======================================================================== */
/* Rendu                                                                    */
/* ======================================================================== */
static void on_finished(pb_t *pb, int i)
{
    pb_voice_t *pv = &pb->voices[i];
    if (pv->owner == PV_OWN_CLIP) {
        const int k = clip_index(pb, pv->owner_id);
        if (k >= 0 && k < pb->clip_done_cap)
            pb->clip_done[k] = 1;
    }
    pv_free(pb, i);
}

/* Voix chargées, départs dus à cette trame. */
static void start_due(pb_t *pb, int64_t t_at)
{
    for (int i = 0; i < PB_VOICES; ++i) {
        pb_voice_t *pv = &pb->voices[i];
        if (pv->phase == PV_LOADING && __atomic_load_n(&pv->ready_gen, __ATOMIC_ACQUIRE) == pv->req_gen) {
            if (pv->ready_error) {
                pb->load_errors++;
                on_finished(pb, i); /* clip marqué fait : pas de relance en boucle */
                continue;
            }
            pv->phase = PV_READY;
        }
        if (pv->phase != PV_READY)
            continue;
        if (pv->owner == PV_OWN_CLIP) {
            if (!pb->running || pb->piece_pos < pv->start_piece - 0.5)
                continue;
            const double late = (pb->piece_pos - pv->start_piece) * (double)pv->speed;
            if (late > 48.0)
                pb->late_starts++;
            voice_go(pb, pv, late > 0.5 ? (uint32_t)late : 0);
        } else if (pv->owner == PV_OWN_PLAYER) {
            uint32_t skip = 0;
            if (pv->start_t_master) {
                if (t_at < pv->start_t_master)
                    continue;
                const double late = us_to_frames(t_at - pv->start_t_master) * (double)pv->speed;
                if (late > 48.0)
                    pb->late_starts++;
                skip = late > 0.5 ? (uint32_t)late : 0;
            }
            voice_go(pb, pv, skip);
            if (pb->player_paused[pv->owner_id])
                voice_pause(&pv->v, 0);
        } else {
            pv_free(pb, i);
        }
    }
}

static int next_hold(const pb_t *pb, double *h)
{
    if (!pb->score)
        return -1;
    for (int j = 0; j < pb->score->n_holds; ++j) {
        const double f = us_to_frames(pb->score->holds_us[j]);
        if (f > pb->piece_pos + 0.5) {
            *h = f;
            return j;
        }
    }
    return -1;
}

static void servo(pb_t *pb, int64_t t_first)
{
    if (!pb->running)
        return;
    const double expected = us_to_frames(pb->anchor_pos_us) + us_to_frames(t_first - pb->anchor_t);
    const double err = pb->piece_pos - expected; /* > 0 : en avance */
    pb->last_err = (int32_t)err;
    if (fabs(err) > PB_HARD_ERR_FRAMES) {
        pb->sync_jumps++;
        seek_to(pb, expected);
        pb->err_f = 0.0;
        pb->ratio = 1.0 - pb->integ;
        return;
    }
    pb->err_f += ERR_SMOOTH * (err - pb->err_f);
    pb->integ += RATE_KI * pb->err_f;
    if (pb->integ > RATE_MAX)
        pb->integ = RATE_MAX;
    if (pb->integ < -RATE_MAX)
        pb->integ = -RATE_MAX;
    double corr = RATE_KP * pb->err_f + pb->integ;
    if (corr > RATE_MAX)
        corr = RATE_MAX;
    if (corr < -RATE_MAX)
        corr = -RATE_MAX;
    pb->ratio = 1.0 - corr;
}

static void publish(pb_t *pb)
{
    pb_status_t st;
    memset(&st, 0, sizeof st);
    st.transport_rev = pb->transport_rev;
    st.trig_rev = pb->trig_rev;
    st.transport = pb->transport;
    st.armed = pb->pending.active && pb->pending.state == PB_PLAY;
    st.piece_pos_us = frames_to_us(pb->piece_pos);
    st.hold = pb->hold;
    st.free_voices = count_free(pb);
    st.refused = pb->refused;
    if (pb->score) {
        snprintf(st.score_sha, sizeof st.score_sha, "%s", pb->score->sha);
        st.score_clips = pb->score->n_clips;
    }
    for (int p = 0; p < PB_PLAYERS; ++p) {
        const int vi = pb->player_voice[p];
        st.player_step[p] = -1;
        if (pb->players[p].is_seq && pb->seq_rt[p].running) {
            const pb_seq_rt_t *rt = &pb->seq_rt[p];
            const int pc = rt->waiting_voice || rt->wake > rt->clock ? rt->pc - 1 : rt->pc;
            st.player_step[p] = pc >= 0 && pc < pb->seqs[p].n_ops ? pb->seqs[p].ops[pc].step : -1;
            st.player_state[p] = pb->player_paused[p] || pb->transport == PB_PAUSE ? PB_PLAYER_PAUSED : PB_PLAYER_PLAYING;
            if (vi >= 0 && pb->voices[vi].phase == PV_ACTIVE)
                st.player_pos[p] = (int64_t)voice_position(&pb->voices[vi].v);
            continue;
        }
        if (vi < 0) {
            st.player_state[p] = PB_PLAYER_STOPPED;
            continue;
        }
        const pb_voice_t *pv = &pb->voices[vi];
        if (pv->phase != PV_ACTIVE) {
            st.player_state[p] = PB_PLAYER_LOADING;
        } else {
            st.player_state[p] = pv->v.state == VOICE_PAUSED ? PB_PLAYER_PAUSED : PB_PLAYER_PLAYING;
            st.player_pos[p] = (int64_t)pv->req_region.in + (int64_t)voice_position(&pv->v);
        }
    }
    for (int i = 0; i < PB_VOICES; ++i)
        if (pb->voices[i].phase == PV_ACTIVE && pb->voices[i].v.state == VOICE_PLAYING)
            st.sounding = true;
    st.underruns = pb->underruns;
    st.late_starts = pb->late_starts;
    st.sync_jumps = pb->sync_jumps;
    st.load_errors = pb->load_errors;
    st.rate_ppm = (float)((pb->ratio - 1.0) * 1e6);
    st.last_err_frames = pb->last_err;
    lk(pb);
    pb->status = st;
    ulk(pb);
}

void pb_render(pb_t *pb, float *mix, int n, int64_t t_first)
{
    drain(pb);
    servo(pb, t_first);
    schedule(pb);
    seq_tick(pb, n);
    int fpos = 0;
    for (;;) {
        const int64_t t_at = t_first + (int64_t)fpos * 1000000 / PB_RATE;
        if (pb->pending.active && (pb->pending.t_master == 0 || pb->pending.t_master <= t_at)) {
            const pb_pending_transport_t t = pb->pending;
            pb->pending.active = false;
            transport_apply(pb, &t, t_at);
            schedule(pb);
        }
        start_due(pb, t_at);
        if (fpos >= n)
            break;

        int e = n;
        if (pb->pending.active && pb->pending.t_master > t_at) {
            const int k = fpos + (int)ceil(us_to_frames(pb->pending.t_master - t_at));
            if (k < e)
                e = k;
        }
        /* point d'arrêt : le fondu commence PB_DECLICK avant, le gel tombe sur h */
        double h = 0, hold_start = 0;
        const int hold_idx = pb->running && !pb->freezing ? next_hold(pb, &h) : -1;
        if (hold_idx >= 0) {
            hold_start = h - (double)PB_DECLICK * pb->ratio;
            if (hold_start < pb->piece_pos)
                hold_start = pb->piece_pos;
            const int k = fpos + (int)ceil((hold_start - pb->piece_pos) / pb->ratio);
            if (k < e)
                e = k;
        }
        if (pb->freezing) {
            const int k = fpos + (int)ceil((pb->freeze_at - pb->piece_pos) / pb->ratio);
            if (k < e)
                e = k;
        }
        for (int i = 0; i < PB_VOICES; ++i) {
            const pb_voice_t *pv = &pb->voices[i];
            if (pv->phase != PV_READY)
                continue;
            int k = n;
            if (pv->owner == PV_OWN_CLIP && pb->running)
                k = fpos + (int)ceil((pv->start_piece - pb->piece_pos) / pb->ratio);
            else if (pv->owner == PV_OWN_PLAYER && pv->start_t_master > t_at)
                k = fpos + (int)ceil(us_to_frames(pv->start_t_master - t_at));
            if (k < e)
                e = k;
        }
        if (e <= fpos)
            e = fpos + 1;
        if (e > n)
            e = n;

        for (int i = 0; i < PB_VOICES; ++i) {
            pb_voice_t *pv = &pb->voices[i];
            if (pv->phase != PV_ACTIVE)
                continue;
            voice_render(&pv->v, mix + 2 * fpos, e - fpos, pb->ratio);
            if (pv->v.underruns) {
                pb->underruns += pv->v.underruns;
                pv->v.underruns = 0;
            }
            if (pv->v.state == VOICE_FINISHED)
                on_finished(pb, i);
        }
        if (pb->running) {
            pb->piece_pos += pb->ratio * (double)(e - fpos);
            if (pb->freezing && pb->piece_pos >= pb->freeze_at - 1e-6) {
                pb->piece_pos = pb->freeze_at;
                pb->freezing = false;
                pb->running = false;
            } else if (hold_idx >= 0 && pb->piece_pos >= hold_start - 1e-6) {
                const uint32_t ramp = (uint32_t)ceil((h - pb->piece_pos) / pb->ratio);
                pause_voices(pb, ramp ? ramp : 1);
                pb->transport = PB_PAUSE;
                pb->hold = hold_idx;
                pb->freezing = true;
                pb->freeze_at = h;
                if (ramp == 0) {
                    pb->piece_pos = h;
                    pb->freezing = false;
                    pb->running = false;
                }
            }
        }
        fpos = e;
    }
    publish(pb);
}

/* ======================================================================== */
/* Producteur                                                               */
/* ======================================================================== */
bool pb_fill(pb_t *pb, const pb_io_t *io)
{
    bool busy = false;
    for (int i = 0; i < PB_VOICES; ++i) {
        pb_voice_t *pv = &pb->voices[i];
        const uint32_t g = __atomic_load_n(&pv->req_gen, __ATOMIC_ACQUIRE);
        if (g != pv->prod_gen) {
            if (pv->handle) {
                io->close(pv->handle);
                pv->handle = NULL;
            }
            pv->prod_gen = g;
            pv->prod_active = false;
            busy = true;
            if (!pv->req_file[0])
                continue; /* libération : fichier fermé, rien d'autre */
            voice_ring_reset(&pv->ring);
            char name[PB_NAME];
            copy_name(name, pv->req_file);
            voice_region_t reg = pv->req_region;
            const uint64_t offset = pv->req_offset;
            uint32_t frames = 0, rate = PB_RATE;
            void *h = io->open(io->ctx, name, &frames, &rate);
            bool ok = h != NULL && frames > 0;
            if (ok) {
                if (reg.out == 0 || reg.out > frames)
                    reg.out = frames;
                if (reg.loop_out > frames)
                    reg.loop_out = frames;
                ok = voice_region_normalize(&reg);
            }
            if (__atomic_load_n(&pv->req_gen, __ATOMIC_ACQUIRE) != g) { /* demande remplacée entre-temps */
                if (h)
                    io->close(h);
                continue; /* req_gen != prod_gen : traitée au prochain passage */
            }
            if (ok) {
                pv->handle = h;
                voice_stream_start(&pv->stream, &reg, offset);
                voice_stream_fill(&pv->stream, &pv->ring, io->read, h, PB_START_FRAMES);
                pv->prod_active = true;
            } else if (h) {
                io->close(h);
            }
            pv->ready_total = ok ? voice_region_length(&reg) : 0;
            pv->ready_rate = rate;
            pv->ready_error = !ok;
            __atomic_store_n(&pv->ready_gen, g, __ATOMIC_RELEASE);
            continue;
        }
        if (pv->prod_active && !pv->stream.done) {
            if (voice_stream_fill(&pv->stream, &pv->ring, io->read, pv->handle, 4096) > 0)
                busy = true;
        }
    }
    return busy;
}
