/* Tests hôte du moteur multi-voix (plan 0.3, lot 1 : F2 à F5 côté portable). */
#include "playback.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- E/S simulées : fichiers en mémoire -------------------------------- */
typedef struct {
    const char *name;
    uint32_t frames;
    int mode; /* 0 constante 1000, 1 rampe (indice) */
    uint32_t rate;
} mfile_t;

static mfile_t g_files[] = {
    {"const.wav", 480000, 0, 48000},
    {"ramp.wav", 30000, 1, 48000},
    {"short.wav", 4800, 0, 48000},
    {"a.wav", 2400, 0, 48000},
    {"b.wav", 2400, 0, 48000},
    {"c.wav", 2400, 0, 48000},
    {"slow.wav", 480000, 0, 24000},
};
static int g_opens;
static char g_open_log[64][32];
static int g_open_n;

static void *m_open(void *ctx, const char *name, uint32_t *frames, uint32_t *rate)
{
    (void)ctx;
    if (strcmp(name, PB_DEFAULT_FILE) == 0)
        name = "const.wav";
    for (size_t i = 0; i < sizeof g_files / sizeof g_files[0]; ++i)
        if (strcmp(g_files[i].name, name) == 0) {
            *frames = g_files[i].frames;
            *rate = g_files[i].rate;
            g_opens++;
            if (g_open_n < 64)
                snprintf(g_open_log[g_open_n++], 32, "%s", name);
            return &g_files[i];
        }
    return NULL;
}
static int m_read(void *h, uint32_t frame, int n, int16_t *dst)
{
    const mfile_t *f = h;
    int got = 0;
    for (; got < n && frame + (uint32_t)got < f->frames; ++got) {
        const int16_t v = f->mode ? (int16_t)((frame + (uint32_t)got) % 30000) : 1000;
        dst[2 * got] = dst[2 * got + 1] = v;
    }
    return got;
}
static void m_close(void *h) { (void)h; }
static const pb_io_t IO = {NULL, m_open, m_read, m_close};

/* ---- Banc : moteur + horloge maître parfaite ---------------------------- */
#define RING 16384
#define CAP 16
#define BLOCK 240
static int16_t rings_mem[PB_VOICES][2 * RING];
static pb_clip_t clips_a[CAP], clips_b[CAP];
static pb_score_t score_a = {.clips = clips_a, .cap = CAP}, score_b = {.clips = clips_b, .cap = CAP};
static uint8_t done_flags[CAP];
static pb_t pb;
static int64_t t_now;      /* date maître de la prochaine trame */
static int64_t t_base;     /* t_now = t_base + t_acc               */
static double t_acc;
static double drift = 0.0; /* écart d'horloge simulé (ppm × 1e-6) */
static int32_t rev = 0, trig = 0;

static void bench(void)
{
    int16_t *rings[PB_VOICES];
    for (int i = 0; i < PB_VOICES; ++i)
        rings[i] = rings_mem[i];
    score_a.n_clips = score_b.n_clips = 0;
    pb_init(&pb, rings, RING, &score_a, &score_b, done_flags, NULL);
    t_now = t_base = 1000000000;
    t_acc = 0.0;
    drift = 0.0;
    rev = trig = 0;
    g_opens = 0;
}

/* Rend `frames` trames (blocs de 240), remplit les anneaux avant chaque bloc.
 * out (facultatif) reçoit le canal gauche. */
static void run(int frames, float *out)
{
    static float mix[2 * BLOCK];
    for (int done = 0; done < frames; done += BLOCK) {
        while (pb_fill(&pb, &IO)) {
        }
        memset(mix, 0, sizeof mix);
        pb_render(&pb, mix, BLOCK, t_now);
        if (out)
            for (int i = 0; i < BLOCK && done + i < frames; ++i)
                out[done + i] = mix[2 * i];
        /* horloge maître exacte : accumulateur en double (un arrondi par bloc fausserait la dérive) */
        t_acc += BLOCK * 1e6 / PB_RATE * (1.0 + drift);
        t_now = t_base + (int64_t)llround(t_acc);
    }
}

