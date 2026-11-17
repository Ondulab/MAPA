/*
 * MAPA — minimal OSC 1.0 codec (subset), shared by firmware and master app.
 *
 * Supported argument types: i (int32), h (int64), f (float32), s (string).
 * No allocation: the writer fills a caller buffer, the reader points into the
 * received buffer (strings are NUL-terminated in OSC, so they can be used
 * in place). Bundles are not supported (not needed by MAPA).
 */
#ifndef MAPA_OSC_H
#define MAPA_OSC_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MAPA_OSC_MAX_ARGS 32

typedef struct {
    char type; /* 'i' 'h' 'f' 's' */
    union {
        int32_t     i;
        int64_t     h;
        float       f;
        const char *s;
    } v;
} mapa_osc_arg_t;

typedef struct {
    const char    *address;
    const char    *types; /* without the leading ',' */
    int            argc;
    mapa_osc_arg_t argv[MAPA_OSC_MAX_ARGS];
} mapa_osc_msg_t;

/*
 * Build a message. `types` lists the argument types ("ihfs" ...). Variadic
 * arguments follow, matching the types:
 *   'i' -> int32_t (passed as int), 'h' -> int64_t, 'f' -> double (promoted
 *   float), 's' -> const char *.
 * Returns the encoded length, or -1 if `cap` is too small / bad type.
 */
int mapa_osc_build(uint8_t *buf, size_t cap, const char *address, const char *types, ...);

/* Same, from an array of arguments (types taken from argv[k].type). */
int mapa_osc_build_argv(uint8_t *buf, size_t cap, const char *address,
                        const mapa_osc_arg_t *argv, int argc);

/*
 * Parse a message in place. Returns 0 on success, -1 on malformed input.
 * The buffer must stay alive while `msg` is used.
 */
int mapa_osc_parse(const uint8_t *buf, size_t len, mapa_osc_msg_t *msg);

/* Convenience accessors with type coercion (i<->h<->f). Out of range -> def. */
int32_t     mapa_osc_get_i32(const mapa_osc_msg_t *m, int idx, int32_t def);
int64_t     mapa_osc_get_i64(const mapa_osc_msg_t *m, int idx, int64_t def);
float       mapa_osc_get_f32(const mapa_osc_msg_t *m, int idx, float def);
const char *mapa_osc_get_str(const mapa_osc_msg_t *m, int idx, const char *def);

#ifdef __cplusplus
}
#endif

#endif /* MAPA_OSC_H */
