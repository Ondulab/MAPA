#include "audio_engine.h"
#include "audio_fx.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "board.h"
#include "clock_sync.h"
#include "stream_rx.h"
#include "codec.h"
#include "driver/i2s_std.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mapa_protocol.h"
#include "score_store.h"
#include "sdcard.h"
#include "wav.h"
#include "file_integrity.h"
#include <sys/stat.h>

/*
 * Moteur audio de l'oiseau (firmware 0.3) : la logique de lecture (voix,
 * lecteurs, partition, transport, asservissement) est dans playback.c,
 * portable et testée sur le Mac. Ici : I2S et horodatage DMA, lecture SD
 * pour les voix, effets, gain, identification, vumètre.
 */

_Static_assert(PB_VOICES == MAPA_VOICES, "voix : playback.h et mapa_protocol.h");
_Static_assert(PB_PLAYERS == MAPA_PLAYERS, "lecteurs : playback.h et mapa_protocol.h");
_Static_assert(PB_RATE == 48000, "sortie fixe à 48 kHz");
_Static_assert(PB_MATRIX == MAPA_MATRIX, "matrice : playback.h et mapa_protocol.h");

static const char *TAG = "audio";
static portMUX_TYPE s_fx_mux = portMUX_INITIALIZER_UNLOCKED;
static mapa_fx_config_t s_fx_config;
static int32_t s_fx_revision, s_fx_applied;
static float s_fx_gain = 1;
static uint32_t s_render_max_us;     /* depuis le démarrage, hors mise en route */
static uint32_t s_render_win_max_us; /* depuis la dernière lecture (audio_take_render_window_max) */
static uint64_t s_render_win_sum_us;
static uint32_t s_render_win_n;
static uint32_t s_render_blocks;
static TaskHandle_t s_audio_task;
#define RENDER_WARMUP_BLOCKS 200     /* 1 s : initialisation des effets, premiers accès PSRAM */
static float *s_delay_buffer;
static float *s_reverb_buffer;
#define DELAY_FRAMES 48002
static mapa_audio_fx_t s_fx; /* static: keep the audio task stack small */

/* ---- Paramètres ---------------------------------------------------------- */
#define BLOCK            240     /* trames par bloc = 5 ms à 48 kHz            */
#define DMA_DESC         6
#define DMA_FRAMES       240
/* I2S : échantillons 32 bits dans des créneaux de 32 bits (BCLK = 64 fs), le
 * codec lit des mots de 16 bits en tête de chaque créneau.
 * MCLK = 128 fs (6,144 MHz à 48 kHz). Mesuré le 12/11/2026 à la sortie casque
 * (UR22C) : avec MCLK = 256 fs, l'ES8388 produit un bruit blanc gaussien
 * énorme (S/B ≈ -4 dB sur un sinus à -20 dBFS) dès que le signal n'est pas
 * nul, quels que soient le format des données, la largeur des créneaux, la
 * configuration du codec ou le pilotage des broches ; 384 fs : -12 dB de
 * bruit ; 512 fs : -3 dB ; 128 fs : propre (bruit sous le plancher de mesure,
 * harmoniques à -93 dB). Le firmware d'usine Ai-Thinker cadence lui aussi le
 * codec à 128 fs (registres 0x3C/0x3D = 0x84, rapport MCLK/LRCK détecté). */
#define BYTES_PER_FRAME  8       /* I2S 32 bits stéréo                         */
#define MCLK_MULTIPLE    I2S_MCLK_MULTIPLE_128
#define DEFAULT_RATE     PB_RATE /* sortie fixe ; les fichiers sont convertis à l'import */
#define RING_FRAMES_PSRAM 48000  /* 1 s int16 stéréo = 192 Ko par voix        */
#define RING_FRAMES_IRAM  2048   /* repli sans PSRAM : 43 ms par voix          */
#define SCORE_CLIPS       128    /* clips par partition (deux tampons)         */
#define IO_BUF            4096   /* octets lus d'un coup par fichier ouvert    */
#define TAIL_CUT_FRAMES   2400   /* après STOP : extinction des queues d'effets */
#define BEEP_AMPLITUDE    0.2f

/* ---- I2S + horodatage DMA ---------------------------------------------- */
static i2s_chan_handle_t s_tx;
static uint32_t s_rate = DEFAULT_RATE;
static uint64_t s_written;               /* trames écrites (tâche audio)   */
static portMUX_TYPE s_tmux = portMUX_INITIALIZER_UNLOCKED;
static volatile int64_t s_ev_time_us;    /* date du dernier on_sent        */
static volatile uint64_t s_ev_frames;    /* trames envoyées à cette date   */
static volatile uint64_t s_underrun_frames;
static volatile uint32_t s_i2s_underruns;

