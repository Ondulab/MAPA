/*
 * Moteur de lecture multi-voix de l'oiseau (plan 0.3, lot 1 ; docs/SPEC_0.3.md).
 * Code portable, sans ESP-IDF : testé sur le Mac (firmware/node/test/test_playback.c).
 *
 * Deux côtés :
 *  - tâche audio : pb_render() rend un bloc dans un bus stéréo float. C'est elle
 *    qui possède l'état (transport, horloge de pièce, voix, lecteurs, partition)
 *    et applique les commandes, à l'échantillon près dans le bloc ;
 *  - tâche de lecture : pb_fill() ouvre les fichiers demandés et remplit les
 *    anneaux des voix (voice_stream_t), via des fonctions d'E/S fournies.
 * Les autres tâches (réseau, HTTP) passent par pb_post(), pb_score_acquire() /
 * pb_score_submit(), pb_players_submit() et pb_status(), protégés par le verrou
 * fourni.
 *
 * Horloge de pièce : position en trames à 48 kHz, ancrée par le dernier état de
 * transport (PLAY t0 p0). Elle avance de `ratio` par trame de sortie ; l'écart
 * avec la position attendue d'après le temps maître règle `ratio` (asservissement
 * PI, ±500 ppm), qui multiplie aussi la vitesse de chaque voix. Au-delà de
 * 20 ms d'écart : saut franc, les voix de la partition sont relancées.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "voice.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PB_RATE 48000
#define PB_VOICES 4
#define PB_PLAYERS 8
#define PB_HOLDS_MAX 32
#define PB_NAME 64
#define PB_START_FRAMES 4096     /* préchargement minimal avant un départ (85 ms) */
#define PB_LOOKAHEAD_US 400000   /* préparation des clips de la partition        */
#define PB_LATE_PREROLL_US 120000 /* clip déjà commencé : départ différé d'autant */
#define PB_DECLICK 480           /* 10 ms                                         */
#define PB_HARD_ERR_FRAMES 960   /* 20 ms : au-delà, saut franc                   */
#define PB_CMD_QUEUE 32
#define PB_DEFAULT_FILE "*"     /* nom réservé : fichier par défaut de la SD (v1) */

typedef enum { PB_STOP = 0, PB_PLAY = 1, PB_PAUSE = 2 } pb_transport_t;
typedef enum { PB_MODE_TOGGLE = 0, PB_MODE_RETRIGGER, PB_MODE_GATE, PB_MODE_ONESHOT } pb_mode_t;
typedef enum {
    PB_ACT_PRESS = 0,
    PB_ACT_RELEASE,
    PB_ACT_STOP,
    PB_ACT_PAUSE,
    PB_ACT_RESUME,
    PB_ACT_REWIND
} pb_action_t;
typedef enum { PB_PLAYER_STOPPED = 0, PB_PLAYER_LOADING, PB_PLAYER_PLAYING, PB_PLAYER_PAUSED } pb_player_state_t;

/* ---- Partition ------------------------------------------------------------ */
typedef struct {
    uint32_t id;
    char file[PB_NAME];
    int64_t at_us;      /* position dans la pièce                                */
    uint32_t in, len;   /* trames du fichier ; len 0 = jusqu'à la fin du fichier */
    bool loop;          /* boucle sans fin sur [in, in+len) (compatibilité v1)   */
    float speed, gain;  /* gain linéaire                                         */
    uint32_t fade_in_ms, fade_out_ms;
    uint8_t curve_in, curve_out; /* voice_curve_t */
    int8_t matrix;      /* voie de la matrice de gains (spatialisation en direct), -1 = aucune */
} pb_clip_t;

typedef struct {
    char sha[65];
    int voices_reserved;
    int n_clips, cap;
    pb_clip_t *clips;   /* tableau fourni par l'appelant (capacité `cap`) */
    int n_holds;
    int64_t holds_us[PB_HOLDS_MAX]; /* triés */
    int64_t end_us;
} pb_score_t;

