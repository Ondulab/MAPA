/*
 * MAPA — Mobile and Performative Acousmonium
 * Shared protocol constants (firmware ESP-IDF + JUCE master app + tools).
 *
 * Plain C99, no dependencies. Keep in sync with protocol/PROTOCOL.md and
 * tools/mapa_cli.py.
 */
#ifndef MAPA_PROTOCOL_H
#define MAPA_PROTOCOL_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MAPA_PROTOCOL_VERSION 2 /* 2 : voix, lecteurs, partition (docs/SPEC_0.3.md) */

/* Console USB : UART0, 8N1, sans contrôle de flux ; lignes UTF-8 terminées par LF. */
#define MAPA_USB_PROTOCOL_VERSION 1
#define MAPA_USB_BAUD 115200
#define MAPA_USB_LINE_CAP 512

/* ---- Ports ------------------------------------------------------------- */
#define MAPA_PORT_NODE_CTRL   9000  /* OSC/UDP, node listens               */
#define MAPA_PORT_MASTER_CTRL 9001  /* OSC/UDP, master listens (broadcast) */
#define MAPA_PORT_STREAM      9100  /* binary UDP audio (live stream)      */
#define MAPA_PORT_HTTP        80    /* node HTTP server (files, OTA)       */

/* ---- OSC addresses: node -> master ------------------------------------- */
/* /mapa/hello  s:mac s:fw s:name s:color i:rssi i:bat_mv i:sd_free_mb
 *              i:state h:offset_us i:rtt_us s:default_file i:codec
 *              i:psram_kb i:proto i:fx_proto i:fx_caps
 *              [v2] i:voices i:http_port                 (1 Hz, broadcast)
 * Un maître lit les arguments par indice : un nœud v1 n'envoie pas les deux
 * derniers (voices 0 = moteur v1 à une piste, http_port 0 = 80). */
#define MAPA_HELLO_ARG_VOICES    16
#define MAPA_HELLO_ARG_HTTP_PORT 17
#define MAPA_OSC_HELLO      "/mapa/hello"
/* /mapa/sync/ping  h:t1 (node clock, us)                                    */
#define MAPA_OSC_SYNC_PING  "/mapa/sync/ping"
/* /mapa/meter  f:rms f:peak                                     (~20 Hz)    */
#define MAPA_OSC_METER      "/mapa/meter"
/* /mapa/key  i:key_index i:pressed                                          */
#define MAPA_OSC_KEY        "/mapa/key"
/* [v2] /mapa/voices  i:transport_rev i:trig_rev s:score_sha h:piece_pos_us
 *        i:hold i:free_voices i:refused  puis pour chaque lecteur
 *        0..MAPA_PLAYERS-1 : i:state h:pos_frames, puis pour chaque lecteur
 *        i:step (étape de séquence en cours, -1 sinon)               (10 Hz)
 *   state lecteur : 0 arrêté, 1 chargement, 2 lecture, 3 pause ; hold -1 = aucun */
#define MAPA_OSC_VOICES     "/mapa/voices"

/* ---- OSC addresses: master -> node ------------------------------------- */
/* /mapa/welcome  i:proto                    (reply to hello, sets master)  */
#define MAPA_OSC_WELCOME    "/mapa/welcome"
/* /mapa/sync/pong  h:t1 h:t2 h:t3   (t1 node clock, t2/t3 master clock)    */
#define MAPA_OSC_SYNC_PONG  "/mapa/sync/pong"
/* /mapa/play  i:track s:file h:t_start_master_us h:pos_smp i:loop
 *             (file "" = node default file)                                */
#define MAPA_OSC_PLAY       "/mapa/play"
/* /mapa/stop  h:t_master_us i:fade_ms     (t_master_us 0 = immediately)    */
#define MAPA_OSC_STOP       "/mapa/stop"
/* /mapa/gain  i:track f:gain_linear i:ramp_ms                               */
#define MAPA_OSC_GAIN       "/mapa/gain"
/* /mapa/identify  i:duration_ms                                             */
#define MAPA_OSC_IDENTIFY   "/mapa/identify"
/* /mapa/config  s:name s:color                                              */
#define MAPA_OSC_CONFIG     "/mapa/config"
/* /mapa/audio/out  i:pa i:route i:out_vol_db
 *   pa : ampli HP intégré 0/1 ; route : 0 = casque/ligne + HP, 1 = casque/ligne
 *   seul (LOUT1/ROUT1), 2 = HP seuls (LOUT2/ROUT2) ; out_vol_db : -45..+4 (0 = nominal) */
#define MAPA_OSC_AUDIO_OUT  "/mapa/audio/out"
/* FX v1: atomic configuration, 21 arguments; see mapa_fx.h / PROTOCOL.md.
 * state: i:revision f:limiter_gain i:render_max_us (10 Hz). */
