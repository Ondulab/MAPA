#include "wav.h"

#include <string.h>

static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

int wav_parse(FILE *f, wav_info_t *out)
{
    uint8_t hdr[12];
    int have_fmt = 0;
    memset(out, 0, sizeof(*out));
    if (fseek(f, 0, SEEK_SET) != 0 || fread(hdr, 1, 12, f) != 12)
        return -1;
    if (memcmp(hdr, "RIFF", 4) != 0 || memcmp(hdr + 8, "WAVE", 4) != 0)
        return -2;

    for (;;) {
        uint8_t ch[8];
        long pos = ftell(f);
        if (fread(ch, 1, 8, f) != 8)
            return have_fmt ? -2 : -1; /* pas de chunk data */
        uint32_t size = le32(ch + 4);

        if (memcmp(ch, "fmt ", 4) == 0) {
            uint8_t fmt[40];
            size_t n = size < sizeof fmt ? size : sizeof fmt;
            if (n < 16 || fread(fmt, 1, n, f) != n)
                return -1;
            out->format = le16(fmt);
            out->channels = le16(fmt + 2);
            out->sample_rate = le32(fmt + 4);
            out->block_align = le16(fmt + 12);
            out->bits = le16(fmt + 14);
            if (out->format == 0xFFFE && n >= 26) /* EXTENSIBLE : sous-format dans le GUID */
                out->format = le16(fmt + 24);
            have_fmt = 1;
        } else if (memcmp(ch, "data", 4) == 0) {
            if (!have_fmt)
                return -2;
            out->data_offset = (uint32_t)pos + 8;
            out->data_bytes = size;
            break;
        }
        /* chunk suivant (taille paire) */
        if (fseek(f, pos + 8 + (long)size + (long)(size & 1u), SEEK_SET) != 0)
            return -1;
    }

    if (out->channels < 1 || out->sample_rate < 8000 || out->sample_rate > 192000 || out->block_align == 0)
        return -3;
    const int pcm_ok = out->format == 1 && (out->bits == 16 || out->bits == 24 || out->bits == 32);
    const int flt_ok = out->format == 3 && out->bits == 32;
    if (!pcm_ok && !flt_ok)
        return -3;
    if (out->block_align != out->channels * (out->bits / 8))
        return -3;

    /* data_bytes = 0 ou 0xFFFFFFFF (enregistreur interrompu) : jusqu'à la fin du fichier */
    long here = (long)out->data_offset;
    if (fseek(f, 0, SEEK_END) == 0) {
        long end = ftell(f);
        uint32_t avail = end > here ? (uint32_t)(end - here) : 0;
        if (out->data_bytes == 0 || out->data_bytes > avail)
            out->data_bytes = avail;
    }
    out->frames = out->data_bytes / out->block_align;
    fseek(f, here, SEEK_SET);
    return 0;
}

static float sample_at(const wav_info_t *w, const uint8_t *p)
{
    if (w->format == 3) {
        float v;
        uint32_t u = le32(p);
        memcpy(&v, &u, 4);
        return v;
    }
    switch (w->bits) {
    case 16:
        return (float)(int16_t)le16(p) * (1.0f / 32768.0f);
    case 24: {
        int32_t v = (int32_t)((uint32_t)p[0] << 8 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 24) >> 8;
        return (float)v * (1.0f / 8388608.0f);
    }
    default:
        return (float)(int32_t)le32(p) * (1.0f / 2147483648.0f);
    }
}

void wav_decode(const wav_info_t *w, const uint8_t *src, size_t frames, float *dst)
{
    const size_t bps = w->bits / 8u;
    for (size_t i = 0; i < frames; ++i) {
        const uint8_t *fr = src + i * w->block_align;
        float l = sample_at(w, fr);
        float r = w->channels >= 2 ? sample_at(w, fr + bps) : l;
        dst[2 * i] = l;
        dst[2 * i + 1] = r;
    }
}

static int16_t to_i16(float v)
{
    v *= 32768.0f;
    if (v > 32767.0f)
        return 32767;
    if (v < -32768.0f)
        return -32768;
    return (int16_t)(v < 0 ? v - 0.5f : v + 0.5f);
}

void wav_decode_i16(const wav_info_t *w, const uint8_t *src, size_t frames, int16_t *dst)
{
    const size_t bps = w->bits / 8u;
    for (size_t i = 0; i < frames; ++i) {
        const uint8_t *fr = src + i * w->block_align;
        if (w->format == 1 && w->bits == 16) { /* chemin direct, sans flottant */
            const int16_t l = (int16_t)(fr[0] | (fr[1] << 8));
            const int16_t r = w->channels >= 2 ? (int16_t)(fr[2] | (fr[3] << 8)) : l;
            dst[2 * i] = l;
            dst[2 * i + 1] = r;
            continue;
        }
        const float l = sample_at(w, fr);
        const float r = w->channels >= 2 ? sample_at(w, fr + bps) : l;
        dst[2 * i] = to_i16(l);
        dst[2 * i + 1] = to_i16(r);
    }
}

const char *wav_strerror(int err)
{
    switch (err) {
    case 0: return "ok";
    case -1: return "erreur de lecture";
    case -2: return "pas un fichier WAV";
    case -3: return "format WAV non supporté (PCM 16/24/32 ou float 32 attendus)";
    default: return "erreur inconnue";
    }
}
