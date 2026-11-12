/*
 * Pilote codec minimal : scan I2C, ES8388 (DAC seul), AC101 à écrire.
 * Séquence ES8388 inspirée d'ESP-ADF (components/audio_hal/driver/es8388).
 */
#include "codec.h"

#include <stdio.h>

#include "board.h"
#include "driver/i2c_master.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "codec";

static i2c_master_bus_handle_t s_bus;
static i2c_master_dev_handle_t s_dev;
static mapa_codec_t s_codec = MAPA_CODEC_NONE;

/* Registres ES8388 */
enum {
    ES_CONTROL1 = 0x00,
    ES_CONTROL2 = 0x01,
    ES_CHIPPOWER = 0x02,
    ES_ADCPOWER = 0x03,
    ES_DACPOWER = 0x04,
    ES_MASTERMODE = 0x08,
    ES_DACCONTROL1 = 0x17,
    ES_DACCONTROL2 = 0x18,
    ES_DACCONTROL3 = 0x19,
    ES_DACCONTROL4 = 0x1A,
    ES_DACCONTROL5 = 0x1B,
    ES_DACCONTROL16 = 0x26,
    ES_DACCONTROL17 = 0x27,
    ES_DACCONTROL20 = 0x2A,
    ES_DACCONTROL21 = 0x2B,
    ES_DACCONTROL23 = 0x2D,
    ES_DACCONTROL24 = 0x2E, /* LOUT1 vol */
    ES_DACCONTROL25 = 0x2F, /* ROUT1 vol */
    ES_DACCONTROL26 = 0x30, /* LOUT2 vol */
    ES_DACCONTROL27 = 0x31, /* ROUT2 vol */
};

