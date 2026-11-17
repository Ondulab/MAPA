/* Test hôte du décodeur WAV : python3 gen_wavs.py <dir> puis ./test_wav <dir> */
#include "wav.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void check(const char *dir, const char *name, int ch, int rate, int bits, int fmt, unsigned frames)
{
    char path[512];
    snprintf(path, sizeof path, "%s/%s", dir, name);
    FILE *f = fopen(path, "rb");
    assert(f);
    wav_info_t w;
    int r = wav_parse(f, &w);
    printf("%-22s -> %s : %u Hz, %u can., %u bits, fmt %u, %u trames\n", name, wav_strerror(r), w.sample_rate,
           w.channels, w.bits, w.format, w.frames);
    assert(r == 0 && w.channels == ch && (int)w.sample_rate == rate && w.bits == bits && w.format == fmt);
    assert(w.frames == frames);
    /* première trame : rampe connue (0.5, -0.25) générée par gen_wavs.py */
    unsigned char raw[64];
    fseek(f, (long)w.data_offset, SEEK_SET);
    assert(fread(raw, 1, w.block_align, f) == w.block_align);
    float out[2];
    wav_decode(&w, raw, 1, out);
    assert(fabsf(out[0] - 0.5f) < 1e-3f);
    assert(fabsf(out[1] - (ch == 1 ? 0.5f : -0.25f)) < 1e-3f);
    int16_t i16[2];
    wav_decode_i16(&w, raw, 1, i16);
    assert(abs(i16[0] - 16384) <= 1);
    assert(abs(i16[1] - (ch == 1 ? 16384 : -8192)) <= 1);
    fclose(f);
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    check(argv[1], "m16_48k.wav", 1, 48000, 16, 1, 4800);
    check(argv[1], "s24_44k.wav", 2, 44100, 24, 1, 4410);
    check(argv[1], "sf32_48k_ext_list.wav", 2, 48000, 32, 3, 480);
    check(argv[1], "s32_48k.wav", 2, 48000, 32, 1, 100);

    char path[512];
    snprintf(path, sizeof path, "%s/not_a_wav.txt", argv[1]);
    FILE *f = fopen(path, "rb");
    wav_info_t w;
    assert(f && wav_parse(f, &w) == -2);
    fclose(f);
    printf("test_wav: OK\n");
    return 0;
}