/* ---- Séquences (plan 0.3, lot 4) ------------------------------------------
 * Programme en blocs compilé en instructions : JOUER (un fichier, ou le dernier
 * choisi, vitesse et gain tirés dans une plage ; attend la fin du son),
 * ATTENDRE (durée tirée dans une plage), CHOISIR (hasard, sans répéter le
 * dernier, dans l'ordre, pondéré), RÉPÉTER n fois ou sans fin, PARFOIS
 * (probabilité). Hasard à graine : une même graine rejoue le même déroulé. */
#define PB_SEQ_OPS 32
#define PB_SEQ_FILES 12
typedef enum { PB_OP_END = 0, PB_OP_PLAY, PB_OP_WAIT, PB_OP_CHOOSE, PB_OP_REPEAT, PB_OP_LOOP_END, PB_OP_MAYBE } pb_op_t;
typedef enum { PB_CHOOSE_RANDOM = 0, PB_CHOOSE_NOREPEAT, PB_CHOOSE_ORDER, PB_CHOOSE_WEIGHTED } pb_choose_t;

typedef struct {
    uint8_t op;
    uint8_t mode;        /* CHOOSE : pb_choose_t                                         */
    int8_t file;         /* PLAY : indice de fichier, -1 = le dernier choisi              */
    uint8_t choices;     /* CHOOSE : nombre d'éléments                                     */
    int16_t jump;        /* REPEAT, MAYBE : instruction après le bloc ; LOOP_END : le REPEAT */
    int16_t step;        /* numéro de l'étape dans l'éditeur (affichage)                   */
    uint32_t count;      /* REPEAT : 0 = sans fin                                         */
    float a, b;          /* PLAY : vitesse min/max ; WAIT : ms min/max ; MAYBE : probabilité */
    float c, d;          /* PLAY : gain min/max (linéaire)                                */
    uint32_t fade_in_ms, fade_out_ms;
    uint8_t choice[PB_SEQ_FILES];
    uint8_t weight[PB_SEQ_FILES];
} pb_seq_op_t;

typedef struct {
    int n_ops, n_files;
    uint32_t seed;       /* 0 = nouvelle graine à chaque départ */
    pb_seq_op_t ops[PB_SEQ_OPS];
    char files[PB_SEQ_FILES][PB_NAME];
} pb_sequence_t;

/* ---- Lecteurs ------------------------------------------------------------- */
typedef struct {
    bool defined;
    char file[PB_NAME];
    uint32_t in, out;   /* out 0 = fin du fichier */
    bool loop;
    uint32_t loop_in, loop_out, xfade_ms;
    float gain, speed;
    uint32_t fade_in_ms, fade_out_ms;
    pb_mode_t mode;
    bool synced;
    int group;          /* 0 = aucun */
    bool is_seq;        /* séquence : programme dans pb_t::seqs[slot], fichier ignoré */
    bool autostart;     /* lancé au démarrage de l'oiseau (installation autonome)     */
} pb_player_def_t;

typedef struct {
    bool running;
    int pc;
    uint32_t rng;
    int chosen;          /* dernier fichier choisi, -1 = aucun */
    int last_choice;     /* pour « sans répéter »               */
    int order_pos;
    uint64_t clock;      /* trames écoulées hors pause          */
    uint64_t wake;       /* fin de l'attente en cours           */
    bool waiting_voice;  /* un son joue, la séquence attend sa fin */
    uint32_t loops[PB_SEQ_OPS];
} pb_seq_rt_t;

/* ---- E/S et verrou fournis par la plateforme ------------------------------ */
typedef struct {
    void *ctx;
    /* Ouvre `name` ; frames = longueur, rate = fréquence. NULL si échec. */
    void *(*open)(void *ctx, const char *name, uint32_t *frames, uint32_t *rate);
    voice_read_fn read; /* appelé avec le handle rendu par open */
    void (*close)(void *handle);
} pb_io_t;

