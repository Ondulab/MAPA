#include "score_json.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"

static int fail(char *err, size_t errlen, const char *fmt, ...)
{
    if (err && errlen) {
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(err, errlen, fmt, ap);
        va_end(ap);
    }
    return -1;
}

int pb_valid_file_name(const char *name)
{
    if (!name || !name[0] || name[0] == '.' || strlen(name) >= PB_NAME)
        return 0;
    for (const char *c = name; *c; ++c)
        if (*c == '/' || *c == '\\' || (unsigned char)*c < 0x20)
            return 0;
    return 1;
}

/* Nombre facultatif : défaut si absent, erreur si présent mais non numérique ou hors bornes. */
static int num(const cJSON *obj, const char *key, double def, double lo, double hi, double *out)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (!v) {
        *out = def;
        return 0;
    }
    if (!cJSON_IsNumber(v) || !isfinite(v->valuedouble) || v->valuedouble < lo || v->valuedouble > hi)
        return -1;
    *out = v->valuedouble;
    return 0;
}

static int boolean(const cJSON *obj, const char *key, int def, int *out)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (!v) {
        *out = def;
        return 0;
    }
    if (!cJSON_IsBool(v))
        return -1;
    *out = cJSON_IsTrue(v);
    return 0;
}

static int curve(const cJSON *obj, const char *key, uint8_t *out)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (!v) {
        *out = VOICE_CURVE_LINEAR;
        return 0;
    }
    if (!cJSON_IsString(v))
        return -1;
    if (!strcmp(v->valuestring, "lin"))
        *out = VOICE_CURVE_LINEAR;
    else if (!strcmp(v->valuestring, "power") || !strcmp(v->valuestring, "log"))
        *out = VOICE_CURVE_POWER;
    else if (!strcmp(v->valuestring, "s"))
        *out = VOICE_CURVE_S;
    else
        return -1;
    return 0;
}

static float db_to_gain(double db) { return db <= -80.0 ? 0.0f : (float)pow(10.0, db / 20.0); }

static cJSON *open_doc(const char *json, size_t len, const char *format, char *err, size_t errlen)
{
    cJSON *root = cJSON_ParseWithLength(json, len);
    if (!root) {
        fail(err, errlen, "JSON illisible");
        return NULL;
    }
    const cJSON *f = cJSON_GetObjectItemCaseSensitive(root, "format");
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(root, "version");
    if (!cJSON_IsString(f) || strcmp(f->valuestring, format) != 0 || !cJSON_IsNumber(v) || v->valueint != 1) {
        fail(err, errlen, "format attendu : %s version 1", format);
        cJSON_Delete(root);
        return NULL;
    }
    return root;
}

static int cmp_i64(const void *a, const void *b)
{
    const int64_t x = *(const int64_t *)a, y = *(const int64_t *)b;
    return (x > y) - (x < y);
}