static void transport(int state, int64_t t, int64_t pos_us)
{
    pb_cmd_t c = {.kind = PB_CMD_TRANSPORT, .rev = ++rev, .state = state, .t_master = t, .pos_us = pos_us};
    assert(pb_post(&pb, &c));
}

static void press(int player, int action, int64_t t, float vel)
{
    pb_cmd_t c = {.kind = PB_CMD_TRIG, .rev = ++trig, .player = player, .action = action, .t_master = t, .gain = vel};
    assert(pb_post(&pb, &c));
}

static pb_status_t status(void)
{
    pb_status_t s;
    pb_status(&pb, &s);
    return s;
}

static void define_player(int p, const char *file, pb_mode_t mode, int group, uint32_t fade_out_ms)
{
    static pb_player_def_t defs[PB_PLAYERS];
    defs[p] = (pb_player_def_t){.defined = true, .gain = 1.0f, .speed = 1.0f, .mode = mode, .group = group,
                                .fade_out_ms = fade_out_ms};
    snprintf(defs[p].file, PB_NAME, "%s", file);
    while (!pb_players_submit(&pb, defs, NULL)) /* précédentes pas encore appliquées : un bloc */
        run(240, NULL);
}

static void add_clip(pb_score_t *s, uint32_t id, const char *file, int64_t at_us, uint32_t in, uint32_t len)
{
    pb_clip_t *c = &s->clips[s->n_clips++];
    memset(c, 0, sizeof *c);
    c->id = id;
    snprintf(c->file, PB_NAME, "%s", file);
    c->at_us = at_us;
    c->in = in;
    c->len = len;
    c->speed = 1.0f;
    c->gain = 1.0f;
    c->matrix = -1;
}

static int first_nonzero(const float *x, int n)
{
    for (int i = 0; i < n; ++i)
        if (x[i] != 0.0f)
            return i;
    return -1;
}

static float out_buf[48000 * 4];

/* ---- Tests --------------------------------------------------------------- */
static void test_score_start_exact(void)
{
    bench();
    pb_score_t *s = pb_score_acquire(&pb);
    assert(s);
    s->voices_reserved = 2;
    add_clip(s, 7, "const.wav", 100000, 0, 9600); /* 0,1 s ; 0,2 s de son */
    snprintf(s->sha, sizeof s->sha, "abc");
    pb_score_submit(&pb, s);
    transport(PB_PLAY, t_now + 50000, 0); /* départ dans 50 ms */
    memset(out_buf, 0, sizeof out_buf);
    run(24000, out_buf);
    /* 50 ms d'attente puis 100 ms de pièce : première trame à 7200 */
    assert(first_nonzero(out_buf, 24000) == 7200);
    assert(fabsf(out_buf[7300] * 32768.0f - 1000.0f) < 0.01f);
    assert(out_buf[7200 + 9600] == 0.0f && out_buf[7200 + 9599] != 0.0f);
    pb_status_t st = status();
    assert(st.transport == PB_PLAY && st.transport_rev == 1 && strcmp(st.score_sha, "abc") == 0);
    assert(st.free_voices == PB_VOICES && st.late_starts == 0);
}

