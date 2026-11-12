#include "audio_engine.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "board.h"
#include "clock_sync.h"
#include "codec.h"
#include "driver/gpio.h"
#include "driver/i2s_std.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "hal/gpio_ll.h"
#include "soc/gpio_reg.h"
#include "soc/gpio_struct.h"
#include "sdcard.h"
#include "wav.h"

static const char *TAG = "audio";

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
#define DEFAULT_RATE     48000
#define PREROLL_US       150000  /* marge d'ouverture/pré-chargement           */
#define HARD_ERR_US      20000   /* au-delà : saut franc (coupure, rattrapage)  */
/* Asservissement de la vitesse de lecture (rééchantillonnage fractionnaire) :
 * ratio = 1 - (KP * écart + intégrale), écart en trames. Constante de temps
 * ~5 s, l'intégrale apprend la dérive d'horloge (gardée d'une lecture à l'autre). */
#define RATE_KP          4e-6
#define RATE_KI          1e-9
#define RATE_MAX         500e-6  /* ±500 ppm : inaudible (< 0,001 demi-ton)    */
#define ERR_SMOOTH       0.1     /* lissage de l'écart mesuré, par bloc        */
#define RING_FRAMES_PSRAM (48000 * 2) /* 2 s stéréo float = 768 Ko           */
#define RING_FRAMES_IRAM  6144        /* repli sans PSRAM : 128 ms (48 Ko)   */
#define READ_CHUNK_FRAMES 2048
#define PREFILL_FRAMES    16384
#define BEEP_AMPLITUDE    0.2f

/* ---- I2S + horodatage DMA ---------------------------------------------- */
static i2s_chan_handle_t s_tx;
/* diagnostic : source d'horloge I2S et signaux de test */
static volatile bool s_use_apll = true;
static volatile bool s_reconfig_req;
/* variante d'interface I2S (diagnostic) : voir audio_diag_variant() */
static volatile int s_variant;
/* Variantes de diagnostic (balayage au démarrage avec CONFIG_MAPA_BOOT_NOISE_TEST,
 * mesuré côté Mac) : la 0 est la configuration normale. */
static const char *const s_variant_names[] = {
    "normale (MCLK 128 fs, APLL)", "MCLK 256 fs (12,288 MHz)", "MCLK 384 fs (18,432 MHz)",
    "MCLK 512 fs (24,576 MHz)", "Wi-Fi arrêté", "44,1 kHz (MCLK 5,6448 MHz)",
    "codec CONTROL1 = 0x16 (VMID 50 k, référence active)", "horloge PLL 160 MHz au lieu de l'APLL"};
#define N_VARIANTS 8
static bool s_wifi_stopped;
static mapa_codec_t s_codec_type;

static void apply_variant_locked(void)
{
    const int v = s_variant;
    i2s_std_gpio_config_t g = {
        .mclk = BOARD_I2S_MCLK,
        .bclk = BOARD_I2S_BCLK,
        .ws = BOARD_I2S_WS_ES8388,
        .dout = BOARD_I2S_DOUT_ES8388,
        .din = I2S_GPIO_UNUSED,
        .invert_flags = {.mclk_inv = false, .bclk_inv = false, .ws_inv = false},
    };
    ESP_ERROR_CHECK(i2s_channel_reconfig_std_gpio(s_tx, &g));
    i2s_std_slot_config_t slot = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_STEREO);
    ESP_ERROR_CHECK(i2s_channel_reconfig_std_slot(s_tx, &slot));
    ESP_LOGW(TAG, "I2S variante %d : %s", v, s_variant_names[v]);
}

/* variantes codec : à appliquer horloges en marche, après i2s_start() */
static uint8_t mclk_ratio_code(int v)
{
    /* DACCONTROL2 / ADCCONTROL5 : 0 = 128 fs, 2 = 256, 3 = 384, 4 = 512 */
    if (v == 1)
        return 0x02;
    if (v == 2)
        return 0x03;
    if (v == 3)
        return 0x04;
    return 0x00;
}

static i2s_mclk_multiple_t mclk_multiple(int v)
{
    if (v == 1)
        return I2S_MCLK_MULTIPLE_256;
    if (v == 2)
        return I2S_MCLK_MULTIPLE_384;
    if (v == 3)
        return I2S_MCLK_MULTIPLE_512;
    return MCLK_MULTIPLE;
}

