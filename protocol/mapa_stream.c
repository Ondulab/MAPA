#include "mapa_stream.h"

#include <string.h>

static const int16_t STEP[89] = {
    7,     8,     9,     10,    11,    12,    13,    14,    16,    17,    19,    21,    23,    25,    28,    31,
    34,    37,    41,    45,    50,    55,    60,    66,    73,    80,    88,    97,    107,   118,   130,   143,
    157,   173,   190,   209,   230,   253,   279,   307,   337,   371,   408,   449,   494,   544,   598,   658,
    724,   796,   876,   963,   1060,  1166,  1282,  1411,  1552,  1707,  1878,  2066,  2272,  2499,  2749,  3024,
    3327,  3660,  4026,  4428,  4871,  5358,  5894,  6484,  7132,  7845,  8630,  9493,  10442, 11487, 12635, 13899,
    15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767};
static const int8_t INDEX[16] = {-1, -1, -1, -1, 2, 4, 6, 8, -1, -1, -1, -1, 2, 4, 6, 8};

static int clamp16(int v) { return v > 32767 ? 32767 : v < -32768 ? -32768 : v; }

static uint8_t encode_one(mapa_adpcm_state_t *st, int16_t sample)
{
    const int step = STEP[st->index];
    int diff = sample - st->predictor;
    uint8_t code = 0;
    if (diff < 0) {
        code = 8;
        diff = -diff;
    }
    int delta = step >> 3;
    if (diff >= step) { code |= 4; diff -= step; delta += step; }
    if (diff >= step >> 1) { code |= 2; diff -= step >> 1; delta += step >> 1; }
    if (diff >= step >> 2) { code |= 1; delta += step >> 2; }
    st->predictor = (int16_t)clamp16(st->predictor + ((code & 8) ? -delta : delta));
    int idx = st->index + INDEX[code];
    st->index = (uint8_t)(idx < 0 ? 0 : idx > 88 ? 88 : idx);
    return code;
}

static int16_t decode_one(mapa_adpcm_state_t *st, uint8_t code)
{
    const int step = STEP[st->index];
    int delta = step >> 3;
    if (code & 4) delta += step;
    if (code & 2) delta += step >> 1;
    if (code & 1) delta += step >> 2;
    st->predictor = (int16_t)clamp16(st->predictor + ((code & 8) ? -delta : delta));
    int idx = st->index + INDEX[code & 15];
    st->index = (uint8_t)(idx < 0 ? 0 : idx > 88 ? 88 : idx);
    return st->predictor;
}

void mapa_adpcm_encode(mapa_adpcm_state_t *st, const int16_t *in, int n, uint8_t *out)
{
    for (int i = 0; i + 1 < n; i += 2) {
        const uint8_t lo = encode_one(st, in[i]), hi = encode_one(st, in[i + 1]);
        out[i / 2] = (uint8_t)(lo | (hi << 4));
    }
}

void mapa_adpcm_decode(mapa_adpcm_state_t *st, const uint8_t *in, int n, int16_t *out)
{
    for (int i = 0; i + 1 < n; i += 2) {
        out[i] = decode_one(st, in[i / 2] & 15);
        out[i + 1] = decode_one(st, in[i / 2] >> 4);
    }
}

size_t mapa_stream_build(uint8_t *buf, size_t cap, uint32_t seq, int64_t t_master_first, uint8_t format,
                         const int16_t *pcm, int n, mapa_adpcm_state_t *st)
{
    if (n <= 0 || n > 4 * MAPA_STREAM_FRAMES || (n & 1)) return 0;
    const size_t payload = format == MAPA_FMT_IMAADPCM ? 4 + (size_t)n / 2 : 2 * (size_t)n;
    if (cap < sizeof(mapa_stream_header_t) + payload) return 0;
    mapa_stream_header_t h = {.magic = MAPA_STREAM_MAGIC, .seq = seq, .t_master_first = t_master_first,
                              .format = format, .channels = 1, .n_samples = (uint16_t)n, .sample_rate = 48000};
    memcpy(buf, &h, sizeof h); /* petit-boutiste sur le Mac (arm64) et l'ESP32 */
    uint8_t *p = buf + sizeof h;
    if (format == MAPA_FMT_IMAADPCM) {
        memcpy(p, &st->predictor, 2);
        p[2] = st->index;
        p[3] = 0;
        mapa_adpcm_encode(st, pcm, n, p + 4);
    } else {
        memcpy(p, pcm, 2 * (size_t)n);
    }
    return sizeof h + payload;
}

int mapa_stream_parse(const uint8_t *buf, size_t len, mapa_stream_header_t *hdr, int16_t *pcm, int cap)
{
    if (len < sizeof *hdr) return -1;
    memcpy(hdr, buf, sizeof *hdr);
    if (hdr->magic != MAPA_STREAM_MAGIC || hdr->channels != 1 || hdr->sample_rate != 48000 || hdr->n_samples == 0 ||
        hdr->n_samples > cap || (hdr->n_samples & 1))
        return -1;
    const uint8_t *p = buf + sizeof *hdr;
    const size_t rest = len - sizeof *hdr;
    if (hdr->format == MAPA_FMT_IMAADPCM) {
        if (rest < 4 + (size_t)hdr->n_samples / 2) return -1;
        mapa_adpcm_state_t st;
        memcpy(&st.predictor, p, 2);
        st.index = p[2] > 88 ? 88 : p[2];
        mapa_adpcm_decode(&st, p + 4, hdr->n_samples, pcm);
    } else if (hdr->format == MAPA_FMT_PCM16) {
        if (rest < 2 * (size_t)hdr->n_samples) return -1;
        memcpy(pcm, p, 2 * (size_t)hdr->n_samples);
    } else {
        return -1;
    }
    return hdr->n_samples;
}