static void test_pause_resume_continuity(void)
{
    bench();
    pb_score_t *s = pb_score_acquire(&pb);
    s->voices_reserved = 1;
    add_clip(s, 1, "ramp.wav", 0, 0, 20000);
    pb_score_submit(&pb, s);
    transport(PB_PLAY, t_now + 10000, 0);
    run(4800, out_buf);
    transport(PB_PAUSE, t_now, -1);
    run(4800, out_buf);
    const pb_status_t p = status();
    assert(p.transport == PB_PAUSE);
    for (int i = PB_DECLICK + 1; i < 4800; ++i)
        assert(out_buf[i] == 0.0f); /* silence après le fondu de 10 ms */
    const int64_t paused_at = p.piece_pos_us;
    run(4800, NULL);
    assert(status().piece_pos_us == paused_at); /* horloge figée */
    transport(PB_PLAY, t_now, paused_at);
    memset(out_buf, 0, sizeof out_buf);
    run(4800, out_buf);
    /* reprise : la rampe repart de la position de pause (aucun saut) */
    const float v = out_buf[PB_DECLICK + 10] * 32768.0f;
    const double expect = (double)paused_at * 48000.0 / 1e6 + PB_DECLICK + 10;
    assert(fabs(v - expect) < 2.0);
}

static void test_hold_point(void)
{
    bench();
    pb_score_t *s = pb_score_acquire(&pb);
    s->voices_reserved = 1;
    add_clip(s, 1, "const.wav", 0, 0, 0);
    s->n_holds = 1;
    s->holds_us[0] = 300000;
    pb_score_submit(&pb, s);
    transport(PB_PLAY, t_now, 0);
    run(48000, NULL);
    pb_status_t st = status();
    assert(st.transport == PB_PAUSE && st.hold == 0 && st.piece_pos_us == 300000);
    transport(PB_PLAY, t_now, 300000); /* GO */
    run(4800, NULL);
    st = status();
    assert(st.transport == PB_PLAY && st.hold == -1 && st.piece_pos_us > 300000);
}

static void test_seek_and_catch_up(void)
{
    bench();
    pb_score_t *s = pb_score_acquire(&pb);
    s->voices_reserved = 1;
    add_clip(s, 1, "ramp.wav", 0, 0, 30000);
    pb_score_submit(&pb, s);
    /* départ au milieu du clip (0,25 s) : la voix démarre à la bonne trame */
    transport(PB_PLAY, t_now + 20000, 250000);
    memset(out_buf, 0, sizeof out_buf);
    run(4800, out_buf);
    /* départ en cours de clip : rampe anti-clic, la trame 960 est à gain nul */
    assert(first_nonzero(out_buf, 4800) == 961);
    assert(fabs(out_buf[960 + PB_DECLICK + 5] * 32768.0f - (12000 + PB_DECLICK + 5)) < 2.0);
    /* rattrapage : PLAY daté d'il y a 0,1 s */
    bench();
    s = pb_score_acquire(&pb);
    s->voices_reserved = 1;
    add_clip(s, 1, "ramp.wav", 0, 0, 30000);
    pb_score_submit(&pb, s);
    transport(PB_PLAY, t_now - 100000, 0);
    run(240, NULL);
    const pb_status_t st = status();
    assert(llabs(st.piece_pos_us - 105000) < 100);
}

static void test_stop(void)
{
    bench();
    pb_score_t *s = pb_score_acquire(&pb);
    s->voices_reserved = 1;
    add_clip(s, 1, "const.wav", 0, 0, 0);
    pb_score_submit(&pb, s);
    define_player(0, "const.wav", PB_MODE_TOGGLE, 0, 0);
    transport(PB_PLAY, t_now, 0);
    press(0, PB_ACT_PRESS, 0, 1.0f);
    run(4800, NULL);
    assert(status().free_voices == PB_VOICES - 2);
    pb_cmd_t c = {.kind = PB_CMD_TRANSPORT, .rev = ++rev, .state = PB_STOP, .fade_ms = 50};
    pb_post(&pb, &c);
    memset(out_buf, 0, sizeof out_buf);
    run(4800, out_buf);
    const pb_status_t st = status();
    assert(st.transport == PB_STOP && st.piece_pos_us == 0 && st.free_voices == PB_VOICES);
    assert(st.player_state[0] == PB_PLAYER_STOPPED);
    assert(out_buf[2400 + 10] != 0.0f || out_buf[2400] == 0.0f); /* fondu de 50 ms : silence ensuite */
    assert(out_buf[2400 + 50 * 48 + 10] == 0.0f);
}