static IRAM_ATTR bool on_sent(i2s_chan_handle_t h, i2s_event_data_t *ev, void *ctx)
{
    (void)h;
    (void)ctx;
    int64_t now = esp_timer_get_time();
    portENTER_CRITICAL_ISR(&s_tmux);
    s_ev_frames += ev->size / BYTES_PER_FRAME;
    s_ev_time_us = now;
    portEXIT_CRITICAL_ISR(&s_tmux);
    return false;
}

static IRAM_ATTR bool on_q_ovf(i2s_chan_handle_t h, i2s_event_data_t *ev, void *ctx)
{
    (void)h;
    (void)ev;
    (void)ctx;
    /* La tâche audio n'a pas fourni le tampon à temps : le DMA a émis un
     * tampon de silence qui n'appartient pas à notre flux. */
    portENTER_CRITICAL_ISR(&s_tmux);
    s_underrun_frames += DMA_FRAMES;
    s_i2s_underruns++;
    portEXIT_CRITICAL_ISR(&s_tmux);
    return false;
}

/* Date locale (us) de sortie de la trame k de notre flux. */
static int64_t frame_time_local(uint64_t k)
{
    portENTER_CRITICAL(&s_tmux);
    int64_t te = s_ev_time_us;
    int64_t S = (int64_t)s_ev_frames;
    int64_t U = (int64_t)s_underrun_frames;
    portEXIT_CRITICAL(&s_tmux);
    return te + (((int64_t)k + U - S) * 1000000) / (int64_t)s_rate;
}

static esp_err_t i2s_start(uint32_t rate, bool reconfig)
{
    if (reconfig) {
        i2s_channel_disable(s_tx);
        i2s_std_clk_config_t clk = I2S_STD_CLK_DEFAULT_CONFIG(rate);
        clk.clk_src = I2S_CLK_SRC_APLL;
        clk.mclk_multiple = MCLK_MULTIPLE;
        ESP_ERROR_CHECK(i2s_channel_reconfig_std_clock(s_tx, &clk));
    }
    s_rate = rate;
    s_written = 0;

    /* pré-charge les tampons DMA avec du silence : le flux émis commence
     * ainsi exactement à notre trame 0 */
    static int32_t zeros[DMA_FRAMES * 2];
    size_t loaded = 0;
    do {
        loaded = 0;
        if (i2s_channel_preload_data(s_tx, zeros, sizeof zeros, &loaded) != ESP_OK)
            break;
        s_written += loaded / BYTES_PER_FRAME;
    } while (loaded == sizeof zeros);

    portENTER_CRITICAL(&s_tmux);
    s_ev_frames = 0;
    s_underrun_frames = 0;
    s_ev_time_us = esp_timer_get_time();
    portEXIT_CRITICAL(&s_tmux);
    esp_err_t err = i2s_channel_enable(s_tx);
    ESP_LOGW(TAG, "I2S %u Hz, créneaux de 32 bits, MCLK %d fs (horloge %s), %u trames pré-chargées", (unsigned)rate,
             (int)MCLK_MULTIPLE, "APLL", (unsigned)s_written);
    return err;
}

static esp_err_t i2s_setup(mapa_codec_t codec)
{
    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    chan_cfg.dma_desc_num = DMA_DESC;
    chan_cfg.dma_frame_num = DMA_FRAMES;
    chan_cfg.auto_clear = true;
    ESP_ERROR_CHECK(i2s_new_channel(&chan_cfg, &s_tx, NULL));

    const bool ac101 = codec == MAPA_CODEC_AC101;
    i2s_std_config_t std_cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(DEFAULT_RATE),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = BOARD_I2S_MCLK,
            .bclk = BOARD_I2S_BCLK,
            .ws = ac101 ? BOARD_I2S_WS_AC101 : BOARD_I2S_WS_ES8388,
            .dout = ac101 ? BOARD_I2S_DOUT_AC101 : BOARD_I2S_DOUT_ES8388,
            .din = I2S_GPIO_UNUSED,
            .invert_flags = {.mclk_inv = false, .bclk_inv = false, .ws_inv = false},
        },
    };
    std_cfg.clk_cfg.clk_src = I2S_CLK_SRC_APLL;
    std_cfg.clk_cfg.mclk_multiple = MCLK_MULTIPLE;
    ESP_ERROR_CHECK(i2s_channel_init_std_mode(s_tx, &std_cfg));

    i2s_event_callbacks_t cbs = {.on_sent = on_sent, .on_send_q_ovf = on_q_ovf};
    ESP_ERROR_CHECK(i2s_channel_register_event_callback(s_tx, &cbs, NULL));
    /* l'activation se fait dans la tâche audio, juste avant la boucle
     * d'écriture : aucun tampon DMA n'est ainsi émis sans nous */
    return ESP_OK;
}

