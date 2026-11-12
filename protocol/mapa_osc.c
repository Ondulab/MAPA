/*
 * MAPA — minimal OSC 1.0 codec (subset). See mapa_osc.h.
 */
#include "mapa_osc.h"

#include <stdarg.h>
#include <string.h>

static size_t pad4(size_t n) { return (n + 3u) & ~(size_t)3u; }

static void put_u32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static uint32_t get_u32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

/* Write a NUL-terminated, 4-byte padded string. Returns new offset or 0. */
static size_t put_str(uint8_t *buf, size_t cap, size_t off, const char *s)
{
    size_t n = strlen(s) + 1u;
    size_t padded = pad4(n);
    if (off + padded > cap)
        return 0;
    memcpy(buf + off, s, n);
    memset(buf + off + n, 0, padded - n);
    return off + padded;
}

static int write_header(uint8_t *buf, size_t cap, const char *address, const char *types,
                        size_t *off)
{
    size_t o;
    size_t nt;
    if (!address || address[0] != '/')
        return -1;
    o = put_str(buf, cap, 0, address);
    if (!o)
        return -1;
    nt = strlen(types);
    {
        size_t padded = pad4(nt + 2u); /* ',' + types + NUL */
        if (o + padded > cap)
            return -1;
        buf[o] = ',';
        memcpy(buf + o + 1, types, nt);
        memset(buf + o + 1 + nt, 0, padded - nt - 1u);
        o += padded;
    }
    *off = o;
    return 0;
}

static int write_arg(uint8_t *buf, size_t cap, size_t *off, const mapa_osc_arg_t *a)
{
    size_t o = *off;
    switch (a->type) {
    case 'i':
        if (o + 4 > cap)
            return -1;
        put_u32(buf + o, (uint32_t)a->v.i);
        o += 4;
        break;
    case 'f': {
        uint32_t u;
        if (o + 4 > cap)
            return -1;
        memcpy(&u, &a->v.f, 4);
        put_u32(buf + o, u);
        o += 4;
        break;
    }
    case 'h': {
        uint64_t u = (uint64_t)a->v.h;
        if (o + 8 > cap)
            return -1;
        put_u32(buf + o, (uint32_t)(u >> 32));
        put_u32(buf + o + 4, (uint32_t)u);
        o += 8;
        break;
    }
    case 's':
        o = put_str(buf, cap, o, a->v.s ? a->v.s : "");
        if (!o)
            return -1;
        break;
    default:
        return -1;
    }
    *off = o;
    return 0;
}

int mapa_osc_build(uint8_t *buf, size_t cap, const char *address, const char *types, ...)
{
    size_t off = 0;
    va_list ap;
    const char *t;
    if (!types)
        types = "";
    if (write_header(buf, cap, address, types, &off) != 0)
        return -1;
    va_start(ap, types);
    for (t = types; *t; ++t) {
        mapa_osc_arg_t a;
        a.type = *t;
        switch (*t) {
        case 'i': a.v.i = (int32_t)va_arg(ap, int); break;
        case 'h': a.v.h = (int64_t)va_arg(ap, int64_t); break;
        case 'f': a.v.f = (float)va_arg(ap, double); break;
        case 's': a.v.s = va_arg(ap, const char *); break;
        default: va_end(ap); return -1;
        }
        if (write_arg(buf, cap, &off, &a) != 0) {
            va_end(ap);
            return -1;
        }
    }
    va_end(ap);
    return (int)off;
}

int mapa_osc_build_argv(uint8_t *buf, size_t cap, const char *address,
                        const mapa_osc_arg_t *argv, int argc)
{
    char types[MAPA_OSC_MAX_ARGS + 1];
    size_t off = 0;
    int k;
    if (argc < 0 || argc > MAPA_OSC_MAX_ARGS)
        return -1;
    for (k = 0; k < argc; ++k)
        types[k] = argv[k].type;
    types[argc] = '\0';
    if (write_header(buf, cap, address, types, &off) != 0)
        return -1;
    for (k = 0; k < argc; ++k)
        if (write_arg(buf, cap, &off, &argv[k]) != 0)
            return -1;
    return (int)off;
}