typedef struct {
    void *ctx;
    void (*lock)(void *ctx);
    void (*unlock)(void *ctx);
} pb_lock_t;

/* ---- Commandes ------------------------------------------------------------ */
typedef enum { PB_CMD_TRANSPORT = 0, PB_CMD_TRIG, PB_CMD_SET, PB_CMD_V1_PLAY, PB_CMD_MATRIX } pb_cmd_kind_t;
#define PB_MATRIX 4 /* voies de la matrice de gains */

typedef struct {
    pb_cmd_kind_t kind;
    int32_t rev;
    bool force;          /* compatibilité v1 : ignore la révision           */
    int64_t t_master;    /* 0 = immédiat                                     */
    /* transport */
    int state;
    int64_t pos_us;
    int fade_ms;
    /* lecteur */
    int player;
    int action;
    float gain;          /* trig : multiplicateur (vélocité) ; set : gain linéaire */
    float speed;
    int ramp_ms;
    /* v1 */
    char file[PB_NAME];
    bool loop;
    /* matrice */
    float matrix[PB_MATRIX];
} pb_cmd_t;

/* ---- État publié ---------------------------------------------------------- */
typedef struct {
    int32_t transport_rev, trig_rev;
    int transport;      /* pb_transport_t appliqué                            */
    bool armed;         /* PLAY reçu, date de départ pas encore atteinte      */
    int64_t piece_pos_us;
    int hold;           /* indice du point d'arrêt atteint, -1 sinon          */
    int free_voices;
    uint32_t refused;   /* déclenchements refusés faute de voix               */
    char score_sha[65];
    int score_clips;
    int player_state[PB_PLAYERS];
    int64_t player_pos[PB_PLAYERS]; /* trames du fichier                     */
    int player_step[PB_PLAYERS];    /* séquence : étape en cours, -1 sinon   */
    bool sounding;      /* au moins une voix active                           */
    uint32_t underruns, late_starts, sync_jumps, load_errors;
    float rate_ppm;
    int32_t last_err_frames;
} pb_status_t;

/* ---- Voix internes (exposées pour l'allocation statique) ------------------- */
typedef enum { PV_FREE = 0, PV_LOADING, PV_READY, PV_ACTIVE } pb_phase_t;
typedef enum { PV_OWN_NONE = 0, PV_OWN_CLIP, PV_OWN_PLAYER } pb_owner_t;

typedef struct {
    voice_t v;
    voice_ring_t ring;
    voice_stream_t stream; /* producteur */
    /* demande : écrite par la tâche audio avant d'incrémenter req_gen */
    char req_file[PB_NAME];
    voice_region_t req_region; /* out 0 = fin du fichier */
    uint64_t req_offset;
    uint32_t req_gen;
    /* réponse : écrite par le producteur avant ready_gen */
    uint32_t ready_gen;
    uint64_t ready_total;
    uint32_t ready_rate;
    bool ready_error;
    /* producteur */
    uint32_t prod_gen;
    void *handle;
    bool prod_active;
    /* tâche audio */
    pb_phase_t phase;
    pb_owner_t owner;
    uint32_t owner_id;     /* identifiant de clip ou indice de lecteur */
    double start_piece;    /* clip : position de pièce du départ        */
    int64_t start_t_master;/* lecteur synchronisé : date maître, 0 = dès que prêt */
    float gain, speed;
    uint32_t fade_in, fade_out;
    uint8_t curve_in, curve_out;
    int8_t matrix;         /* voie de matrice du clip, -1 = aucune */
    bool paused_by_transport;
} pb_voice_t;

typedef struct {
    bool active;
    int state;
    int64_t t_master;
    int64_t pos_us;
    int fade_ms;
} pb_pending_transport_t;