/* ======================================================================== */
/* Moteur de lecture                                                        */
/* ======================================================================== */
static void fx_restore(void);
static pb_t *s_pb;
static portMUX_TYPE s_pb_mux = portMUX_INITIALIZER_UNLOCKED;
static void pb_lock_fn(void *c)
{
    (void)c;
    portENTER_CRITICAL(&s_pb_mux);
}
static void pb_unlock_fn(void *c)
{
    (void)c;
    portEXIT_CRITICAL(&s_pb_mux);
}

/* ---- E/S : WAV sur la SD, read() avec un tampon par fichier ouvert ------
 * (un fread de newlib serait découpé par son petit tampon, et en mode non
 * tamponné il lit octet par octet). Appelées par la seule tâche sd_reader. */
typedef struct {
    FILE *f;
    wav_info_t w;
    uint8_t *buf;
    uint32_t buf_frame, buf_frames; /* trames décodables dans buf */
    uint32_t file_frame;            /* position du descripteur (trames), UINT32_MAX = inconnue */
} sd_file_t;

static sd_file_t s_files[PB_VOICES];

static void *io_open(void *ctx, const char *name, uint32_t *frames, uint32_t *rate)
{
    (void)ctx;
    if (!sdcard_mounted())
        return NULL;
    if (strcmp(name, PB_DEFAULT_FILE) == 0)
        name = sdcard_default_file();
    if (!name[0] || !sdcard_valid_name(name))
        return NULL;
    sd_file_t *h = NULL;
    for (int i = 0; i < PB_VOICES && !h; ++i)
        if (!s_files[i].f && s_files[i].buf)
            h = &s_files[i];
    if (!h) {
        ESP_LOGE(TAG, "%s : plus de descripteur libre", name);
        return NULL;
    }
    char path[128];
    snprintf(path, sizeof path, SDCARD_BASE "/%s", name);
    FILE *f = fopen(path, "rb");
    if (!f) {
        ESP_LOGW(TAG, "%s : introuvable sur la SD", name);
        return NULL;
    }
    wav_info_t w;
    const int r = wav_parse(f, &w); /* en-tête via FILE ; données via read() */
    if (r != 0 || w.block_align == 0 || w.block_align > IO_BUF) {
        ESP_LOGW(TAG, "%s : %s", name, wav_strerror(r));
        fclose(f);
        return NULL;
    }
    if (w.sample_rate != PB_RATE)
        ESP_LOGW(TAG, "%s : %u Hz, lu à vitesse compensée (convertir en 48 kHz)", name, (unsigned)w.sample_rate);
    h->f = f;
    h->w = w;
    h->buf_frames = 0;
    h->file_frame = UINT32_MAX;
    *frames = w.frames;
    *rate = w.sample_rate;
    return h;
}

static int io_read(void *hv, uint32_t frame, int n, int16_t *dst)
{
    sd_file_t *h = hv;
    const uint32_t ba = h->w.block_align;
    int done = 0;
    while (done < n) {
        const uint32_t fr = frame + (uint32_t)done;
        if (fr >= h->w.frames)
            break;
        if (fr < h->buf_frame || fr >= h->buf_frame + h->buf_frames) {
            uint32_t want = IO_BUF / ba;
            if (want > h->w.frames - fr)
                want = h->w.frames - fr;
            if (h->file_frame != fr &&
                lseek(fileno(h->f), (off_t)(h->w.data_offset + (uint64_t)fr * ba), SEEK_SET) < 0)
                break;
            const ssize_t got = read(fileno(h->f), h->buf, (size_t)want * ba);
            if (got <= 0) {
                h->file_frame = UINT32_MAX;
                h->buf_frames = 0;
                break;
            }
            h->buf_frame = fr;
            h->buf_frames = (uint32_t)got / ba;
            h->file_frame = fr + h->buf_frames;
            if (h->buf_frames == 0)
                break;
        }
        uint32_t k = h->buf_frame + h->buf_frames - fr;
        if (k > (uint32_t)(n - done))
            k = (uint32_t)(n - done);
        wav_decode_i16(&h->w, h->buf + (size_t)(fr - h->buf_frame) * ba, k, dst + 2 * done);
        done += (int)k;
    }
    return done;
}

static void io_close(void *hv)
{
    sd_file_t *h = hv;
    if (h->f)
        fclose(h->f);
    h->f = NULL;
    h->buf_frames = 0;
}

static void reader_task(void *arg)
{
    (void)arg;
    const pb_io_t io = {NULL, io_open, io_read, io_close};
    for (;;) {
        if (!pb_fill(s_pb, &io))
            vTaskDelay(pdMS_TO_TICKS(2));
    }
}