static void test_player_modes(void)
{
    bench();
    define_player(0, "const.wav", PB_MODE_TOGGLE, 0, 0);
    define_player(1, "short.wav", PB_MODE_RETRIGGER, 0, 0);
    define_player(2, "const.wav", PB_MODE_GATE, 0, 100);
    define_player(3, "short.wav", PB_MODE_ONESHOT, 0, 0);
    run(240, NULL);
    /* bascule */
    press(0, PB_ACT_PRESS, 0, 0.5f);
    memset(out_buf, 0, sizeof out_buf);
    run(2400, out_buf);
    assert(status().player_state[0] == PB_PLAYER_PLAYING);
    const int k = first_nonzero(out_buf, 2400);
    assert(k >= 0 && k < 480); /* immédiat : dans le bloc suivant la commande */
    assert(fabsf(out_buf[k + 100] * 32768.0f - 500.0f) < 0.01f); /* vélocité 0,5 */
    press(0, PB_ACT_PRESS, 0, 1.0f);
    run(2400, NULL);
    assert(status().player_state[0] == PB_PLAYER_STOPPED);
    /* maintenu : relâchement = fondu de 100 ms */
    press(2, PB_ACT_PRESS, 0, 1.0f);
    run(2400, NULL);
    assert(status().player_state[2] == PB_PLAYER_PLAYING);
    press(2, PB_ACT_RELEASE, 0, 1.0f);
    run(2400, NULL);
    assert(status().player_state[2] == PB_PLAYER_STOPPED); /* fondu en cours, lecteur déjà libre */
    run(4800, NULL);
    assert(status().free_voices == PB_VOICES);
    /* une fois : un second appui pendant la lecture est ignoré */
    press(3, PB_ACT_PRESS, 0, 1.0f);
    run(480, NULL);
    const int64_t pos = status().player_pos[3];
    press(3, PB_ACT_PRESS, 0, 1.0f);
    run(480, NULL);
    assert(status().player_pos[3] > pos);
    run(9600, NULL);
    assert(status().player_state[3] == PB_PLAYER_STOPPED); /* fin du fichier */
    /* relancer : repart du début */
    press(1, PB_ACT_PRESS, 0, 1.0f);
    run(2400, NULL);
    assert(status().player_pos[1] > 1500);
    press(1, PB_ACT_PRESS, 0, 1.0f);
    run(480, NULL);
    assert(status().player_pos[1] < 1000);
    /* révision déjà vue : ignorée */
    pb_cmd_t dup = {.kind = PB_CMD_TRIG, .rev = trig, .player = 0, .action = PB_ACT_PRESS};
    pb_post(&pb, &dup);
    run(480, NULL);
    assert(status().player_state[0] == PB_PLAYER_STOPPED);
}

static void test_player_pause_and_group(void)
{
    bench();
    define_player(0, "ramp.wav", PB_MODE_TOGGLE, 1, 0);
    define_player(1, "const.wav", PB_MODE_TOGGLE, 1, 0);
    run(240, NULL);
    press(0, PB_ACT_PRESS, 0, 1.0f);
    run(4800, NULL);
    press(0, PB_ACT_PAUSE, 0, 1.0f);
    run(960, NULL);
    pb_status_t st = status();
    assert(st.player_state[0] == PB_PLAYER_PAUSED);
    const int64_t at = st.player_pos[0];
    run(4800, NULL);
    assert(status().player_pos[0] == at);
    press(0, PB_ACT_RESUME, 0, 1.0f);
    run(960, NULL);
    assert(status().player_pos[0] > at);
    /* groupe exclusif : lancer 1 arrête 0 */
    press(1, PB_ACT_PRESS, 0, 1.0f);
    run(2400, NULL);
    st = status();
    assert(st.player_state[1] == PB_PLAYER_PLAYING && st.player_state[0] == PB_PLAYER_STOPPED);
    /* pause globale : met aussi les lecteurs en pause, la reprise les relance */
    transport(PB_PAUSE, 0, -1);
    run(960, NULL);
    assert(status().player_state[1] == PB_PLAYER_PAUSED);
    transport(PB_PLAY, 0, 0);
    run(960, NULL);
    assert(status().player_state[1] == PB_PLAYER_PLAYING);
    /* retour au début */
    press(1, PB_ACT_REWIND, 0, 1.0f);
    run(960, NULL);
    assert(status().player_state[1] == PB_PLAYER_STOPPED);
}

