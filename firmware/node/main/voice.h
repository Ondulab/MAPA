/*
 * Voix de lecture (plan 0.3, lot 1) : code portable, testé sur le Mac
 * (firmware/node/test/test_voice.c). Aucune dépendance ESP-IDF.
 *
 * Une voix = un producteur et un consommateur reliés par un anneau SPSC :
 *
 *  - voice_stream_t (tâche de lecture SD) : « met à plat » la région du
 *    fichier dans l'ordre de lecture, boucle comprise. À chaque passage de
 *    boucle, les `xfade` dernières trames avant loop_out sont mêlées aux
 *    `xfade` trames qui précèdent loop_in (fondu enchaîné linéaire) : la
 *    période de boucle reste exactement loop_out - loop_in, sans saut.
 *  - voice_t (tâche audio) : lit l'anneau à vitesse variable (interpolation
 *    linéaire, vitesse × correction de synchro), applique gain par rampe,
 *    fondus d'entrée et de fin, enveloppe de pause / reprise / relâchement,
 *    et additionne le résultat dans un bus stéréo float.
 *
 * Pendant un fondu de pause la lecture continue d'avancer ; une fois
 * l'enveloppe à zéro, plus rien n'est consommé : la reprise repart de la
 * trame exacte où la pause s'est achevée (aucune trame sautée ni rejouée).
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- Anneau SPSC : trames int16 stéréo entrelacées, dans l'ordre de lecture */
typedef struct {
    int16_t *buf;             /* cap * 2 échantillons                        */
    uint32_t cap;             /* capacité en trames                          */
    volatile uint32_t wr, rd; /* compteurs de trames croissants (modulo 2^32) */
    volatile bool eof;        /* le producteur a écrit la dernière trame      */
} voice_ring_t;

void voice_ring_init(voice_ring_t *r, int16_t *buf, uint32_t cap_frames);
void voice_ring_reset(voice_ring_t *r);
uint32_t voice_ring_used(const voice_ring_t *r);
uint32_t voice_ring_space(const voice_ring_t *r);

/* ---- Producteur ---------------------------------------------------------- */

/* Lit n trames du fichier à partir de `frame`, en int16 stéréo (mono dupliqué).
 * Retourne le nombre de trames lues ; moins que n = fin de fichier ou erreur. */
typedef int (*voice_read_fn)(void *ctx, uint32_t frame, int n, int16_t *dst_stereo);

typedef struct {
    uint32_t in, out;           /* trames du fichier, `out` exclu              */
    bool loop;
    uint32_t loop_in, loop_out; /* loop_out == 0 : boucle sur [in, out)        */
    uint32_t xfade;             /* trames de fondu enchaîné à la jonction      */
} voice_region_t;

typedef struct {
    voice_region_t reg;    /* région normalisée                               */
    uint32_t end;          /* fin d'un passage : loop_out (boucle) ou out     */
    uint32_t xf;           /* fondu enchaîné effectif                         */
    uint32_t cursor;       /* prochaine trame du fichier à produire           */
    bool done;             /* fin atteinte (sans boucle) ou erreur de lecture */
    bool error;
} voice_stream_t;

/* Normalise la région (bornes, boucle, fondu enchaîné réalisable).
 * Retourne false si la région est vide. */
bool voice_region_normalize(voice_region_t *reg);
/* Longueur à plat : trames jusqu'à la fin (sans boucle), UINT64_MAX avec boucle. */
uint64_t voice_region_length(const voice_region_t *reg);

/* Démarre le flux à la position `offset` (trames à plat depuis `in`). */
void voice_stream_start(voice_stream_t *s, const voice_region_t *reg, uint64_t offset);
/* Écrit au plus `max_frames` trames dans l'anneau (selon la place libre).
 * Retourne le nombre écrit ; positionne r->eof à la fin. */
int voice_stream_fill(voice_stream_t *s, voice_ring_t *r, voice_read_fn read, void *ctx, int max_frames);

/* ---- Consommateur -------------------------------------------------------- */
/* Courbes de fondu : linéaire, égale puissance (sinus), en S (cosinus). */
typedef enum { VOICE_CURVE_LINEAR = 0, VOICE_CURVE_POWER = 1, VOICE_CURVE_S = 2 } voice_curve_t;
float voice_curve(int curve, float x);

typedef enum {
    VOICE_IDLE = 0,
    VOICE_PLAYING,
    VOICE_PAUSED,
    VOICE_FINISHED,
} voice_state_t;

typedef struct {
    voice_ring_t *ring;
    voice_state_t state;
    double frac;          /* position fractionnaire après ring->rd, dans [0, 1) */
    uint64_t pos;         /* trames à plat consommées depuis le début            */
    uint64_t total;       /* longueur à plat (UINT64_MAX : boucle)               */
    float speed;
    float gain, gain_target, gain_step;
    float env, env_step;  /* enveloppe de pause / reprise / relâchement          */
    bool pausing, releasing;
    uint32_t fade_in, fade_out; /* en trames de sortie                         */
    uint8_t curve_in, curve_out;/* voice_curve_t                                 */
    uint64_t rendered;    /* trames de sortie rendues (pour le fondu d'entrée)   */
    uint32_t underruns;   /* blocs où l'anneau était vide avant la fin           */
} voice_t;

void voice_init(voice_t *v, voice_ring_t *ring);
/* Démarre la lecture : `pos` = position à plat déjà atteinte par le flux
 * (0 en général), `declick` = rampe d'attaque en trames (0 = aucune). */
void voice_begin(voice_t *v, uint64_t total, uint64_t pos, float gain, float speed,
                 uint32_t fade_in, uint32_t fade_out, uint32_t declick);
void voice_pause(voice_t *v, uint32_t ramp);
void voice_resume(voice_t *v, uint32_t ramp);
void voice_release(voice_t *v, uint32_t ramp);
void voice_set_gain(voice_t *v, float gain, uint32_t ramp);
void voice_set_speed(voice_t *v, float speed);
/* Additionne n trames dans `mix` (stéréo entrelacé, ±1.0). sync_ratio
 * multiplie la vitesse (asservissement de l'oiseau, 1.0 = neutre).
 * Retourne le nombre de trames effectivement produites. */
int voice_render(voice_t *v, float *mix, int n, double sync_ratio);
/* Position à plat courante (trames, partie fractionnaire comprise). */
double voice_position(const voice_t *v);
/* Saute jusqu'à `frames` trames déjà dans l'anneau (départ en retard).
 * Retourne le nombre sauté. */
uint32_t voice_skip(voice_t *v, uint32_t frames);

#ifdef __cplusplus
}
#endif