/* ---- Gain, bip, vumètre, stats ------------------------------------------ */
static portMUX_TYPE s_misc_mux = portMUX_INITIALIZER_UNLOCKED;
static float s_gain_target = 0.5f;
static uint32_t s_gain_ramp_frames;
static bool s_gain_changed = true;
static int64_t s_beep_until_us;
static int64_t s_ident_start_us;
static float s_meter_peak, s_meter_sumsq;
static uint32_t s_meter_n;
static volatile int64_t s_load_error_us; /* dernier échec d'ouverture (état ERROR un moment) */


/* ======================================================================== */
/* Signal d'identification : arpège montant la-do#-mi (880 / 1109 / 1319 Hz),
 * 3 notes de 110 ms puis silence, cycle de 900 ms. Rien dans une pièce ne doit
 * pouvoir s'y confondre (l'ancien bip intermittent ressemblait à un clic). */
#define IDENT_CYCLE_US 900000.0f
#define TWO_PI_F 6.28318530718f

/* c_us : position dans le cycle de 900 ms. Tout en float : l'ESP32 n'a pas d'unité
 * double, et l'ancienne version (modulo et division 64 bits, sin double par
 * échantillon) faisait déborder le bloc de 5 ms, d'où un son haché pendant
 * l'identification (≈ 35 sous-alimentations I2S pour 3 s, mesuré le 25/11/2026). */
static float ident_sample(float c_us, float *phase, float rate)
{
    static const struct {
        float start, end;
        float freq;
    } notes[3] = {{0.0f, 110000.0f, 880.0f}, {130000.0f, 240000.0f, 1108.73f}, {260000.0f, 370000.0f, 1318.51f}};
    for (int k = 0; k < 3; ++k) {
        if (c_us >= notes[k].start && c_us < notes[k].end) {
            float env = 1.0f;
            const float a = (c_us - notes[k].start) / 8000.0f, r = (notes[k].end - c_us) / 8000.0f;
            if (a < env)
                env = a;
            if (r < env)
                env = r;
            *phase += TWO_PI_F * notes[k].freq / rate;
            if (*phase >= TWO_PI_F)
                *phase -= TWO_PI_F;
            return env * BEEP_AMPLITUDE * sinf(*phase);
        }
    }
    *phase = 0.0f;
    return 0.0f;
}

/* ======================================================================== */
/* Tâche audio                                                              */
/* ======================================================================== */
static int32_t s_out[BLOCK * 2];
static float s_stream_mono[BLOCK];
/* flux diffusé (voie C) : tampon de gigue de 16 384 échantillons (341 ms) */
#define STREAM_CAP 16384
static stream_rx_t s_stream;
static bool s_stream_ready;
static volatile bool s_stream_active;
static float s_tmp[BLOCK * 2]; /* mélange des voix, avant effets et gain */

/* float ±1 -> 24 bits signés cadrés à gauche dans 32 bits (format I2S) */
static inline int32_t to_i32(float v)
{
    v *= 8388607.0f;
    if (v > 8388607.0f)
        v = 8388607.0f;
    if (v < -8388608.0f)
        v = -8388608.0f;
    return (int32_t)lrintf(v) * 256;
}