static void test_reservation(void)
{
    bench();
    pb_score_t *s = pb_score_acquire(&pb);
    s->voices_reserved = 3;
    add_clip(s, 1, "const.wav", 0, 0, 0);
    add_clip(s, 2, "const.wav", 0, 0, 0);
    pb_score_submit(&pb, s);
    for (int p = 0; p < 2; ++p)
        define_player(p, "const.wav", PB_MODE_TOGGLE, 0, 0);
    transport(PB_PLAY, t_now, 0);
    run(2400, NULL);
    press(0, PB_ACT_PRESS, 0, 1.0f); /* 4 voix - 2 clips - 1 réservée restante = 1 libre */
    run(2400, NULL);
    press(1, PB_ACT_PRESS, 0, 1.0f); /* refusé : la dernière voix est réservée */
    run(2400, NULL);
    const pb_status_t st = status();
    assert(st.player_state[0] == PB_PLAYER_PLAYING && st.player_state[1] == PB_PLAYER_STOPPED);
    assert(st.refused == 1);
}

static void test_synced_player_and_rate(void)
{
    bench();
    define_player(0, "const.wav", PB_MODE_TOGGLE, 0, 0);
    define_player(1, "slow.wav", PB_MODE_TOGGLE, 0, 0);
    run(240, NULL);
    press(0, PB_ACT_PRESS, t_now + 100000, 1.0f); /* départ synchronisé dans 100 ms */
    memset(out_buf, 0, sizeof out_buf);
    run(9600, out_buf);
    assert(first_nonzero(out_buf, 9600) == 4800);
    /* fichier à 24 kHz : lu à demi-vitesse pour garder la hauteur */
    press(1, PB_ACT_PRESS, 0, 1.0f);
    run(4800, NULL);
    const int64_t a = status().player_pos[1];
    run(4800, NULL);
    const int64_t b = status().player_pos[1];
    assert(llabs((b - a) - 2400) <= 2);
}

static void test_hot_swap(void)
{
    bench();
    pb_score_t *s = pb_score_acquire(&pb);
    s->voices_reserved = 2;
    add_clip(s, 1, "const.wav", 0, 0, 0);
    add_clip(s, 2, "ramp.wav", 0, 0, 0);
    pb_score_submit(&pb, s);
    transport(PB_PLAY, t_now, 0);
    run(4800, NULL);
    const int opens = g_opens;
    pb_score_t *n = pb_score_acquire(&pb);
    assert(n && n != s);
    n->voices_reserved = 2;
    add_clip(n, 1, "const.wav", 0, 0, 0); /* identique : continue */
    n->clips[0].gain = 0.5f;               /* seul le gain change */
    add_clip(n, 2, "ramp.wav", 1000, 0, 0); /* déplacé : relancé */
    pb_score_submit(&pb, n);
    memset(out_buf, 0, sizeof out_buf);
    run(4800, out_buf);
    assert(g_opens == opens + 1); /* seul le clip déplacé est rouvert */
    assert(pb_score_acquire(&pb) == s); /* l'ancien tampon est libre à nouveau */
    pb_score_release(&pb, s);
}

