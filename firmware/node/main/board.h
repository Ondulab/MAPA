/*
 * Brochage ESP32-Audio-Kit V2.2 (Ai-Thinker, module ESP32-A1S).
 *
 * Sources : schéma Ai-Thinker AudioKit V2.2 + configurations ESP-ADF /
 * arduino-audiokit. À VÉRIFIER sur la carte (phase 0) — en particulier
 * WS/DOUT qui sont permutés entre les lots ES8388 et AC101.
 *
 * DIP switch (partage GPIO SD / JTAG / touches) : pour la microSD en mode
 * 1 bit, positions 2 et 3 sur ON, 1, 4 et 5 sur OFF (à confirmer).
 */
#pragma once

#include "driver/gpio.h"

/* I2C du codec (identique ES8388 / AC101) */
#define BOARD_I2C_SDA        GPIO_NUM_33
#define BOARD_I2C_SCL        GPIO_NUM_32
#define BOARD_I2C_ADDR_ES8388 0x10
#define BOARD_I2C_ADDR_AC101  0x1A

/* I2S — lot ES8388 */
#define BOARD_I2S_MCLK       GPIO_NUM_0
#define BOARD_I2S_BCLK       GPIO_NUM_27
#define BOARD_I2S_WS_ES8388   GPIO_NUM_25
#define BOARD_I2S_DOUT_ES8388 GPIO_NUM_26
/* I2S — lot AC101 (WS et DOUT permutés) */
#define BOARD_I2S_WS_AC101    GPIO_NUM_26
#define BOARD_I2S_DOUT_AC101  GPIO_NUM_25
#define BOARD_I2S_DIN        GPIO_NUM_35

/* Ampli HP intégré (NS4150, 2 x 3 W) : niveau haut = actif */
#define BOARD_PA_ENABLE      GPIO_NUM_21
/* Détection casque (entrée seule) */
#define BOARD_HP_DETECT      GPIO_NUM_39

/* microSD, contrôleur SDMMC slot 1, broches fixes sur ESP32 :
 * CLK GPIO14, CMD GPIO15, D0 GPIO2 (D1 GPIO4, D2 GPIO12, D3 GPIO13 non
 * utilisés en mode 1 bit : on évite ainsi GPIO12, broche de strapping). */

/* Touches (KEY1..KEY6) — KEY1 sur GPIO36 (entrée seule, pull-up externe) */
#define BOARD_KEY1           GPIO_NUM_36

/* LED verte D4 */
#define BOARD_LED            GPIO_NUM_22