#define MAPA_OSC_FX_SET     "/mapa/fx/set"
#define MAPA_OSC_FX_STATE   "/mapa/fx/state"
#define MAPA_FX_PROTOCOL_VERSION 2
#define MAPA_OSC_FX_HPF     "/mapa/fx/hpf"
/* /mapa/fx/eq  i:band f:freq f:gain_db f:q                                   */
#define MAPA_OSC_FX_EQ      "/mapa/fx/eq"
/* [v2] /mapa/transport  i:rev i:state h:t_master_us h:pos_us i:fade_ms
 *   État de transport, répété par le maître jusqu'à l'accusé (rev dans
 *   /mapa/voices). PLAY : la pièce est à pos_us à t_master_us (0 = maintenant).
 *   PAUSE : fondu de fade_ms à partir de t_master_us ; pos_us = position où
 *   l'horloge se fige, à la FIN du fondu (-1 = celle de l'oiseau). STOP : fondu
 *   puis retour au début. */
#define MAPA_OSC_TRANSPORT  "/mapa/transport"
/* [v2] /mapa/voice/trig  i:rev i:player i:action h:t_master_us f:gain
 *   Événement de lecteur (pad), répété 3 fois avec le même rev (appliqué une
 *   fois). t_master_us 0 = immédiat ; gain = multiplicateur (vélocité).      */
#define MAPA_OSC_VOICE_TRIG "/mapa/voice/trig"
/* [v2] /mapa/voice/set  i:player f:gain_linear f:speed i:ramp_ms  (speed 0 = inchangée) */
#define MAPA_OSC_VOICE_SET  "/mapa/voice/set"
/* [v2] /mapa/matrix  i:seq f:g0 f:g1 f:g2 f:g3  (spatialisation en direct, ~30 Hz)
 *   Gains des 4 voies de matrice ; un clip de partition porte « matrix »: 0..3.
 *   seq croissant (paquet plus ancien écarté) ; le dernier gain reste si le réseau décroche. */
#define MAPA_OSC_MATRIX     "/mapa/matrix"
#define MAPA_MATRIX 4

/* ---- Node state (hello i:state) --------------------------------------- */
typedef enum {
    MAPA_STATE_IDLE    = 0,
    MAPA_STATE_ARMED   = 1, /* play received, waiting for t_start */
    MAPA_STATE_PLAYING = 2,
    MAPA_STATE_ERROR   = 3,
    MAPA_STATE_PAUSED  = 4  /* v2 : transport en pause */
} mapa_state_t;

/* ---- Voix et lecteurs (v2) --------------------------------------------- */
#define MAPA_VOICES  4 /* voix simultanées par oiseau (provisoire, porte G0) */
#define MAPA_PLAYERS 8 /* emplacements de lecteurs définis par oiseau        */

typedef enum { MAPA_TRANSPORT_STOP = 0, MAPA_TRANSPORT_PLAY = 1, MAPA_TRANSPORT_PAUSE = 2 } mapa_transport_t;

typedef enum {
    MAPA_ACT_PRESS   = 0,
    MAPA_ACT_RELEASE = 1,
    MAPA_ACT_STOP    = 2,
    MAPA_ACT_PAUSE   = 3,
    MAPA_ACT_RESUME  = 4,
    MAPA_ACT_REWIND  = 5
} mapa_player_action_t;

/* HTTP : PUT/GET de la partition et des lecteurs (JSON, en-tête X-MAPA-SHA256) */
#define MAPA_HTTP_SCORE   "/score"
#define MAPA_HTTP_PLAYERS "/players"

/* ---- Codec (hello i:codec) -------------------------------------------- */
typedef enum {
    MAPA_CODEC_NONE   = 0,
    MAPA_CODEC_ES8388 = 1, /* I2C 0x10 */
    MAPA_CODEC_AC101  = 2  /* I2C 0x1A */
} mapa_codec_t;

/* ---- Timing ----------------------------------------------------------- */
#define MAPA_HELLO_PERIOD_MS      1000
#define MAPA_SYNC_PERIOD_MS       250
#define MAPA_NODE_TIMEOUT_MS      3500 /* master marks node offline        */
#define MAPA_DEFAULT_START_DELAY_MS 300

/* ---- Audio stream packet (UDP 9100, live input), little-endian; codec in mapa_stream.h */
#define MAPA_STREAM_MAGIC 0x4D415041u /* "MAPA" */

typedef enum {
    MAPA_FMT_PCM16    = 0,
    MAPA_FMT_IMAADPCM = 1,
    MAPA_FMT_OPUS     = 2
} mapa_stream_format_t;

#pragma pack(push, 1)
typedef struct {
    uint32_t magic;          /* MAPA_STREAM_MAGIC                         */
    uint32_t seq;            /* packet sequence number                    */
    int64_t  t_master_first; /* master time (us) of the first sample      */
    uint8_t  format;         /* mapa_stream_format_t                      */
    uint8_t  channels;       /* 1 in v1                                   */
    uint16_t n_samples;      /* samples per channel in payload            */
    uint32_t sample_rate;    /* Hz                                        */
} mapa_stream_header_t;
#pragma pack(pop)

#ifdef __cplusplus
}
#endif

#endif /* MAPA_PROTOCOL_H */