static void test_servo_and_jump(void)
{
    bench();
    pb_score_t *s = pb_score_acquire(&pb);
    s->voices_reserved = 1;
    add_clip(s, 1, "const.wav", 0, 0, 0);
    pb_score_submit(&pb, s);
    drift = 100e-6; /* le maître avance 100 ppm plus vite que la sortie */
    transport(PB_PLAY, t_now, 0);
    run(48000 * 60, NULL); /* une minute */
    pb_status_t st = status();
    assert(st.sync_jumps == 0);
    assert(fabsf(st.rate_ppm - 100.0f) < 15.0f); /* la vitesse a appris la dérive */
    assert(abs(st.last_err_frames) < 10);
    /* coupure : 30 ms d'écart d'un coup -> saut franc */
    t_base += 30000;
    t_now += 30000;
    run(4800, NULL);
    st = status();
    assert(st.sync_jumps == 1);
}

static void test_v1_and_errors(void)
{
    bench();
    pb_cmd_t c = {.kind = PB_CMD_V1_PLAY, .t_master = t_now + 10000, .loop = true};
    pb_post(&pb, &c);
    memset(out_buf, 0, sizeof out_buf);
    run(4800, out_buf);
    assert(first_nonzero(out_buf, 4800) == 480);
    assert(status().transport == PB_PLAY && status().transport_rev == 0);
    /* même v1 renvoyée à la reconnexion : la voix continue (pas de réouverture) */
    const int opens = g_opens;
    pb_post(&pb, &c);
    run(4800, NULL);
    assert(g_opens == opens);
    pb_cmd_t stop = {.kind = PB_CMD_TRANSPORT, .force = true, .state = PB_STOP};
    pb_post(&pb, &stop);
    run(2400, NULL);
    assert(status().transport == PB_STOP && !status().sounding);
    /* fichier absent : erreur comptée une fois, pas de réessai en boucle */
    bench();
    pb_score_t *s = pb_score_acquire(&pb);
    s->voices_reserved = 1;
    add_clip(s, 1, "absent.wav", 0, 0, 0);
    pb_score_submit(&pb, s);
    transport(PB_PLAY, t_now, 0);
    run(48000, NULL);
    assert(status().load_errors == 1);
    /* révision ancienne ignorée */
    pb_cmd_t old = {.kind = PB_CMD_TRANSPORT, .rev = 1, .state = PB_STOP};
    pb_post(&pb, &old);
    run(240, NULL);
    assert(status().transport == PB_PLAY);
}

/* ---- Séquences -------------------------------------------------------- */
static pb_sequence_t g_seqs[PB_PLAYERS];
static pb_player_def_t g_seq_defs[PB_PLAYERS];

static pb_seq_op_t op_play(int file, float smin, float smax, float gmin, float gmax)
{
    pb_seq_op_t o = {.op = PB_OP_PLAY, .file = (int8_t)file, .a = smin, .b = smax, .c = gmin, .d = gmax};
    return o;
}
static pb_seq_op_t op_wait(float lo, float hi) { pb_seq_op_t o = {.op = PB_OP_WAIT, .a = lo, .b = hi}; return o; }

static void define_seq(int p, const pb_sequence_t *sq)
{
    g_seqs[p] = *sq;
    g_seq_defs[p] = (pb_player_def_t){.defined = true, .is_seq = true, .gain = 1.0f, .speed = 1.0f};
    while (!pb_players_submit(&pb, g_seq_defs, g_seqs))
        run(240, NULL);
    run(240, NULL);
}

static int count_onsets(const float *x, int n)
{
    int k = 0;
    for (int i = 1; i < n; ++i)
        if (x[i] != 0.0f && x[i - 1] == 0.0f)
            ++k;
    return k;
}

