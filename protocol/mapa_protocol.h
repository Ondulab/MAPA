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

#define MAPA_PROTOCOL_VERSION 1

/* Console USB : UART0, 8N1, sans contrôle de flux ; lignes UTF-8 terminées par LF. */
#define MAPA_USB_PROTOCOL_VERSION 1
#define MAPA_USB_BAUD 115200
#define MAPA_USB_LINE_CAP 512

/* ---- Ports ------------------------------------------------------------- */
#define MAPA_PORT_NODE_CTRL   9000  /* OSC/UDP, node listens               */
#define MAPA_PORT_MASTER_CTRL 9001  /* OSC/UDP, master listens (broadcast) */
#define MAPA_PORT_STREAM      9100  /* binary UDP audio (mode 3)           */
#define MAPA_PORT_HTTP        80    /* node HTTP server (files, OTA)       */

/* ---- OSC addresses: node -> master ------------------------------------- */
/* /mapa/hello  s:mac s:fw s:name s:color i:rssi i:bat_mv i:sd_free_mb
 *              i:state h:offset_us i:rtt_us s:default_file i:codec
 *              i:psram_kb i:proto i:fx_proto i:fx_caps   (1 Hz, broadcast)  */
#define MAPA_OSC_HELLO      "/mapa/hello"
/* /mapa/sync/ping  h:t1 (node clock, us)                                    */
#define MAPA_OSC_SYNC_PING  "/mapa/sync/ping"
/* /mapa/meter  f:rms f:peak                                     (~20 Hz)    */
#define MAPA_OSC_METER      "/mapa/meter"
/* /mapa/key  i:key_index i:pressed                                          */
#define MAPA_OSC_KEY        "/mapa/key"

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
/* /mapa/matrix  f:g0 ... f:gK                                   (mode 2)    */
#define MAPA_OSC_MATRIX     "/mapa/matrix"

/* ---- Node state (hello i:state) --------------------------------------- */
typedef enum {
    MAPA_STATE_IDLE    = 0,
    MAPA_STATE_ARMED   = 1, /* play received, waiting for t_start */
    MAPA_STATE_PLAYING = 2,
    MAPA_STATE_ERROR   = 3
} mapa_state_t;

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

/* ---- Audio stream packet (mode 3, UDP 9100), little-endian ------------- */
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
