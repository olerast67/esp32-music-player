// SPDX-License-Identifier: Apache-2.0
// Small portable helpers shared by the hmi sources (no ESP-IDF, tested on the host).
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "board.h"

#ifdef __cplusplus
extern "C" {
#endif

#define BACKLIGHT_GAMMA 2.2f

// Perceptual brightness percent (0..100) to PWM duty (0..max_duty) with gamma 2.2.
// Any percent above 0 gives at least duty 1, 100 gives max_duty.
uint32_t backlight_duty_from_percent(uint8_t percent, uint32_t max_duty);

// True if the board table assigns the GPIO to any signal (display, SD, audio, I2C,
// expander INT, encoder, button, battery, detect pins). The wake role is not a use.
bool board_gpio_in_use(const board_config_t *b, int gpio);

// ESP32 GPIO34..39 are input-only and have no internal pull resistors.
static inline bool hmi_gpio_has_pulls(int gpio) { return gpio >= 0 && gpio < 34; }

#ifdef __cplusplus
}
#endif