static void test_sequence_repeat_wait(void)
{
    bench();
    memset(g_seqs, 0, sizeof g_seqs);
    memset(g_seq_defs, 0, sizeof g_seq_defs);
    pb_sequence_t sq = {.n_files = 1, .seed = 7};
    snprintf(sq.files[0], PB_NAME, "short.wav");
    sq.ops[0] = (pb_seq_op_t){.op = PB_OP_REPEAT, .count = 3};
    sq.ops[1] = op_play(0, 1, 1, 1, 1);
    sq.ops[2] = op_wait(100, 100);
    sq.ops[3] = (pb_seq_op_t){.op = PB_OP_LOOP_END, .jump = 0};
    sq.ops[4] = (pb_seq_op_t){.op = PB_OP_END};
    sq.n_ops = 5;
    define_seq(0, &sq);
    press(0, PB_ACT_PRESS, 0, 1.0f);
    memset(out_buf, 0, sizeof out_buf);
    run(48000, out_buf);
    assert(count_onsets(out_buf, 48000) == 3); /* trois sons, puis la séquence s'arrête */
    assert(status().player_state[0] == PB_PLAYER_STOPPED);
}

static void run_choose(uint32_t seed, int mode, char out[16][32], int *n)
{
    bench();
    memset(g_seqs, 0, sizeof g_seqs);
    memset(g_seq_defs, 0, sizeof g_seq_defs);
    pb_sequence_t sq = {.n_files = 3, .seed = seed};
    snprintf(sq.files[0], PB_NAME, "a.wav");
    snprintf(sq.files[1], PB_NAME, "b.wav");
    snprintf(sq.files[2], PB_NAME, "c.wav");
    sq.ops[0] = (pb_seq_op_t){.op = PB_OP_REPEAT, .count = 12};
    sq.ops[1] = (pb_seq_op_t){.op = PB_OP_CHOOSE, .mode = (uint8_t)mode, .choices = 3, .choice = {0, 1, 2}};
    sq.ops[2] = op_play(-1, 1, 1, 1, 1);
    sq.ops[3] = op_wait(10, 60);
    sq.ops[4] = (pb_seq_op_t){.op = PB_OP_LOOP_END, .jump = 0};
    sq.n_ops = 5;
    define_seq(1, &sq);
    g_open_n = 0;
    press(1, PB_ACT_PRESS, 0, 1.0f);
    run(48000 * 2, NULL);
    *n = g_open_n;
    for (int i = 0; i < g_open_n && i < 16; ++i)
        snprintf(out[i], 32, "%s", g_open_log[i]);
}

static void test_sequence_choose_seed(void)
{
    char a[16][32], b[16][32], c[16][32];
    int na, nb, nc;
    run_choose(4127, PB_CHOOSE_RANDOM, a, &na);
    run_choose(4127, PB_CHOOSE_RANDOM, b, &nb);
    run_choose(99, PB_CHOOSE_RANDOM, c, &nc);
    assert(na == 12 && nb == 12);
    int same = 1, diff = 0;
    for (int i = 0; i < 12; ++i) {
        same &= strcmp(a[i], b[i]) == 0;
        diff |= strcmp(a[i], c[i]) != 0;
    }
    assert(same && diff); /* même graine, même déroulé ; autre graine, autre déroulé */
    run_choose(5, PB_CHOOSE_NOREPEAT, a, &na);
    for (int i = 1; i < na; ++i)
        assert(strcmp(a[i], a[i - 1]) != 0);
    run_choose(5, PB_CHOOSE_ORDER, a, &na);
    assert(!strcmp(a[0], "a.wav") && !strcmp(a[1], "b.wav") && !strcmp(a[2], "c.wav") && !strcmp(a[3], "a.wav"));
}