int pb_score_parse(const char *json, size_t len, pb_score_t *out, int max_voices, char *err, size_t errlen)
{
    out->n_clips = out->n_holds = 0;
    cJSON *root = open_doc(json, len, "mapa-score", err, errlen);
    if (!root)
        return -1;
    int rc = -1;
    double d;
    out->n_clips = 0;
    out->n_holds = 0;
    if (num(root, "voices_reserved", 0, 0, max_voices, &d)) {
        fail(err, errlen, "voices_reserved : entre 0 et %d", max_voices);
        goto done;
    }
    out->voices_reserved = (int)d;
    if (num(root, "end_us", 0, 0, 9e15, &d)) {
        fail(err, errlen, "end_us invalide");
        goto done;
    }
    out->end_us = (int64_t)d;

    const cJSON *clips = cJSON_GetObjectItemCaseSensitive(root, "clips");
    if (clips && !cJSON_IsArray(clips)) {
        fail(err, errlen, "clips : tableau attendu");
        goto done;
    }
    const cJSON *c;
    cJSON_ArrayForEach(c, clips)
    {
        const int k = out->n_clips;
        if (k >= out->cap) {
            fail(err, errlen, "trop de clips (maximum %d)", out->cap);
            goto done;
        }
        pb_clip_t *clip = &out->clips[k];
        memset(clip, 0, sizeof *clip);
        const cJSON *file = cJSON_GetObjectItemCaseSensitive(c, "file");
        if (!cJSON_IsObject(c) || !cJSON_IsString(file) || !pb_valid_file_name(file->valuestring)) {
            fail(err, errlen, "clip %d : nom de fichier invalide", k);
            goto done;
        }
        snprintf(clip->file, PB_NAME, "%s", file->valuestring);
        double id, at, in, ln, sp, gdb, fi, fo, mx;
        int loop;
        if (num(c, "id", -1, 0, 4294967295.0, &id) || id < 0 || num(c, "at_us", -1, 0, 9e15, &at) || at < 0 ||
            num(c, "in", 0, 0, 4294967295.0, &in) || num(c, "len", 0, 0, 4294967295.0, &ln) ||
            num(c, "speed", 1, 0.25, 2.0, &sp) || num(c, "gain_db", 0, -80, 12, &gdb) ||
            num(c, "fade_in_ms", 0, 0, 600000, &fi) || num(c, "fade_out_ms", 0, 0, 600000, &fo) ||
            boolean(c, "loop", 0, &loop) || curve(c, "curve_in", &clip->curve_in) ||
            curve(c, "curve_out", &clip->curve_out) || num(c, "matrix", -1, -1, PB_MATRIX - 1, &mx)) {
            fail(err, errlen, "clip %d (%s) : valeur absente ou hors bornes", k, clip->file);
            goto done;
        }
        clip->id = (uint32_t)id;
        for (int j = 0; j < k; ++j)
            if (out->clips[j].id == clip->id) {
                fail(err, errlen, "clip %d : identifiant %u en double", k, (unsigned)clip->id);
                goto done;
            }
        clip->at_us = (int64_t)at;
        clip->in = (uint32_t)in;
        clip->len = (uint32_t)ln;
        clip->loop = loop;
        clip->speed = (float)sp;
        clip->gain = db_to_gain(gdb);
        clip->fade_in_ms = (uint32_t)fi;
        clip->fade_out_ms = (uint32_t)fo;
        clip->matrix = (int8_t)mx;
        out->n_clips++;
    }

    const cJSON *holds = cJSON_GetObjectItemCaseSensitive(root, "holds");
    if (holds && !cJSON_IsArray(holds)) {
        fail(err, errlen, "holds : tableau attendu");
        goto done;
    }
    const cJSON *h;
    cJSON_ArrayForEach(h, holds)
    {
        if (out->n_holds >= PB_HOLDS_MAX) {
            fail(err, errlen, "trop de points d'arrêt (maximum %d)", PB_HOLDS_MAX);
            goto done;
        }
        double at;
        if (!cJSON_IsObject(h) || num(h, "at_us", -1, 0, 9e15, &at) || at < 0) {
            fail(err, errlen, "point d'arrêt %d : at_us invalide", out->n_holds);
            goto done;
        }
        out->holds_us[out->n_holds++] = (int64_t)at;
    }
    qsort(out->holds_us, (size_t)out->n_holds, sizeof out->holds_us[0], cmp_i64);
    rc = 0;
done:
    cJSON_Delete(root);
    if (rc)
        out->n_clips = out->n_holds = 0;
    return rc;
}

/* ---- Séquences : arbre de blocs JSON -> instructions -------------------- */
static int range(const cJSON *obj, const char *key, double def, double lo, double hi, float *a, float *b)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (!v) {
        *a = *b = (float)def;
        return 0;
    }
    if (cJSON_IsNumber(v)) {
        if (!isfinite(v->valuedouble) || v->valuedouble < lo || v->valuedouble > hi) return -1;
        *a = *b = (float)v->valuedouble;
        return 0;
    }
    if (!cJSON_IsArray(v) || cJSON_GetArraySize(v) != 2) return -1;
    const cJSON *x = cJSON_GetArrayItem(v, 0), *y = cJSON_GetArrayItem(v, 1);
    if (!cJSON_IsNumber(x) || !cJSON_IsNumber(y) || !isfinite(x->valuedouble) || !isfinite(y->valuedouble) ||
        x->valuedouble < lo || y->valuedouble > hi || x->valuedouble > y->valuedouble)
        return -1;
    *a = (float)x->valuedouble;
    *b = (float)y->valuedouble;
    return 0;
}