typedef struct {
    pb_lock_t lock;
    pb_voice_t voices[PB_VOICES];
    pb_player_def_t players[PB_PLAYERS];
    pb_player_def_t players_next[PB_PLAYERS];
    pb_sequence_t seqs[PB_PLAYERS], seqs_next[PB_PLAYERS]; /* séquences : hors des définitions (copies sans pile) */
    pb_seq_rt_t seq_rt[PB_PLAYERS];
    bool players_pending;
    int player_voice[PB_PLAYERS];   /* -1 = aucune */
    bool player_paused[PB_PLAYERS]; /* pause individuelle */
    /* partitions : deux tampons fournis + une partition v1 à un clip */
    pb_score_t *score_buf[2];
    pb_score_t *score;              /* active (peut être NULL)        */
    pb_score_t *score_next;         /* soumise, pas encore appliquée  */
    pb_score_t *score_writing;      /* prêtée à la tâche HTTP         */
    pb_score_t v1_score;
    pb_clip_t v1_clip;
    uint8_t *clip_done;             /* un drapeau par clip (capacité max des tampons) */
    int clip_done_cap;
    /* file de commandes */
    pb_cmd_t queue[PB_CMD_QUEUE];
    pb_cmd_t drained[PB_CMD_QUEUE]; /* copie de travail de drain() : hors de la pile de la tâche audio (6 Ko sur l'ESP32) */
    uint32_t q_wr, q_rd;
    /* transport */
    int transport;
    bool running;                   /* horloge de pièce en marche     */
    pb_pending_transport_t pending;
    int64_t anchor_t, anchor_pos_us;
    double piece_pos;               /* trames                         */
    bool freezing;                  /* fondu de pause en cours : l'horloge s'arrête à freeze_at */
    double freeze_at;
    double ratio, err_f, integ;
    int hold;
    int32_t transport_rev, trig_rev;
    float matrix[PB_MATRIX];        /* gains de la matrice (1 = neutre) */
    /* statistiques */
    uint32_t refused, late_starts, sync_jumps, load_errors, underruns;
    int32_t last_err;
    pb_status_t status;
} pb_t;

/* rings[i] : PB_VOICES tampons de ring_frames trames stéréo int16.
 * score_a/score_b : deux tampons de partition (clips fournis, même capacité).
 * clip_done : tableau d'au moins cette capacité. */
void pb_init(pb_t *pb, int16_t *rings[PB_VOICES], uint32_t ring_frames, pb_score_t *score_a, pb_score_t *score_b,
             uint8_t *clip_done, const pb_lock_t *lock);

/* Tâche audio : rend n trames (mix déjà à zéro, additionné). t_first_us = date
 * maître de la première trame du bloc. */
void pb_render(pb_t *pb, float *mix, int n, int64_t t_first_us);

/* Tâche de lecture : retourne true si du travail a été fait. */
bool pb_fill(pb_t *pb, const pb_io_t *io);

/* Autres tâches. */
bool pb_post(pb_t *pb, const pb_cmd_t *cmd);
pb_score_t *pb_score_acquire(pb_t *pb); /* tampon libre à remplir, NULL si occupé */
void pb_score_submit(pb_t *pb, pb_score_t *score);
void pb_score_release(pb_t *pb, pb_score_t *score); /* abandon sans soumettre */
/* Nouvelles définitions (séquences facultatives : NULL = aucune). Faux si les précédentes ne sont pas encore
 * appliquées (réessayer au bloc suivant) : rien n'est copié sur la pile de la tâche audio. */
bool pb_players_submit(pb_t *pb, const pb_player_def_t players[PB_PLAYERS], const pb_sequence_t *seqs);
void pb_status(pb_t *pb, pb_status_t *out);

/* Durée d'un clip en trames de pièce (INFINITY si boucle ou longueur inconnue). */
double pb_clip_duration(const pb_clip_t *c);

#ifdef __cplusplus
}
#endif