static void audio_task(void *arg)
{
    (void)arg;
    float gain = 0.0f, gain_inc = 0.0f, gain_target = 0.0f;
    uint32_t gain_steps = 0;
    float beep_phase = 0.0f;
    float tail = 1.0f;     /* extinction des queues d'effets après STOP */
    bool tail_cut = false;
    int prev_transport = PB_STOP;
    uint32_t seen_load_errors = 0;

    i2s_start(s_rate, false);
    mapa_audio_fx_init(&s_fx, (float)s_rate, &s_fx_config);
    mapa_audio_fx_delay_buffer(&s_fx, s_delay_buffer, DELAY_FRAMES);
    mapa_audio_fx_reverb_buffer(&s_fx, s_reverb_buffer, MAPA_REVERB_SAMPLES);
    for (;;) {
        const int64_t render_started = esp_timer_get_time();
        mapa_fx_config_t fx_config;
        int32_t fx_revision;
        portENTER_CRITICAL(&s_fx_mux);
        fx_config = s_fx_config;
        fx_revision = s_fx_revision;
        portEXIT_CRITICAL(&s_fx_mux);
        mapa_audio_fx_set(&s_fx, &fx_config);
        const int64_t t0m = frame_time_local(s_written) + clock_sync_global_offset_us();

        portENTER_CRITICAL(&s_misc_mux);
        if (s_gain_changed) {
            s_gain_changed = false;
            gain_target = s_gain_target;
            gain_steps = s_gain_ramp_frames ? s_gain_ramp_frames : 1;
            gain_inc = (gain_target - gain) / (float)gain_steps;
        }
        const int64_t beep_until = s_beep_until_us;
        const int64_t ident_start = s_ident_start_us;
        portEXIT_CRITICAL(&s_misc_mux);

        memset(s_tmp, 0, sizeof s_tmp);
        pb_render(s_pb, s_tmp, BLOCK, t0m);
        if (s_stream_ready) { /* flux : mono, ajouté aux deux canaux avant les effets */
            memset(s_stream_mono, 0, sizeof s_stream_mono);
            s_stream_active = stream_rx_mix(&s_stream, stream_rx_index(t0m), s_stream_mono, BLOCK, 1.0f);
            if (s_stream_active)
                for (int i = 0; i < BLOCK; ++i) {
                    s_tmp[2 * i] += s_stream_mono[i];
                    s_tmp[2 * i + 1] += s_stream_mono[i];
                }
        }
        pb_status_t st;
        pb_status(s_pb, &st);
        if (st.load_errors != seen_load_errors) {
            seen_load_errors = st.load_errors;
            s_load_error_us = esp_timer_get_time();
        }
        if (st.transport == PB_STOP && prev_transport != PB_STOP)
            tail_cut = true; /* les queues s'éteignent une fois les voix arrêtées */
        if (st.transport != PB_STOP || s_stream_active) {
            tail_cut = false;
            tail = 1.0f;
        }
        prev_transport = st.transport;
        const bool cutting = tail_cut && !st.sounding;

        float peak = 0.0f, sumsq = 0.0f;
        const int64_t block_now = esp_timer_get_time();
        const bool beep_on = block_now < beep_until;
        /* une seule opération 64 bits par bloc ; ensuite, avance en float */
        const float us_per_frame = 1000000.0f / (float)s_rate;
        float beep_c = beep_on ? (float)((block_now - ident_start) % 900000) : 0.0f;
        for (int i = 0; i < BLOCK; ++i) {
            if (gain_steps) {
                gain += gain_inc;
                if (--gain_steps == 0)
                    gain = gain_target;
            }
            if (cutting && tail > 0.0f) {
                tail -= 1.0f / (float)TAIL_CUT_FRAMES;
                if (tail < 0.0f)
                    tail = 0.0f;
            }
            float l = s_tmp[2 * i], r = s_tmp[2 * i + 1];
            mapa_audio_fx_filter(&s_fx, &l, &r);
            const float g = gain * tail;
            l *= g;
            r *= g;
            if (beep_on) {
                const float b = ident_sample(beep_c, &beep_phase, (float)s_rate);
                beep_c += us_per_frame;
                if (beep_c >= IDENT_CYCLE_US)
                    beep_c -= IDENT_CYCLE_US;
                l += b;
                r += b;
            }
            mapa_audio_fx_limit(&s_fx, &l, &r);
            const float p = fmaxf(fabsf(l), fabsf(r));
            if (p > peak)
                peak = p;
            sumsq += 0.5f * (l * l + r * r); /* stéréo : des canaux opposés ne s'annulent pas au vumètre */
            s_out[2 * i] = to_i32(l);
            s_out[2 * i + 1] = to_i32(r);
        }
        if (cutting && tail <= 0.0f) {
            mapa_audio_fx_clear(&s_fx);
            tail = 1.0f;
            tail_cut = false;
        }

        portENTER_CRITICAL(&s_misc_mux);
        if (peak > s_meter_peak)
            s_meter_peak = peak;
        s_meter_sumsq += sumsq;
        s_meter_n += BLOCK;
        portEXIT_CRITICAL(&s_misc_mux);

        portENTER_CRITICAL(&s_fx_mux);
        s_fx_applied = fx_revision;
        s_fx_gain = s_fx.limiter_gain;
        const uint32_t render_us = (uint32_t)(esp_timer_get_time() - render_started);
        if (s_render_blocks < RENDER_WARMUP_BLOCKS) {
            s_render_blocks++;
        } else {
            if (render_us > s_render_max_us)
                s_render_max_us = render_us;
            if (render_us > s_render_win_max_us)
                s_render_win_max_us = render_us;
            s_render_win_sum_us += render_us;
            s_render_win_n++;
        }
        portEXIT_CRITICAL(&s_fx_mux);
        size_t wrote = 0;
        i2s_channel_write(s_tx, s_out, sizeof s_out, &wrote, portMAX_DELAY);
        s_written += wrote / BYTES_PER_FRAME;
    }
}