static int seq_file(pb_sequence_t *sq, const char *name)
{
    if (!pb_valid_file_name(name)) return -1;
    for (int i = 0; i < sq->n_files; ++i)
        if (!strcmp(sq->files[i], name)) return i;
    if (sq->n_files >= PB_SEQ_FILES) return -2;
    snprintf(sq->files[sq->n_files], PB_NAME, "%s", name);
    return sq->n_files++;
}

static pb_seq_op_t *seq_emit(pb_sequence_t *sq)
{
    if (sq->n_ops >= PB_SEQ_OPS - 1) return NULL; /* place gardée pour END */
    pb_seq_op_t *o = &sq->ops[sq->n_ops++];
    memset(o, 0, sizeof *o);
    return o;
}

static int seq_compile(const cJSON *steps, pb_sequence_t *sq, int *step, int depth, char *err, size_t errlen)
{
    if (!cJSON_IsArray(steps)) return fail(err, errlen, "séquence : liste d'étapes attendue");
    if (depth > 6) return fail(err, errlen, "séquence : blocs imbriqués trop profondément");
    const cJSON *st;
    cJSON_ArrayForEach(st, steps)
    {
        const int id = (*step)++;
        const cJSON *opv = cJSON_GetObjectItemCaseSensitive(st, "op");
        if (!cJSON_IsObject(st) || !cJSON_IsString(opv)) return fail(err, errlen, "séquence, étape %d : « op » attendu", id + 1);
        const char *op = opv->valuestring;
        pb_seq_op_t *o = seq_emit(sq);
        if (!o) return fail(err, errlen, "séquence : trop d'étapes (maximum %d)", PB_SEQ_OPS - 1);
        o->step = (int16_t)id;
        if (!strcmp(op, "play")) {
            o->op = PB_OP_PLAY;
            const cJSON *f = cJSON_GetObjectItemCaseSensitive(st, "file");
            o->file = -1;
            if (cJSON_IsString(f) && f->valuestring[0]) {
                const int k = seq_file(sq, f->valuestring);
                if (k < 0) return fail(err, errlen, "séquence, étape %d : fichier invalide ou plus de %d fichiers", id + 1, PB_SEQ_FILES);
                o->file = (int8_t)k;
            }
            float g0, g1;
            double fi, fo;
            if (range(st, "speed", 1, 0.25, 2.0, &o->a, &o->b) || range(st, "gain_db", 0, -80, 12, &g0, &g1) ||
                num(st, "fade_in_ms", 0, 0, 600000, &fi) || num(st, "fade_out_ms", 0, 0, 600000, &fo))
                return fail(err, errlen, "séquence, étape %d (jouer) : valeur hors bornes", id + 1);
            o->c = db_to_gain(g0);
            o->d = db_to_gain(g1);
            o->fade_in_ms = (uint32_t)fi;
            o->fade_out_ms = (uint32_t)fo;
        } else if (!strcmp(op, "wait")) {
            o->op = PB_OP_WAIT;
            if (range(st, "ms", 1000, 0, 86400000.0, &o->a, &o->b))
                return fail(err, errlen, "séquence, étape %d (attendre) : durée hors bornes", id + 1);
        } else if (!strcmp(op, "choose")) {
            o->op = PB_OP_CHOOSE;
            const cJSON *mode = cJSON_GetObjectItemCaseSensitive(st, "mode");
            const char *m = cJSON_IsString(mode) ? mode->valuestring : "random";
            o->mode = !strcmp(m, "norepeat") ? PB_CHOOSE_NOREPEAT : !strcmp(m, "order") ? PB_CHOOSE_ORDER
                    : !strcmp(m, "weighted") ? PB_CHOOSE_WEIGHTED : PB_CHOOSE_RANDOM;
            if (mode && strcmp(m, "random") && o->mode == PB_CHOOSE_RANDOM)
                return fail(err, errlen, "séquence, étape %d (choisir) : mode « %s » inconnu", id + 1, m);
            const cJSON *files = cJSON_GetObjectItemCaseSensitive(st, "files");
            const cJSON *weights = cJSON_GetObjectItemCaseSensitive(st, "weights");
            if (!cJSON_IsArray(files) || cJSON_GetArraySize(files) < 1 || cJSON_GetArraySize(files) > PB_SEQ_FILES)
                return fail(err, errlen, "séquence, étape %d (choisir) : 1 à %d fichiers", id + 1, PB_SEQ_FILES);
            const cJSON *f;
            cJSON_ArrayForEach(f, files)
            {
                const int k = cJSON_IsString(f) ? seq_file(sq, f->valuestring) : -1;
                if (k < 0) return fail(err, errlen, "séquence, étape %d (choisir) : fichier invalide", id + 1);
                const cJSON *w = cJSON_IsArray(weights) ? cJSON_GetArrayItem(weights, o->choices) : NULL;
                o->weight[o->choices] = (uint8_t)(cJSON_IsNumber(w) ? (w->valuedouble < 1 ? 1 : w->valuedouble > 100 ? 100 : w->valuedouble) : 1);
                o->choice[o->choices++] = (uint8_t)k;
            }
        } else if (!strcmp(op, "repeat") || !strcmp(op, "maybe")) {
            const bool repeat = !strcmp(op, "repeat");
            const int head = sq->n_ops - 1;
            double v;
            if (repeat ? num(st, "count", 0, 0, 1000000, &v) : num(st, "p", 0.5, 0, 1, &v))
                return fail(err, errlen, "séquence, étape %d : valeur hors bornes", id + 1);
            o->op = repeat ? PB_OP_REPEAT : PB_OP_MAYBE;
            if (repeat) o->count = (uint32_t)v; else o->a = (float)v;
            if (seq_compile(cJSON_GetObjectItemCaseSensitive(st, "body"), sq, step, depth + 1, err, errlen)) return -1;
            if (repeat) {
                pb_seq_op_t *end = seq_emit(sq);
                if (!end) return fail(err, errlen, "séquence : trop d'étapes (maximum %d)", PB_SEQ_OPS - 1);
                end->op = PB_OP_LOOP_END;
                end->jump = (int16_t)head;
                end->step = (int16_t)id;
            }
            sq->ops[head].jump = (int16_t)sq->n_ops; /* instruction après le bloc */
        } else {
            return fail(err, errlen, "séquence, étape %d : « %s » inconnu", id + 1, op);
        }
    }
    return 0;
}