static void apply_codec_variant(void)
{
    const int v = s_variant;
    codec_init_variant(s_codec_type, 0);
    codec_write_reg(0x18, mclk_ratio_code(v));
    codec_write_reg(0x0D, mclk_ratio_code(v));
    if (v == 6)
        codec_write_reg(0x00, 0x16); /* CONTROL1 : SameFs, EnRef, VMID 50 k */
    codec_mute(false);
    const bool want_wifi_off = v == 4;
    if (want_wifi_off && !s_wifi_stopped) {
        s_wifi_stopped = esp_wifi_stop() == ESP_OK;
        ESP_LOGW(TAG, "Wi-Fi arrêté : %s", s_wifi_stopped ? "oui" : "non");
    } else if (!want_wifi_off && s_wifi_stopped) {
        s_wifi_stopped = false;
        ESP_LOGW(TAG, "Wi-Fi relancé : %s", esp_err_to_name(esp_wifi_start()));
    }
}
static volatile int s_diag_mode;      /* 0 = off, 1 = sinus 1 kHz, 2 = 1 LSB continu */
static volatile float s_diag_amp;
static volatile float s_diag_freq = 1000.0f;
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
        apply_variant_locked();
        i2s_std_clk_config_t clk = I2S_STD_CLK_DEFAULT_CONFIG(rate);
        clk.clk_src = (s_use_apll && s_variant != 7) ? I2S_CLK_SRC_APLL : I2S_CLK_SRC_DEFAULT;
        clk.mclk_multiple = mclk_multiple(s_variant);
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
             (int)mclk_multiple(s_variant), (s_use_apll && s_variant != 7) ? "APLL" : "PLL", (unsigned)s_written);
    return err;
}

