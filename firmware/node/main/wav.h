/*
 * Lecture d'en-tête WAV (RIFF) et décodage vers float stéréo entrelacé.
 * Formats : PCM entier 16 / 24 / 32 bits, float 32 bits, mono ou stéréo
 * (au-delà de 2 canaux : seuls les 2 premiers sont lus), y compris
 * WAVE_FORMAT_EXTENSIBLE. Code portable (testé sur le Mac).
 */
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

typedef struct {
    uint16_t format;      /* 1 = PCM, 3 = float (après résolution d'EXTENSIBLE) */
    uint16_t channels;
    uint32_t sample_rate;
    uint16_t bits;
    uint16_t block_align; /* octets par trame */
    uint32_t data_offset; /* position du premier échantillon dans le fichier */
    uint32_t data_bytes;
    uint32_t frames;
} wav_info_t;

/* 0 si OK, <0 sinon (-1 lecture, -2 pas un WAV, -3 format non supporté). */
int wav_parse(FILE *f, wav_info_t *out);

/* Décode `frames` trames de `src` vers `dst` (float stéréo entrelacé, ±1). */
void wav_decode(const wav_info_t *w, const uint8_t *src, size_t frames, float *dst);

/* Idem vers int16 stéréo entrelacé (mono dupliqué, 24/32 bits arrondis, float saturé). */
void wav_decode_i16(const wav_info_t *w, const uint8_t *src, size_t frames, int16_t *dst);
const char *wav_strerror(int err);