static void test_sequence_maybe_and_pause(void)
{
    bench();
    memset(g_seqs, 0, sizeof g_seqs);
    memset(g_seq_defs, 0, sizeof g_seq_defs);
    pb_sequence_t sq = {.n_files = 1, .seed = 3};
    snprintf(sq.files[0], PB_NAME, "short.wav");
    sq.ops[0] = (pb_seq_op_t){.op = PB_OP_MAYBE, .a = 0.0f, .jump = 2}; /* jamais */
    sq.ops[1] = op_play(0, 1, 1, 1, 1);
    sq.ops[2] = op_wait(200, 200);
    sq.ops[3] = op_play(0, 1, 1, 1, 1);
    sq.n_ops = 4;
    define_seq(2, &sq);
    press(2, PB_ACT_PRESS, 0, 1.0f);
    memset(out_buf, 0, sizeof out_buf);
    run(4800, out_buf);                 /* 100 ms : dans l'attente, rien ne joue */
    assert(count_onsets(out_buf, 4800) == 0);
    assert(status().player_state[2] == PB_PLAYER_PLAYING && status().player_step[2] == 0);
    transport(PB_PAUSE, 0, -1);         /* pause globale : l'attente se fige */
    run(48000, NULL);
    assert(status().player_state[2] == PB_PLAYER_PAUSED);
    transport(PB_PLAY, 0, 0);
    memset(out_buf, 0, sizeof out_buf);
    run(9600, out_buf);
    const int k = first_nonzero(out_buf, 9600);
    assert(k > 4000 && k < 6000); /* les 100 ms restantes de l'attente, puis le son */
    run(9600, NULL);
    assert(status().player_state[2] == PB_PLAYER_STOPPED); /* fin du programme */
}

static void test_matrix(void)
{
    bench();
    pb_score_t *s = pb_score_acquire(&pb);
    s->voices_reserved = 2;
    add_clip(s, 1, "const.wav", 0, 0, 0);
    s->clips[0].matrix = 1;                 /* voie 1 de la matrice */
    add_clip(s, 2, "const.wav", 0, 0, 0);   /* hors matrice */
    pb_score_submit(&pb, s);
    transport(PB_PLAY, t_now, 0);
    memset(out_buf, 0, sizeof out_buf);
    run(4800, out_buf);
    assert(fabsf(out_buf[4000] * 32768.0f - 2000.0f) < 0.5f); /* deux clips à 1000 */
    pb_cmd_t m = {.kind = PB_CMD_MATRIX, .matrix = {1.0f, 0.25f, 1.0f, 1.0f}};
    pb_post(&pb, &m);
    memset(out_buf, 0, sizeof out_buf);
    run(4800, out_buf);
    assert(fabsf(out_buf[4000] * 32768.0f - 1250.0f) < 0.5f); /* voie 1 à 0,25 en 25 ms, l'autre clip intact */
    pb_cmd_t bad = {.kind = PB_CMD_MATRIX, .matrix = {1.0f, -3.0f, 1.0f, 1.0f}}; /* valeur hors bornes : ignorée */
    pb_post(&pb, &bad);
    run(4800, out_buf);
    assert(fabsf(out_buf[4000] * 32768.0f - 1250.0f) < 0.5f);
}

int main(void)
{
    test_score_start_exact();
    test_pause_resume_continuity();
    test_hold_point();
    test_seek_and_catch_up();
    test_stop();
    test_player_modes();
    test_player_pause_and_group();
    test_reservation();
    test_synced_player_and_rate();
    test_hot_swap();
    test_servo_and_jump();
    test_v1_and_errors();
    test_sequence_repeat_wait();
    test_sequence_choose_seed();
    test_sequence_maybe_and_pause();
    test_matrix();
    printf("Moteur multi-voix : départ exact, pause/reprise, point d'arrêt, déplacement, rattrapage, arrêt, "
           "modes de lecteurs, groupes, réserve, départ synchronisé, fréquence, remplacement à chaud, "
           "asservissement, compatibilité v1, séquences (répétition, attente, hasard à graine, sans répétition, ordre, parfois, pause), matrice de gains OK\n");
    return 0;
}