static esp_err_t bus_init(void)
{
    if (s_bus)
        return ESP_OK;
    i2c_master_bus_config_t cfg = {
        .i2c_port = I2C_NUM_0,
        .sda_io_num = BOARD_I2C_SDA,
        .scl_io_num = BOARD_I2C_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    return i2c_new_master_bus(&cfg, &s_bus);
}

static esp_err_t wr(uint8_t reg, uint8_t val)
{
#if CONFIG_MAPA_CODEC_FROZEN
    static bool warned;
    if (!warned) {
        warned = true;
        ESP_LOGW(TAG, "CODEC FIGÉ (diagnostic) : écriture reg 0x%02x=0x%02x ignorée, comme les suivantes", reg, val);
    }
    return ESP_OK;
#endif
    uint8_t buf[2] = {reg, val};
    esp_err_t err = i2c_master_transmit(s_dev, buf, sizeof buf, 50);
    if (err != ESP_OK)
        ESP_LOGE(TAG, "écriture reg 0x%02x échouée : %s", reg, esp_err_to_name(err));
    return err;
}

static esp_err_t rd(uint8_t reg, uint8_t *val)
{
    return i2c_master_transmit_receive(s_dev, &reg, 1, val, 1, 50);
}

mapa_codec_t codec_detect(void)
{
    if (bus_init() != ESP_OK) {
        ESP_LOGE(TAG, "bus I2C indisponible");
        return MAPA_CODEC_NONE;
    }
    char found[128] = "";
    size_t n = 0;
    for (uint16_t a = 0x08; a < 0x78; ++a) {
        if (i2c_master_probe(s_bus, a, 20) == ESP_OK && n < sizeof found - 6)
            n += (size_t)snprintf(found + n, sizeof found - n, " 0x%02x", a);
    }
    ESP_LOGI(TAG, "scan I2C (SDA %d, SCL %d) :%s", BOARD_I2C_SDA, BOARD_I2C_SCL, n ? found : " aucun périphérique");

    if (i2c_master_probe(s_bus, BOARD_I2C_ADDR_ES8388, 20) == ESP_OK)
        s_codec = MAPA_CODEC_ES8388;
    else if (i2c_master_probe(s_bus, BOARD_I2C_ADDR_AC101, 20) == ESP_OK)
        s_codec = MAPA_CODEC_AC101;
    else
        s_codec = MAPA_CODEC_NONE;

    ESP_LOGW(TAG, "CODEC DÉTECTÉ : %s",
             s_codec == MAPA_CODEC_ES8388 ? "ES8388 (0x10)" : s_codec == MAPA_CODEC_AC101 ? "AC101 (0x1A)" : "AUCUN");

    if (s_codec != MAPA_CODEC_NONE) {
        i2c_device_config_t dcfg = {
            .dev_addr_length = I2C_ADDR_BIT_LEN_7,
            .device_address = s_codec == MAPA_CODEC_ES8388 ? BOARD_I2C_ADDR_ES8388 : BOARD_I2C_ADDR_AC101,
            .scl_speed_hz = 100000,
        };
        if (i2c_master_bus_add_device(s_bus, &dcfg, &s_dev) != ESP_OK)
            s_codec = MAPA_CODEC_NONE;
    }
    if (s_codec == MAPA_CODEC_ES8388) {
        /* état des registres AVANT notre initialisation : après un reflash sans
         * coupure d'alimentation, c'est la configuration laissée par le firmware
         * précédent (ex. firmware d'usine Ai-Thinker) */
        char line[200];
        for (int base = 0; base <= 0x3F; base += 16) {
            size_t n = (size_t)snprintf(line, sizeof line, "regs 0x%02x:", base);
            for (int r = base; r < base + 16 && r <= 0x3F; ++r) {
                uint8_t v = 0;
                if (rd((uint8_t)r, &v) == ESP_OK)
                    n += (size_t)snprintf(line + n, sizeof line - n, " %02x", v);
                else
                    n += (size_t)snprintf(line + n, sizeof line - n, " ??");
            }
            ESP_LOGW(TAG, "ES8388 avant init %s", line);
        }
    }
    return s_codec;
}

static int s_init_flags;

static esp_err_t es8388_init(void)
{
    esp_err_t e = ESP_OK;
    e |= wr(ES_DACCONTROL3, 0x04);  /* mute pendant la config */
    e |= wr(ES_CONTROL2, 0x50);
    e |= wr(ES_CHIPPOWER, 0x00);    /* tout alimenté */
    if (!(s_init_flags & 1)) {
        e |= wr(0x35, 0xA0);        /* DLL interne désactivée (cf. ADF) */
        e |= wr(0x37, 0xD0);
        e |= wr(0x39, 0xD0);
    }
    e |= wr(ES_MASTERMODE, 0x00);   /* codec esclave I2S */
    e |= wr(ES_DACPOWER, 0xC0);     /* DAC et sorties coupés le temps de régler */
    e |= wr(ES_CONTROL1, 0x12);
    e |= wr(ES_DACCONTROL1, 0x18);  /* I2S, mots de 16 bits lus en tête des créneaux de 32 bits */
    e |= wr(ES_DACCONTROL2, 0x00);  /* simple vitesse, MCLK = 128 fs (cf. audio_engine.c : à 256 fs,
                                     * bruit blanc énorme dès que le signal n'est pas nul) */
    e |= wr(ES_DACCONTROL16, 0x00);
    e |= wr(ES_DACCONTROL17, 0x90); /* DAC gauche -> mixeur gauche, 0 dB */
    e |= wr(ES_DACCONTROL20, 0x90); /* DAC droit -> mixeur droit, 0 dB */
    e |= wr(ES_DACCONTROL21, (s_init_flags & 2) ? 0x00 : 0x80); /* même LRCK ADC/DAC */
    e |= wr(ES_DACCONTROL23, 0x00);
    e |= wr(ES_DACCONTROL4, 0x00);  /* volume numérique DAC 0 dB */
    e |= wr(ES_DACCONTROL5, 0x00);
    e |= codec_set_output_volume(0x1E);
    /* ADC configuré comme dans ESP-ADF, même s'il ne sert pas : avec
     * DACCONTROL21 = 0x80, le LRCK interne est celui de l'ADC, dont le format
     * (16 bits) et le rapport d'horloge (256) doivent donc être corrects.
     * Laisser l'ADC éteint avec ses réglages par défaut faisait suspecter un
     * DAC mal cadencé (bruit énorme dès que le signal n'est pas nul). */
    e |= wr(ES_ADCPOWER, 0xFF);
    e |= wr(0x09, 0x00);            /* ADCCONTROL1 : PGA micro 0 dB */
    e |= wr(0x0A, 0x00);            /* ADCCONTROL2 : LIN1/RIN1 */
    e |= wr(0x0B, 0x02);            /* ADCCONTROL3 */
    e |= wr(0x0C, 0x0C);            /* ADCCONTROL4 : I2S 16 bits */
    e |= wr(0x0D, 0x00);            /* ADCCONTROL5 : simple vitesse, MCLK = 128 fs */
    e |= wr(0x10, 0x00);            /* volume numérique ADC 0 dB */
    e |= wr(0x11, 0x00);
    e |= wr(ES_ADCPOWER, 0x09);     /* ADC alimenté, MICBIAS coupé (comme ADF) */
    e |= wr(ES_DACPOWER, 0x3C);     /* DAC + LOUT1/ROUT1 (casque) + LOUT2/ROUT2 (HP) */
    /* redémarre la machine d'état pour prendre en compte DACCONTROL21 */
    e |= wr(ES_CHIPPOWER, 0xF0);
    vTaskDelay(pdMS_TO_TICKS(5));
    e |= wr(ES_CHIPPOWER, 0x00);

    uint8_t check = 0;
    if (rd(ES_DACCONTROL1, &check) == ESP_OK)
        ESP_LOGI(TAG, "ES8388 relu DACCONTROL1 = 0x%02x (attendu 0x18, 16 bits)", check);
    return e == ESP_OK ? ESP_OK : ESP_FAIL;
}

esp_err_t codec_init_variant(mapa_codec_t codec, int flags)
{
    s_init_flags = flags;
    esp_err_t e = codec_init(codec);
    s_init_flags = 0;
    ESP_LOGW(TAG, "codec réinitialisé, variante %d (%s%s)", flags, (flags & 1) ? "DLL active " : "",
             (flags & 2) ? "LRCK séparés" : "");
    return e;
}

esp_err_t codec_init(mapa_codec_t codec)
{
    switch (codec) {
    case MAPA_CODEC_ES8388:
        return es8388_init();
    case MAPA_CODEC_AC101:
        /* TODO phase 0 : pilote AC101 (horloges PLL depuis BCLK, I2S esclave,
         * sorties HP/casque). À écrire si le lot reçu est en AC101. */
        ESP_LOGE(TAG, "AC101 détecté : pilote pas encore écrit, pas de son");
        return ESP_ERR_NOT_SUPPORTED;
    default:
        return ESP_ERR_NOT_FOUND;
    }
}

esp_err_t codec_mute(bool mute)
{
    if (s_codec != MAPA_CODEC_ES8388)
        return ESP_ERR_NOT_SUPPORTED;
    uint8_t v = 0;
    if (rd(ES_DACCONTROL3, &v) != ESP_OK)
        return ESP_FAIL;
    v = (uint8_t)((v & ~0x04) | (mute ? 0x04 : 0x00));
    return wr(ES_DACCONTROL3, v);
}

esp_err_t codec_read_reg(uint8_t reg, uint8_t *val)
{
    if (s_codec != MAPA_CODEC_ES8388)
        return ESP_ERR_NOT_SUPPORTED;
    return rd(reg, val);
}

esp_err_t codec_write_reg(uint8_t reg, uint8_t val)
{
    if (s_codec == MAPA_CODEC_NONE)
        return ESP_ERR_INVALID_STATE;
    esp_err_t e = wr(reg, val);
    uint8_t back = 0;
    rd(reg, &back);
    ESP_LOGW(TAG, "diagnostic : reg 0x%02x <- 0x%02x (relu 0x%02x)", reg, val, back);
    return e;
}

esp_err_t codec_set_route(int route)
{
    if (s_codec != MAPA_CODEC_ES8388)
        return ESP_ERR_NOT_SUPPORTED;
    /* DACPOWER : bits 5/4 = LOUT1/ROUT1, bits 3/2 = LOUT2/ROUT2 (1 = actif) */
    const uint8_t v = route == 1 ? 0x30 : route == 2 ? 0x0C : 0x3C;
    return wr(ES_DACPOWER, v);
}

esp_err_t codec_set_output_volume(uint8_t reg_value)
{
    if (s_codec != MAPA_CODEC_ES8388)
        return ESP_ERR_NOT_SUPPORTED;
    if (reg_value > 0x21)
        reg_value = 0x21;
    esp_err_t e = ESP_OK;
    e |= wr(ES_DACCONTROL24, reg_value);
    e |= wr(ES_DACCONTROL25, reg_value);
    e |= wr(ES_DACCONTROL26, reg_value);
    e |= wr(ES_DACCONTROL27, reg_value);
    return e == ESP_OK ? ESP_OK : ESP_FAIL;
}