/* Returns offset after the padded string, or 0 if no NUL within bounds. */
static size_t skip_str(const uint8_t *buf, size_t len, size_t off)
{
    size_t k;
    for (k = off; k < len; ++k)
        if (buf[k] == 0)
            break;
    if (k >= len)
        return 0;
    k = pad4(k + 1u);
    return k <= len ? k : 0;
}

int mapa_osc_parse(const uint8_t *buf, size_t len, mapa_osc_msg_t *msg)
{
    size_t off;
    size_t toff;
    const char *t;
    if (!buf || len < 4 || (len & 3u) || buf[0] != '/')
        return -1;
    memset(msg, 0, sizeof(*msg));
    msg->address = (const char *)buf;
    off = skip_str(buf, len, 0);
    if (!off)
        return -1;
    if (off >= len) { /* no type tag: tolerated, zero args */
        msg->types = "";
        return 0;
    }
    if (buf[off] != ',')
        return -1;
    toff = off;
    off = skip_str(buf, len, off);
    if (!off)
        return -1;
    msg->types = (const char *)buf + toff + 1;
    for (t = msg->types; *t; ++t) {
        mapa_osc_arg_t *a;
        if (msg->argc >= MAPA_OSC_MAX_ARGS)
            return -1;
        a = &msg->argv[msg->argc];
        a->type = *t;
        switch (*t) {
        case 'i':
            if (off + 4 > len)
                return -1;
            a->v.i = (int32_t)get_u32(buf + off);
            off += 4;
            break;
        case 'f': {
            uint32_t u;
            if (off + 4 > len)
                return -1;
            u = get_u32(buf + off);
            memcpy(&a->v.f, &u, 4);
            off += 4;
            break;
        }
        case 'h':
            if (off + 8 > len)
                return -1;
            a->v.h = (int64_t)(((uint64_t)get_u32(buf + off) << 32) | get_u32(buf + off + 4));
            off += 8;
            break;
        case 's': {
            size_t next = skip_str(buf, len, off);
            if (!next)
                return -1;
            a->v.s = (const char *)buf + off;
            off = next;
            break;
        }
        default:
            return -1; /* unsupported type: reject the whole message */
        }
        msg->argc++;
    }
    return 0;
}

static const mapa_osc_arg_t *arg_at(const mapa_osc_msg_t *m, int idx)
{
    if (!m || idx < 0 || idx >= m->argc)
        return NULL;
    return &m->argv[idx];
}

int32_t mapa_osc_get_i32(const mapa_osc_msg_t *m, int idx, int32_t def)
{
    const mapa_osc_arg_t *a = arg_at(m, idx);
    if (!a)
        return def;
    switch (a->type) {
    case 'i': return a->v.i;
    case 'h': return (int32_t)a->v.h;
    case 'f': return (int32_t)a->v.f;
    default: return def;
    }
}

int64_t mapa_osc_get_i64(const mapa_osc_msg_t *m, int idx, int64_t def)
{
    const mapa_osc_arg_t *a = arg_at(m, idx);
    if (!a)
        return def;
    switch (a->type) {
    case 'i': return a->v.i;
    case 'h': return a->v.h;
    case 'f': return (int64_t)a->v.f;
    default: return def;
    }
}

float mapa_osc_get_f32(const mapa_osc_msg_t *m, int idx, float def)
{
    const mapa_osc_arg_t *a = arg_at(m, idx);
    if (!a)
        return def;
    switch (a->type) {
    case 'i': return (float)a->v.i;
    case 'h': return (float)a->v.h;
    case 'f': return a->v.f;
    default: return def;
    }
}

const char *mapa_osc_get_str(const mapa_osc_msg_t *m, int idx, const char *def)
{
    const mapa_osc_arg_t *a = arg_at(m, idx);
    return (a && a->type == 's') ? a->v.s : def;
}