/* ======================================================================== */
/* API                                                                      */
/* ======================================================================== */
static void *alloc_prefer_psram(size_t bytes)
{
    void *p = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return p ? p : heap_caps_malloc(bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
}

esp_err_t audio_engine_start(mapa_codec_t codec)
{
    s_fx_config = mapa_fx_defaults();
    s_delay_buffer = heap_caps_malloc(DELAY_FRAMES * 2 * sizeof(float), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_reverb_buffer = heap_caps_malloc(MAPA_REVERB_SAMPLES * sizeof(float), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!s_reverb_buffer) s_reverb_buffer = heap_caps_malloc(MAPA_REVERB_SAMPLES * sizeof(float), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_reverb_buffer) ESP_LOGW(TAG, "Mémoire indisponible : réverbération désactivée");
    if (!s_delay_buffer) ESP_LOGW(TAG, "PSRAM indisponible : délai désactivé, filtres/EQ/limiteur disponibles");

    /* anneaux des voix : PSRAM, sinon petits anneaux en mémoire interne */
    int16_t *rings[PB_VOICES] = {0};
    uint32_t ring_frames = RING_FRAMES_PSRAM;
    for (int i = 0; i < PB_VOICES; ++i)
        rings[i] = heap_caps_malloc((size_t)ring_frames * 4, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!rings[PB_VOICES - 1]) {
        for (int i = 0; i < PB_VOICES; ++i)
            free(rings[i]);
        ring_frames = RING_FRAMES_IRAM;
        for (int i = 0; i < PB_VOICES; ++i)
            rings[i] = heap_caps_malloc((size_t)ring_frames * 4, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        ESP_LOGW(TAG, "pas de PSRAM : anneaux réduits à %u trames par voix", (unsigned)ring_frames);
    }
    {
        int16_t *sring = alloc_prefer_psram(STREAM_CAP * sizeof(int16_t));
        uint8_t *slap = alloc_prefer_psram(STREAM_CAP);
        if (sring && slap) {
            stream_rx_init(&s_stream, sring, slap, STREAM_CAP);
            s_stream_ready = true;
        } else {
            ESP_LOGW(TAG, "mémoire insuffisante : flux diffusé désactivé");
        }
    }
    s_pb = alloc_prefer_psram(sizeof *s_pb);
    pb_score_t *scores = alloc_prefer_psram(2 * sizeof(pb_score_t));
    pb_clip_t *clips = alloc_prefer_psram(2 * SCORE_CLIPS * sizeof(pb_clip_t));
    uint8_t *done = alloc_prefer_psram(SCORE_CLIPS);
    if (!rings[PB_VOICES - 1] || !s_pb || !scores || !clips || !done)
        return ESP_ERR_NO_MEM;
    memset(scores, 0, 2 * sizeof(pb_score_t));
    scores[0].clips = clips;
    scores[1].clips = clips + SCORE_CLIPS;
    scores[0].cap = scores[1].cap = SCORE_CLIPS;
    const pb_lock_t lock = {NULL, pb_lock_fn, pb_unlock_fn};
    pb_init(s_pb, rings, ring_frames, &scores[0], &scores[1], done, &lock);
    for (int i = 0; i < PB_VOICES; ++i) {
        s_files[i].buf = heap_caps_malloc(IO_BUF, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
        if (!s_files[i].buf)
            return ESP_ERR_NO_MEM;
    }
    ESP_LOGI(TAG, "moteur multi-voix : %d voix, anneaux de %u trames, %d clips par partition", PB_VOICES,
             (unsigned)ring_frames, SCORE_CLIPS);
    score_store_load(); /* oiseau autonome : partition et lecteurs enregistrés */
    fx_restore();       /* et ses effets (révision 0 : le maître reprend la main avec la sienne) */
    /* lecteurs à démarrage autonome (installation sans régie) : appui au premier bloc */
    {
        const pb_player_def_t *defs = s_pb->players_pending ? s_pb->players_next : s_pb->players;
        int32_t rev = 1;
        for (int p = 0; p < PB_PLAYERS; ++p)
            if (defs[p].defined && defs[p].autostart) {
                const pb_cmd_t c = {.kind = PB_CMD_TRIG, .rev = rev++, .player = p, .action = PB_ACT_PRESS, .gain = 1.0f};
                pb_post(s_pb, &c);
                ESP_LOGI(TAG, "lecteur %d : démarrage autonome", p + 1);
            }
    }

    ESP_ERROR_CHECK(i2s_setup(codec));
    xTaskCreatePinnedToCore(audio_task, "audio_out", 8192, NULL, configMAX_PRIORITIES - 2, &s_audio_task, 1);
    xTaskCreatePinnedToCore(reader_task, "sd_reader", 6144, NULL, 10, NULL, 0);

    /* Le codec est configuré une fois MCLK/BCLK/LRCK en marche (la tâche audio
     * active l'I2S en démarrant) : configuré sans horloges, l'ES8388 restait
     * bruité, alors qu'une réinitialisation horloges en marche le corrigeait. */
    vTaskDelay(pdMS_TO_TICKS(50));
    esp_err_t err = codec_init(codec);
    if (err == ESP_OK)
        codec_mute(false);
    return err;
}

void audio_play(const char *file, int64_t t_start_master, int64_t pos_smp, bool loop)
{
    pb_cmd_t c = {.kind = PB_CMD_V1_PLAY, .t_master = t_start_master, .loop = loop};
    c.pos_us = (pos_smp < 0 ? 0 : pos_smp) * 1000000 / PB_RATE;
    snprintf(c.file, sizeof c.file, "%s", file ? file : "");
    if (!pb_post(s_pb, &c))
        ESP_LOGE(TAG, "file de commandes pleine, play ignoré");
}

void audio_stop(int64_t t_master, int fade_ms)
{
    const pb_cmd_t c = {.kind = PB_CMD_TRANSPORT, .force = true, .state = PB_STOP, .t_master = t_master,
                        .fade_ms = fade_ms < 1 ? 1 : fade_ms};
    if (!pb_post(s_pb, &c))
        ESP_LOGE(TAG, "file de commandes pleine, stop ignoré");
}

bool audio_post(const pb_cmd_t *cmd) { return pb_post(s_pb, cmd); }
void audio_status(pb_status_t *out) { pb_status(s_pb, out); }
pb_score_t *audio_score_acquire(void) { return pb_score_acquire(s_pb); }
void audio_score_submit(pb_score_t *s) { pb_score_submit(s_pb, s); }
void audio_score_release(pb_score_t *s) { pb_score_release(s_pb, s); }
bool audio_players_submit(const pb_player_def_t defs[PB_PLAYERS], const pb_sequence_t *seqs) { return pb_players_submit(s_pb, defs, seqs); }
int audio_voices(void) { return PB_VOICES; }

void audio_set_gain(float gain, int ramp_ms)
{
    if (gain < 0.0f)
        gain = 0.0f;
    if (gain > 2.0f)
        gain = 2.0f;
    portENTER_CRITICAL(&s_misc_mux);
    s_gain_target = gain;
    s_gain_ramp_frames = (uint32_t)((int64_t)(ramp_ms < 0 ? 0 : ramp_ms) * s_rate / 1000);
    s_gain_changed = true;
    portEXIT_CRITICAL(&s_misc_mux);
}

void audio_identify(int duration_ms)
{
    portENTER_CRITICAL(&s_misc_mux);
    s_ident_start_us = esp_timer_get_time();
    s_beep_until_us = s_ident_start_us + (int64_t)duration_ms * 1000;
    portEXIT_CRITICAL(&s_misc_mux);
}

mapa_state_t audio_state(void)
{
    pb_status_t st;
    pb_status(s_pb, &st);
    if (st.armed)
        return MAPA_STATE_ARMED;
    if (st.transport == PB_PLAY)
        return MAPA_STATE_PLAYING;
    if (st.transport == PB_PAUSE)
        return MAPA_STATE_PAUSED;
    if (st.sounding)
        return MAPA_STATE_PLAYING;
    if (s_load_error_us && esp_timer_get_time() - s_load_error_us < 3000000)
        return MAPA_STATE_ERROR;
    return MAPA_STATE_IDLE;
}

void audio_get_meter(float *rms, float *peak)
{
    portENTER_CRITICAL(&s_misc_mux);
    *peak = s_meter_peak;
    *rms = s_meter_n ? sqrtf(s_meter_sumsq / (float)s_meter_n) : 0.0f;
    s_meter_peak = 0.0f;
    s_meter_sumsq = 0.0f;
    s_meter_n = 0;
    portEXIT_CRITICAL(&s_misc_mux);
}

float audio_get_rate_ppm(void)
{
    pb_status_t st;
    pb_status(s_pb, &st);
    return st.rate_ppm;
}

void audio_get_stats(uint32_t *sync_corrections, uint32_t *sd_underruns, uint32_t *i2s_underruns,
                     int32_t *last_error_frames)
{
    pb_status_t st;
    pb_status(s_pb, &st);
    *sync_corrections = st.sync_jumps;
    *sd_underruns = st.underruns;
    *i2s_underruns = s_i2s_underruns;
    *last_error_frames = st.last_err_frames;
}

/* ---- Effets enregistrés sur la SD (/mapa/fx.bin) ----------------------- */
#define FX_PATH SDCARD_BASE "/mapa/fx.bin"
#define FX_TMP SDCARD_BASE "/mapa/fx.tmp"
#define FX_BAK SDCARD_BASE "/mapa/fx.bak"
typedef struct {
    uint32_t magic, version, size;
    mapa_fx_config_t config;
} fx_file_t;
static volatile bool s_fx_dirty;

static void fx_restore(void)
{
    if (!sdcard_mounted())
        return;
    mapa_file_recover(FX_PATH, FX_BAK);
    FILE *f = fopen(FX_PATH, "rb");
    if (!f)
        return;
    fx_file_t file;
    const bool ok = fread(&file, 1, sizeof file, f) == sizeof file && file.magic == 0x4d415058u &&
                    file.version == MAPA_FX_PROTOCOL_VERSION && file.size == sizeof file.config && mapa_fx_valid(&file.config);
    fclose(f);
    if (!ok) {
        ESP_LOGW(TAG, "effets enregistrés illisibles ou d'une autre version : ignorés");
        return;
    }
    portENTER_CRITICAL(&s_fx_mux);
    s_fx_config = file.config;
    s_fx_revision = 0;
    portEXIT_CRITICAL(&s_fx_mux);
    ESP_LOGI(TAG, "effets rechargés depuis la SD");
}

void audio_fx_save_if_changed(void)
{
    if (!s_fx_dirty || !sdcard_mounted())
        return;
    s_fx_dirty = false;
    fx_file_t file = {.magic = 0x4d415058u, .version = MAPA_FX_PROTOCOL_VERSION, .size = sizeof file.config};
    portENTER_CRITICAL(&s_fx_mux);
    file.config = s_fx_config;
    portEXIT_CRITICAL(&s_fx_mux);
    mkdir(SDCARD_BASE "/mapa", 0775);
    FILE *f = fopen(FX_TMP, "wb");
    const bool ok = f && fwrite(&file, 1, sizeof file, f) == sizeof file && fflush(f) == 0;
    if (f)
        fclose(f);
    if (!ok || mapa_file_install(FX_TMP, FX_PATH, FX_BAK) != 0) {
        remove(FX_TMP);
        ESP_LOGW(TAG, "effets non enregistrés sur la SD");
    }
}

bool audio_set_fx(const mapa_fx_config_t *config, int32_t revision)
{
    if (!mapa_fx_valid(config) || revision < 1 || ((config->modules & MAPA_FX_DELAY) && config->delay && !s_delay_buffer) || ((config->modules & MAPA_FX_REVERB) && config->reverb && !s_reverb_buffer)) return false;
    portENTER_CRITICAL(&s_fx_mux);
    const bool changed = !mapa_fx_equal(&s_fx_config, config);
    s_fx_config = *config;
    s_fx_revision = revision;
    portEXIT_CRITICAL(&s_fx_mux);
    if (changed)
        s_fx_dirty = true;
    return true;
}
uint32_t audio_stack_free_min(void)
{
    return s_audio_task ? (uint32_t)uxTaskGetStackHighWaterMark(s_audio_task) : 0;
}

uint32_t audio_take_render_window_max(uint32_t *mean_us)
{
    portENTER_CRITICAL(&s_fx_mux);
    const uint32_t v = s_render_win_max_us;
    *mean_us = s_render_win_n ? (uint32_t)(s_render_win_sum_us / s_render_win_n) : 0;
    s_render_win_max_us = 0;
    s_render_win_sum_us = 0;
    s_render_win_n = 0;
    portEXIT_CRITICAL(&s_fx_mux);
    return v;
}

void audio_get_fx(mapa_fx_config_t *config, int32_t *revision, float *limiter_gain, uint32_t *render_max_us)
{
    portENTER_CRITICAL(&s_fx_mux);
    *config = s_fx_config;
    *revision = s_fx_applied;
    *limiter_gain = s_fx_gain;
    *render_max_us = s_render_max_us;
    portEXIT_CRITICAL(&s_fx_mux);
}

int audio_fx_capabilities(void) { return 1 | (s_delay_buffer ? 2 : 0) | (s_reverb_buffer ? 4 : 0); }

/* ======================================================================== */
/* Flux diffusé (voie C)                                                    */
/* ======================================================================== */
void audio_stream_write(uint32_t seq, int64_t t_master_first, const int16_t *pcm, int n)
{
    if (s_stream_ready)
        stream_rx_write(&s_stream, seq, stream_rx_index(t_master_first), pcm, n);
}

void audio_stream_stats(audio_stream_stats_t *out)
{
    memset(out, 0, sizeof *out);
    if (!s_stream_ready)
        return;
    out->active = s_stream_active;
    out->packets = s_stream.packets;
    out->lost = s_stream.lost;
    out->late = s_stream.late;
    out->resyncs = s_stream.resyncs;
    out->concealed = s_stream.concealed;
}
