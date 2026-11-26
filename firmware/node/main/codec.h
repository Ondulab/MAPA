#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "mapa_protocol.h"

/* Initialise le bus I2C, journalise un scan complet et détecte le codec
 * (0x10 = ES8388, 0x1A = AC101). */
mapa_codec_t codec_detect(void);

/* Configure le codec détecté en DAC 16 bits I2S esclave, sorties casque +
 * HP. L'horloge MCLK doit déjà tourner (I2S activé). */
esp_err_t codec_init(mapa_codec_t codec);
/* Coupe/rétablit la sortie DAC (rampe interne du codec). */
esp_err_t codec_mute(bool mute);

/* Volume analogique de sortie, 0..33 (0x1E = 0 dB sur ES8388). */
esp_err_t codec_set_output_volume(uint8_t reg_value);

/* Sorties actives : 0 = LOUT1/ROUT1 (casque/ligne) + LOUT2/ROUT2 (HP),
 * 1 = casque/ligne seul, 2 = HP seuls. */
esp_err_t codec_set_route(int route);

/* Diagnostic (GET/POST /codec) : lecture et écriture brutes des registres 0x00..CODEC_REG_LAST de l'ES8388.
 * Rien n'est mémorisé : un redémarrage rétablit la configuration de codec_init. */
#define CODEC_REG_LAST 0x34
esp_err_t codec_read_reg(uint8_t reg, uint8_t *val);
esp_err_t codec_write_reg(uint8_t reg, uint8_t val);