int pb_players_parse(const char *json, size_t len, pb_player_def_t out[PB_PLAYERS], pb_sequence_t *seqs, char *err,
                     size_t errlen)
{
    cJSON *root = open_doc(json, len, "mapa-players", err, errlen);
    if (!root)
        return -1;
    int rc = -1;
    pb_player_def_t defs[PB_PLAYERS];
    memset(defs, 0, sizeof defs);
    const cJSON *players = cJSON_GetObjectItemCaseSensitive(root, "players");
    if (!cJSON_IsArray(players)) {
        fail(err, errlen, "players : tableau attendu");
        goto done;
    }
    const cJSON *p;
    cJSON_ArrayForEach(p, players)
    {
        double slot, in, outf, li, lo, xf, gdb, sp, fi, fo, group;
        int loop;
        if (!cJSON_IsObject(p) || num(p, "slot", -1, 0, PB_PLAYERS - 1, &slot) || slot < 0) {
            fail(err, errlen, "lecteur : slot entre 0 et %d", PB_PLAYERS - 1);
            goto done;
        }
        pb_player_def_t *d = &defs[(int)slot];
        if (d->defined) {
            fail(err, errlen, "lecteur %d défini deux fois", (int)slot);
            goto done;
        }
        const cJSON *file = cJSON_GetObjectItemCaseSensitive(p, "file");
        const cJSON *mode = cJSON_GetObjectItemCaseSensitive(p, "mode");
        const cJSON *start = cJSON_GetObjectItemCaseSensitive(p, "start");
        const cJSON *seq = cJSON_GetObjectItemCaseSensitive(p, "sequence");
        if (seq) {
            if (!seqs) {
                fail(err, errlen, "lecteur %d : séquences non prises en charge ici", (int)slot);
                goto done;
            }
            pb_sequence_t *sq = &seqs[(int)slot];
            memset(sq, 0, sizeof *sq);
            double seed;
            int step = 0;
            if (!cJSON_IsObject(seq) || num(seq, "seed", 0, 0, 4294967295.0, &seed)) {
                fail(err, errlen, "lecteur %d : séquence invalide", (int)slot);
                goto done;
            }
            sq->seed = (uint32_t)seed;
            if (seq_compile(cJSON_GetObjectItemCaseSensitive(seq, "steps"), sq, &step, 0, err, errlen))
                goto done;
            sq->ops[sq->n_ops++].op = PB_OP_END;
            d->is_seq = true;
        } else if (!cJSON_IsString(file) || !pb_valid_file_name(file->valuestring)) {
            fail(err, errlen, "lecteur %d : nom de fichier invalide", (int)slot);
            goto done;
        }
        if (num(p, "in", 0, 0, 4294967295.0, &in) || num(p, "out", 0, 0, 4294967295.0, &outf) ||
            num(p, "loop_in", 0, 0, 4294967295.0, &li) || num(p, "loop_out", 0, 0, 4294967295.0, &lo) ||
            num(p, "xfade_ms", 0, 0, 2000, &xf) || num(p, "gain_db", -6, -80, 12, &gdb) ||
            num(p, "speed", 1, 0.25, 2.0, &sp) || num(p, "fade_in_ms", 0, 0, 600000, &fi) ||
            num(p, "fade_out_ms", 0, 0, 600000, &fo) || num(p, "group", 0, 0, PB_PLAYERS, &group) ||
            boolean(p, "loop", 0, &loop) || (outf > 0 && outf <= in)) {
            fail(err, errlen, "lecteur %d : valeur hors bornes", (int)slot);
            goto done;
        }
        d->mode = PB_MODE_TOGGLE;
        if (mode) {
            if (!cJSON_IsString(mode)) {
                fail(err, errlen, "lecteur %d : mode invalide", (int)slot);
                goto done;
            }
            if (!strcmp(mode->valuestring, "toggle"))
                d->mode = PB_MODE_TOGGLE;
            else if (!strcmp(mode->valuestring, "retrigger"))
                d->mode = PB_MODE_RETRIGGER;
            else if (!strcmp(mode->valuestring, "gate"))
                d->mode = PB_MODE_GATE;
            else if (!strcmp(mode->valuestring, "oneshot"))
                d->mode = PB_MODE_ONESHOT;
            else {
                fail(err, errlen, "lecteur %d : mode « %s » inconnu", (int)slot, mode->valuestring);
                goto done;
            }
        }
        if (start && (!cJSON_IsString(start) ||
                      (strcmp(start->valuestring, "immediate") && strcmp(start->valuestring, "synced")))) {
            fail(err, errlen, "lecteur %d : start = immediate ou synced", (int)slot);
            goto done;
        }
        int autostart;
        if (boolean(p, "autostart", 0, &autostart)) {
            fail(err, errlen, "lecteur %d : autostart doit être vrai ou faux", (int)slot);
            goto done;
        }
        d->defined = true;
        d->autostart = autostart;
        snprintf(d->file, PB_NAME, "%s", cJSON_IsString(file) ? file->valuestring : "");
        d->in = (uint32_t)in;
        d->out = (uint32_t)outf;
        d->loop = loop;
        d->loop_in = (uint32_t)li;
        d->loop_out = (uint32_t)lo;
        d->xfade_ms = (uint32_t)xf;
        d->gain = db_to_gain(gdb);
        d->speed = (float)sp;
        d->fade_in_ms = (uint32_t)fi;
        d->fade_out_ms = (uint32_t)fo;
        d->synced = start && !strcmp(start->valuestring, "synced");
        d->group = (int)group;
    }
    memcpy(out, defs, sizeof defs);
    rc = 0;
done:
    cJSON_Delete(root);
    return rc;
}