static esp_err_t i2s_setup(mapa_codec_t codec)
{
    esp_log_level_set("i2s_common", ESP_LOG_DEBUG);
    esp_log_level_set("i2s_std", ESP_LOG_DEBUG);
    esp_log_level_set("i2s", ESP_LOG_DEBUG);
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

/* ---- Anneau SD -> audio (mono-producteur / mono-consommateur) ------------ */
typedef struct {
    float *buf; /* stéréo entrelacé */
    uint32_t cap;
    volatile uint32_t wr, rd; /* compteurs de trames (croissants) */
    volatile uint32_t gen;
    volatile bool eof;
} ring_t;

static ring_t s_ring;
static portMUX_TYPE s_ring_mux = portMUX_INITIALIZER_UNLOCKED;

static uint32_t ring_used(void) { return s_ring.wr - s_ring.rd; }

static void ring_reset(uint32_t gen)
{
    portENTER_CRITICAL(&s_ring_mux);
    s_ring.gen = gen;
    s_ring.wr = s_ring.rd = 0;
    s_ring.eof = false;
    portEXIT_CRITICAL(&s_ring_mux);
}

/* Lit (dst != NULL) ou saute (dst == NULL) jusqu'à n trames de la génération gen. */
static uint32_t ring_take(uint32_t gen, float *dst, uint32_t n)
{
    if (s_ring.gen != gen)
        return 0;
    uint32_t avail = ring_used();
    if (n > avail)
        n = avail;
    if (dst) {
        uint32_t idx = s_ring.rd % s_ring.cap;
        uint32_t first = s_ring.cap - idx < n ? s_ring.cap - idx : n;
        memcpy(dst, s_ring.buf + 2 * idx, first * 2 * sizeof(float));
        if (n > first)
            memcpy(dst + 2 * first, s_ring.buf, (n - first) * 2 * sizeof(float));
    }
    portENTER_CRITICAL(&s_ring_mux);
    if (s_ring.gen == gen)
        s_ring.rd += n;
    else
        n = 0;
    portEXIT_CRITICAL(&s_ring_mux);
    return n;
}

/* ---- Contrôle de lecture (partagé net / lecteur / audio) ----------------- */
typedef struct {
    mapa_state_t state;
    uint32_t gen;        /* génération publiée par le lecteur                */
    uint32_t req_gen;    /* dernière demande de lecture (0 = annulée)        */
    int64_t t_anchor_master; /* date maître de la première trame lue         */
    uint32_t rate;
    bool stop_pending;
    int64_t t_stop_master;
    uint32_t fade_frames;
} ctl_t;

static ctl_t s_ctl = {.state = MAPA_STATE_IDLE};
static portMUX_TYPE s_ctl_mux = portMUX_INITIALIZER_UNLOCKED;
static uint32_t s_gen_counter;

typedef struct {
    char file[96];
    int64_t t_start;
    int64_t pos;
    bool loop;
    uint32_t gen;
} open_cmd_t;

static QueueHandle_t s_reader_q;

/* ---- Gain, bip, vumètre, stats ------------------------------------------ */
static portMUX_TYPE s_misc_mux = portMUX_INITIALIZER_UNLOCKED;
static float s_gain_target = 0.5f;
static uint32_t s_gain_ramp_frames;
static bool s_gain_changed = true;
static int64_t s_beep_until_us;
static float s_beep_freq = 1000.0f;
static bool s_beep_blink;
static int64_t s_ident_start_us;
static float s_meter_peak, s_meter_sumsq;
static uint32_t s_meter_n;
static uint32_t s_sync_corrections, s_sd_underruns;
static int32_t s_last_err;
static volatile float s_rate_ppm;

/* ======================================================================== */
/* Lecteur SD                                                               */
/* ======================================================================== */
static void set_error(uint32_t gen)
{
    portENTER_CRITICAL(&s_ctl_mux);
    if (s_ctl.req_gen == gen) {
        s_ctl.gen = gen;
        s_ctl.state = MAPA_STATE_ERROR;
    }
    portEXIT_CRITICAL(&s_ctl_mux);
}

/* Lit un morceau du fichier vers l'anneau. Retourne trames écrites, 0 si
 * anneau plein, -1 en fin de fichier. */
static int fill_once(FILE *f, const wav_info_t *w, uint32_t *file_pos, uint8_t *raw)
/* Lecture directe par read() sur le descripteur : un fread de newlib serait
 * découpé par son petit tampon, et en mode non tamponné il lit octet par octet. */
{
    uint32_t space = s_ring.cap - ring_used();
    if (space < 256)
        return 0;
    uint32_t n = READ_CHUNK_FRAMES;
    if (n > space)
        n = space;
    if (n > w->frames - *file_pos)
        n = w->frames - *file_pos;
    if (n == 0)
        return -1;
    ssize_t bytes = read(fileno(f), raw, (size_t)n * w->block_align);
    size_t got = bytes > 0 ? (size_t)bytes / w->block_align : 0;
    if (got == 0)
        return -1;
    uint32_t idx = s_ring.wr % s_ring.cap;
    uint32_t first = s_ring.cap - idx < got ? s_ring.cap - idx : (uint32_t)got;
    wav_decode(w, raw, first, s_ring.buf + 2 * idx);
    if (got > first)
        wav_decode(w, raw + (size_t)first * w->block_align, got - first, s_ring.buf);
    __atomic_store_n(&s_ring.wr, s_ring.wr + (uint32_t)got, __ATOMIC_RELEASE);
    *file_pos += (uint32_t)got;
    return (int)got;
}

static void reader_task(void *arg)
{
    (void)arg;
    uint8_t *raw = heap_caps_malloc((size_t)READ_CHUNK_FRAMES * 8, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
    configASSERT(raw);
    FILE *f = NULL;
    wav_info_t w = {0};
    uint32_t my_gen = 0, file_pos = 0;
    bool loop = false;

    for (;;) {
        open_cmd_t cmd;
        if (xQueueReceive(s_reader_q, &cmd, f ? 0 : pdMS_TO_TICKS(50)) == pdTRUE) {
            if (f) {
                fclose(f);
                f = NULL;
            }
            char path[128];
            const char *name = cmd.file[0] ? cmd.file : sdcard_default_file();
            if (!sdcard_mounted() || !name[0]) {
                ESP_LOGE(TAG, "play : %s", sdcard_mounted() ? "aucun fichier .wav sur la SD" : "pas de SD");
                set_error(cmd.gen);
                continue;
            }
            snprintf(path, sizeof path, SDCARD_BASE "/%s", name);
            f = fopen(path, "rb");
            int r = f ? wav_parse(f, &w) : -1; /* en-tête via FILE ; données via read() (cf. fill_once) */
            if (r != 0) {
                ESP_LOGE(TAG, "play %s : %s", name, f ? wav_strerror(r) : "fichier introuvable");
                if (f)
                    fclose(f);
                f = NULL;
                set_error(cmd.gen);
                continue;
            }
            /* position de départ : si t_start est passé (ou trop proche), on
             * rattrape la lecture en cours */
            int64_t lead_us = clock_master_now_us() + PREROLL_US - cmd.t_start;
            int64_t p0 = cmd.pos + (lead_us > 0 ? lead_us * (int64_t)w.sample_rate / 1000000 : 0);
            int64_t t_anchor = cmd.t_start + (p0 - cmd.pos) * 1000000 / (int64_t)w.sample_rate;
            if (!cmd.loop && p0 >= (int64_t)w.frames) {
                ESP_LOGW(TAG, "play %s : position %lld au-delà de la fin", name, (long long)p0);
                fclose(f);
                f = NULL;
                set_error(cmd.gen);
                continue;
            }
            loop = cmd.loop;
            file_pos = (uint32_t)(w.frames ? p0 % (int64_t)w.frames : 0);
            lseek(fileno(f), (off_t)(w.data_offset + (uint64_t)file_pos * w.block_align), SEEK_SET);
            ring_reset(cmd.gen);
            my_gen = cmd.gen;
            uint32_t pre = 0;
            while (pre < PREFILL_FRAMES && pre < s_ring.cap - 256) {
                int k = fill_once(f, &w, &file_pos, raw);
                if (k <= 0) {
                    if (k < 0 && loop) {
                        lseek(fileno(f), (off_t)w.data_offset, SEEK_SET);
                        file_pos = 0;
                        continue;
                    }
                    break;
                }
                pre += (uint32_t)k;
            }
            portENTER_CRITICAL(&s_ctl_mux);
            if (s_ctl.req_gen == cmd.gen) {
                s_ctl.gen = cmd.gen;
                s_ctl.t_anchor_master = t_anchor;
                s_ctl.rate = w.sample_rate;
                s_ctl.stop_pending = false;
                s_ctl.state = MAPA_STATE_ARMED;
            }
            portEXIT_CRITICAL(&s_ctl_mux);
            ESP_LOGI(TAG, "armé : %s, %u Hz, %u can., %u bits, départ trame %lld, dans %lld ms", name,
                     (unsigned)w.sample_rate, w.channels, w.bits, (long long)p0,
                     (long long)((t_anchor - clock_master_now_us()) / 1000));
            continue;
        }

        if (!f) {
            continue;
        }

        portENTER_CRITICAL(&s_ctl_mux);
        bool stopped = s_ctl.gen == my_gen && (s_ctl.state == MAPA_STATE_IDLE || s_ctl.state == MAPA_STATE_ERROR);
        portEXIT_CRITICAL(&s_ctl_mux);
        if (stopped) {
            fclose(f);
            f = NULL;
            continue;
        }

        int k = fill_once(f, &w, &file_pos, raw);
        if (k < 0) {
            if (loop) {
                lseek(fileno(f), (off_t)w.data_offset, SEEK_SET);
                file_pos = 0;
            } else {
                s_ring.eof = true;
                fclose(f);
                f = NULL;
            }
        } else if (k == 0) {
            vTaskDelay(pdMS_TO_TICKS(5)); /* anneau plein */
        }
    }
}

/* ======================================================================== */
/* Signal d'identification : arpège montant la-do#-mi (880 / 1109 / 1319 Hz),
 * 3 notes de 110 ms puis silence, cycle de 900 ms. Rien dans une pièce ne doit
 * pouvoir s'y confondre (l'ancien bip intermittent ressemblait à un clic). */
static float ident_sample(int64_t t_rel_us, double *phase, uint32_t rate)
{
    static const struct {
        int32_t start, end;
        float freq;
    } notes[3] = {{0, 110000, 880.0f}, {130000, 240000, 1108.73f}, {260000, 370000, 1318.51f}};
    const int32_t c = (int32_t)(t_rel_us % 900000);
    for (int k = 0; k < 3; ++k) {
        if (c >= notes[k].start && c < notes[k].end) {
            float env = 1.0f;
            const float a = (float)(c - notes[k].start) / 8000.0f, r = (float)(notes[k].end - c) / 8000.0f;
            if (a < env)
                env = a;
            if (r < env)
                env = r;
            *phase += 2.0 * M_PI * notes[k].freq / (double)rate;
            return env * BEEP_AMPLITUDE * (float)sin(*phase);
        }
    }
    *phase = 0.0;
    return 0.0f;
}

/* ======================================================================== */
/* Tâche audio                                                              */
/* ======================================================================== */
static int32_t s_out[BLOCK * 2];
static float s_tmp[BLOCK * 2];             /* sortie avant gain        */
static float s_src[(BLOCK + 4) * 2];       /* source : [0] = trame précédente */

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


static void set_state_if_gen(uint32_t gen, mapa_state_t st)
{
    portENTER_CRITICAL(&s_ctl_mux);
    if (s_ctl.gen == gen)
        s_ctl.state = st;
    portEXIT_CRITICAL(&s_ctl_mux);
}

static void audio_task(void *arg)
{
    (void)arg;
    int64_t consumed = 0;        /* trames lues depuis l'ancre             */
    double frac = 1.0;           /* position de lecture dans s_src, en trames */
    float hist_l = 0.0f, hist_r = 0.0f; /* dernière trame lue (s_src[0])   */
    double err_f = 0.0, integ = 0.0;
    float gain = 0.0f, gain_inc = 0.0f, gain_target = 0.0f;
    uint32_t gain_steps = 0;
    float fade = 1.0f, fade_inc = 0.0f;
    bool fading = false;
    double beep_phase = 0.0;

    i2s_start(s_rate, false);
    double diag_phase = 0.0;
    for (;;) {
        if (s_reconfig_req) { /* changement de variante / d'horloge demandé (diagnostic) */
            s_reconfig_req = false;
            i2s_start(s_variant == 5 ? 44100 : DEFAULT_RATE, true);
            vTaskDelay(pdMS_TO_TICKS(20));
            apply_codec_variant();
            continue;
        }
        const int64_t t0 = frame_time_local(s_written);
        const int64_t theta = clock_sync_global_offset_us();
        const int64_t t0m = t0 + theta;

        ctl_t c;
        portENTER_CRITICAL(&s_ctl_mux);
        c = s_ctl;
        portEXIT_CRITICAL(&s_ctl_mux);

        portENTER_CRITICAL(&s_misc_mux);
        if (s_gain_changed) {
            s_gain_changed = false;
            gain_target = s_gain_target;
            gain_steps = s_gain_ramp_frames ? s_gain_ramp_frames : 1;
            gain_inc = (gain_target - gain) / (float)gain_steps;
        }
        const int64_t beep_until = s_beep_until_us;
        const float beep_freq = s_beep_freq;
        const bool beep_blink = s_beep_blink;
        const int64_t ident_start = s_ident_start_us;
        portEXIT_CRITICAL(&s_misc_mux);

        memset(s_tmp, 0, sizeof s_tmp);
        int start = BLOCK;  /* première trame audible du bloc */
        double ratio = 1.0; /* trames source consommées par trame de sortie */

        if (c.state == MAPA_STATE_ARMED) {
            if (c.rate != s_rate) {
                /* changement de fréquence : reconfigure l'I2S (timing réinitialisé) */
                i2s_start(c.rate, true);
                continue;
            }
            int64_t j = ((c.t_anchor_master - t0m) * (int64_t)s_rate) / 1000000;
            if (j < BLOCK) {
                consumed = 0;
                if (j < 0) { /* en retard : rattrape */
                    consumed = ring_take(c.gen, NULL, (uint32_t)(-j));
                    j = 0;
                }
                start = (int)j;
                frac = 1.0; /* la trame source suivante (s_src[1]) sort en premier */
                hist_l = hist_r = 0.0f;
                err_f = 0.0;
                fading = false;
                fade = 1.0f;
                set_state_if_gen(c.gen, MAPA_STATE_PLAYING);
                c.state = MAPA_STATE_PLAYING;
                ESP_LOGI(TAG, "départ : trame %d du bloc, offset maître %lld us, vitesse %+.1f ppm", start,
                         (long long)theta, -integ * 1e6);
            }
        } else if (c.state == MAPA_STATE_PLAYING) {
            start = 0;
            /* position source de la première trame de sortie du bloc vs position attendue */
            const double playpos = (double)(consumed - 1) + frac;
            const double expected = (double)(t0m - c.t_anchor_master) * (double)s_rate / 1e6;
            const double err = playpos - expected; /* >0 : en avance, <0 : en retard */
            const double hard = (double)HARD_ERR_US * (double)s_rate / 1e6;
            s_last_err = (int32_t)err;
            if (err < -hard) {
                consumed += ring_take(c.gen, NULL, (uint32_t)(-err));
                err_f = 0.0;
                s_sync_corrections++;
            } else if (err > hard) {
                start = err > BLOCK ? BLOCK : (int)err; /* silence le temps de se recaler */
                err_f = 0.0;
                s_sync_corrections++;
            } else {
                err_f += ERR_SMOOTH * (err - err_f);
                integ += RATE_KI * err_f;
                if (integ > RATE_MAX)
                    integ = RATE_MAX;
                if (integ < -RATE_MAX)
                    integ = -RATE_MAX;
                double corr = RATE_KP * err_f + integ;
                if (corr > RATE_MAX)
                    corr = RATE_MAX;
                if (corr < -RATE_MAX)
                    corr = -RATE_MAX;
                ratio = 1.0 - corr; /* en avance : on ralentit */
            }
            s_rate_ppm = (float)((ratio - 1.0) * 1e6);
            if (c.stop_pending && !fading && (c.t_stop_master == 0 || t0m >= c.t_stop_master)) {
                fading = true;
                fade_inc = 1.0f / (float)(c.fade_frames ? c.fade_frames : 1);
            }
        } else {
            fading = false;
        }

        if (c.state == MAPA_STATE_PLAYING && start < BLOCK) {
            /* rééchantillonnage linéaire : sortie i <- source (frac + i * ratio),
             * s_src[0] = dernière trame du bloc précédent */
            const int n_out = BLOCK - start;
            int n_new = (int)floor(frac + (double)n_out * ratio);
            if (n_new > BLOCK + 2)
                n_new = BLOCK + 2;
            s_src[0] = hist_l;
            s_src[1] = hist_r;
            const uint32_t got = ring_take(c.gen, s_src + 2, (uint32_t)n_new);
            if ((int)got < n_new) {
                memset(s_src + 2 + 2 * got, 0, (size_t)(n_new - (int)got) * 2 * sizeof(float));
                if (s_ring.eof && s_ring.gen == c.gen) {
                    if (got == 0) {
                        set_state_if_gen(c.gen, MAPA_STATE_IDLE);
                        ESP_LOGI(TAG, "fin du fichier");
                    }
                } else {
                    s_sd_underruns++;
                }
            }
            for (int i = 0; i < n_out; ++i) {
                const double pos = frac + (double)i * ratio;
                int idx = (int)pos;
                float f = (float)(pos - (double)idx);
                if (idx >= n_new) { /* cas limite (ratio < 1, reste ~1) */
                    idx = n_new - 1;
                    f = 1.0f;
                }
                const float *a = s_src + 2 * idx;
                s_tmp[2 * (start + i)] = a[0] + (a[2] - a[0]) * f;
                s_tmp[2 * (start + i) + 1] = a[1] + (a[3] - a[1]) * f;
            }
            frac = frac + (double)n_out * ratio - (double)n_new;
            hist_l = s_src[2 * n_new];
            hist_r = s_src[2 * n_new + 1];
            consumed += n_new;
        }

        /* gain, fondu de sortie, bip, conversion, vumètre */
        float peak = 0.0f, sumsq = 0.0f;
        const int64_t block_now = esp_timer_get_time();
        const bool beep_on = block_now < beep_until;
        const double beep_step = 2.0 * M_PI * beep_freq / (double)s_rate;
        for (int i = 0; i < BLOCK; ++i) {
            if (gain_steps) {
                gain += gain_inc;
                if (--gain_steps == 0)
                    gain = gain_target;
            }
            float g = gain;
            if (fading) {
                fade -= fade_inc;
                if (fade <= 0.0f) {
                    fade = 0.0f;
                }
                g *= fade;
            }
            float l = s_tmp[2 * i] * g;
            float r = s_tmp[2 * i + 1] * g;
            if (beep_on) {
                float b;
                if (beep_blink) {
                    const int64_t t_rel = block_now - ident_start + ((int64_t)i * 1000000) / (int64_t)s_rate;
                    b = ident_sample(t_rel, &beep_phase, s_rate);
                } else {
                    b = BEEP_AMPLITUDE * (float)sin(beep_phase);
                    beep_phase += beep_step;
                }
                l += b;
                r += b;
            }
            if (s_diag_mode == 1) { /* sinus 1 kHz de test, remplace tout le reste */
                l = r = s_diag_amp * (float)sin(diag_phase);
                diag_phase += 2.0 * M_PI * (double)s_diag_freq / (double)s_rate;
                if (diag_phase > 2.0 * M_PI)
                    diag_phase -= 2.0 * M_PI;
            } else if (s_diag_mode == 2) { /* 1 LSB continu : « presque silence » non nul */
                l = r = 1.0f / 8388607.0f;
            }
            float m = fabsf(0.5f * (l + r));
            if (m > peak)
                peak = m;
            sumsq += m * m;
            if (s_diag_mode == 3) { /* motif binaire connu pour la sonde I2S */
                s_out[2 * i] = (int32_t)0x12345678;
                s_out[2 * i + 1] = (int32_t)0x9ABCDEF0;
            } else {
                s_out[2 * i] = to_i32(l);
                s_out[2 * i + 1] = to_i32(r);
            }
        }
        if (beep_phase > 2.0 * M_PI)
            beep_phase = fmod(beep_phase, 2.0 * M_PI);
        if (fading && fade <= 0.0f) {
            fading = false;
            portENTER_CRITICAL(&s_ctl_mux);
            if (s_ctl.gen == c.gen) {
                s_ctl.state = MAPA_STATE_IDLE;
                s_ctl.stop_pending = false;
            }
            portEXIT_CRITICAL(&s_ctl_mux);
            ESP_LOGI(TAG, "stop (fondu terminé)");
        }

        portENTER_CRITICAL(&s_misc_mux);
        if (peak > s_meter_peak)
            s_meter_peak = peak;
        s_meter_sumsq += sumsq;
        s_meter_n += BLOCK;
        portEXIT_CRITICAL(&s_misc_mux);

        size_t wrote = 0;
        i2s_channel_write(s_tx, s_out, sizeof s_out, &wrote, portMAX_DELAY);
        s_written += wrote / BYTES_PER_FRAME;
    }
}

/* ======================================================================== */
/* API                                                                      */
/* ======================================================================== */
esp_err_t audio_engine_start(mapa_codec_t codec)
{
    uint32_t cap = RING_FRAMES_PSRAM;
    s_ring.buf = heap_caps_malloc((size_t)cap * 2 * sizeof(float), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_ring.buf) {
        cap = RING_FRAMES_IRAM;
        s_ring.buf = heap_caps_malloc((size_t)cap * 2 * sizeof(float), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        ESP_LOGW(TAG, "pas de PSRAM : anneau réduit à %u trames", (unsigned)cap);
    }
    if (!s_ring.buf)
        return ESP_ERR_NO_MEM;
    s_ring.cap = cap;

    s_reader_q = xQueueCreate(4, sizeof(open_cmd_t));
    s_codec_type = codec;
    ESP_ERROR_CHECK(i2s_setup(codec));
    xTaskCreatePinnedToCore(audio_task, "audio_out", 6144, NULL, configMAX_PRIORITIES - 2, NULL, 1);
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
    open_cmd_t cmd = {.t_start = t_start_master, .pos = pos_smp < 0 ? 0 : pos_smp, .loop = loop};
    snprintf(cmd.file, sizeof cmd.file, "%s", file ? file : "");
    portENTER_CRITICAL(&s_ctl_mux);
    cmd.gen = ++s_gen_counter;
    s_ctl.req_gen = cmd.gen;
    s_ctl.state = MAPA_STATE_IDLE; /* le lecteur publiera ARMED une fois prêt */
    s_ctl.stop_pending = false;
    portEXIT_CRITICAL(&s_ctl_mux);
    if (xQueueSend(s_reader_q, &cmd, 0) != pdTRUE)
        ESP_LOGE(TAG, "file du lecteur pleine, play ignoré");
}

void audio_stop(int64_t t_master, int fade_ms)
{
    portENTER_CRITICAL(&s_ctl_mux);
    s_ctl.req_gen = 0; /* annule une lecture en cours de préparation */
    if (s_ctl.state == MAPA_STATE_PLAYING) {
        s_ctl.stop_pending = true;
        s_ctl.t_stop_master = t_master;
        s_ctl.fade_frames = (uint32_t)((int64_t)(fade_ms < 1 ? 1 : fade_ms) * s_rate / 1000);
    } else {
        s_ctl.state = MAPA_STATE_IDLE;
    }
    portEXIT_CRITICAL(&s_ctl_mux);
}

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
    s_beep_blink = true;
    portEXIT_CRITICAL(&s_misc_mux);
}

void audio_beep(float freq_hz, int duration_ms)
{
    portENTER_CRITICAL(&s_misc_mux);
    s_beep_until_us = esp_timer_get_time() + (int64_t)duration_ms * 1000;
    s_beep_freq = freq_hz;
    s_beep_blink = false;
    portEXIT_CRITICAL(&s_misc_mux);
}

mapa_state_t audio_state(void)
{
    portENTER_CRITICAL(&s_ctl_mux);
    mapa_state_t s = s_ctl.state;
    portEXIT_CRITICAL(&s_ctl_mux);
    return s;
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

float audio_get_rate_ppm(void) { return s_rate_ppm; }

void audio_diag_tone_freq(float freq_hz) { s_diag_freq = freq_hz; }

void audio_diag_tone(int mode, float dbfs)
{
    s_diag_amp = powf(10.0f, dbfs / 20.0f);
    s_diag_mode = mode;
    ESP_LOGW(TAG, "diagnostic : %s", mode == 1 ? "sinus 1 kHz" : mode == 2 ? "1 LSB continu" : "arrêt");
}

/* Sonde I2S : la carte relit ses propres broches BCLK / WS / DOUT à pleine
 * vitesse pendant qu'elle émet un motif connu (G = 0x12345678, D = 0x9ABCDEF0),
 * puis journalise le train de bits vu à chaque front montant de BCLK (instant
 * où le codec échantillonne). Permet de vérifier le cadrage réel. */
void audio_diag_probe(void)
{
    const int pin_bclk = BOARD_I2S_BCLK, pin_ws = BOARD_I2S_WS_ES8388, pin_d = BOARD_I2S_DOUT_ES8388;
    gpio_ll_input_enable(&GPIO, pin_bclk);
    gpio_ll_input_enable(&GPIO, pin_ws);
    gpio_ll_input_enable(&GPIO, pin_d);
    gpio_ll_input_enable(&GPIO, BOARD_I2S_MCLK);
    const int prev_mode = s_diag_mode;
    s_diag_mode = 3;
    vTaskDelay(pdMS_TO_TICKS(80));
    const int N = 12000;
    uint32_t *buf = heap_caps_malloc(N * sizeof(uint32_t), MALLOC_CAP_INTERNAL);
    if (!buf) {
        s_diag_mode = prev_mode;
        return;
    }
    static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
    const int64_t t0 = esp_timer_get_time();
    portENTER_CRITICAL(&mux);
    for (int i = 0; i < N; ++i)
        buf[i] = REG_READ(GPIO_IN_REG);
    portEXIT_CRITICAL(&mux);
    const int64_t dt = esp_timer_get_time() - t0;
    s_diag_mode = prev_mode;

    /* bits vus aux fronts montants de BCLK */
    static char ws[400], d[400];
    int nb = 0, rises = 0, min_gap = N, max_gap = 0, last_rise = -1;
    int prev = (int)((buf[0] >> pin_bclk) & 1);
    for (int i = 1; i < N; ++i) {
        const int b = (int)((buf[i] >> pin_bclk) & 1);
        if (!prev && b) {
            if (last_rise >= 0) {
                const int gap = i - last_rise;
                if (gap < min_gap)
                    min_gap = gap;
                if (gap > max_gap)
                    max_gap = gap;
            }
            last_rise = i;
            ++rises;
            if (nb < (int)sizeof ws - 1) {
                ws[nb] = (char)('0' + ((buf[i] >> pin_ws) & 1));
                d[nb] = (char)('0' + ((buf[i] >> pin_d) & 1));
                ++nb;
            }
        }
        prev = b;
    }
    ws[nb] = d[nb] = '\0';
    int mclk_tr = 0;
    for (int i = 1; i < N; ++i)
        mclk_tr += (int)(((buf[i] ^ buf[i - 1]) >> BOARD_I2S_MCLK) & 1);
    const int mclk_level = (int)((buf[0] >> BOARD_I2S_MCLK) & 1);
    free(buf);
    ESP_LOGW(TAG, "sonde MCLK (GPIO%d) : %d transitions en %d lectures (niveau initial %d) — 0 = MCLK ABSENTE",
             BOARD_I2S_MCLK, mclk_tr, N, mclk_level);
    ESP_LOGW(TAG, "sonde I2S : %d lectures en %lld us (%.1f MHz), %d fronts BCLK (%.3f MHz), écart %d..%d lectures",
             N, (long long)dt, dt > 0 ? (double)N / (double)dt : 0.0, rises, dt > 0 ? (double)rises / (double)dt : 0.0,
             min_gap, max_gap);
    /* aligne sur le premier front où WS passe de 1 à 0 (début du canal gauche) */
    int start = 0;
    for (int k = 1; k < nb; ++k)
        if (ws[k - 1] == '1' && ws[k] == '0') {
            start = k;
            break;
        }
    for (int k = start; k + 16 <= nb && k < start + 192; k += 16) {
        char a[24], b2[24];
        memcpy(a, ws + k, 16);
        a[16] = '\0';
        memcpy(b2, d + k, 16);
        b2[16] = '\0';
        ESP_LOGW(TAG, "sonde bit %3d  WS %s  D %s", k - start, a, b2);
    }
}

int audio_diag_variant_count(void)
{
    return N_VARIANTS;
}

void audio_diag_variant(int v)
{
    if (v < 0 || v >= N_VARIANTS)
        v = 0;
    s_variant = v;
    s_reconfig_req = true;
}

void audio_diag_clock(bool apll)
{
    s_use_apll = apll;
    s_reconfig_req = true;
}

void audio_get_stats(uint32_t *sync_corrections, uint32_t *sd_underruns, uint32_t *i2s_underruns,
                     int32_t *last_error_frames)
{
    *sync_corrections = s_sync_corrections;
    *sd_underruns = s_sd_underruns;
    *i2s_underruns = s_i2s_underruns;
    *last_error_frames = s_last_err;
}
