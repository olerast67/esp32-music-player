// SPDX-License-Identifier: Apache-2.0
// Internal interfaces between the hmi sources (not part of the component contract).
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "hmi.h"

#ifdef __cplusplus
extern "C" {
#endif

#define HMI_I2C_TIMEOUT_MS 50

// ---- i2c.c ----------------------------------------------------------------------
// Restore the expander latch/configuration after a run of failed transfers (brown-out,
// loose wire). Safe to call from any task.
void hmi_i2c_recover(void);
// Expander bits that are configured as outputs (they are not button inputs).
uint16_t hmi_expander_output_mask(void);

// ---- display.c ------------------------------------------------------------------
// True while the screen shows something (panel awake and backlight on, or turning on).
// Also true when the display was never initialized, so input keeps fast polling.
bool display_is_awake(void);
// Backlight off, panel off and asleep, backlight pin held at its off level through deep
// sleep. No LVGL calls: safe from any task (power_off).
void display_shutdown(void);

// ---- battery.c ------------------------------------------------------------------
// Refresh the cached status (I2C or ADC) and post EV_BATTERY on a change. Called every
// 5 s by the input task. force_event posts even without a change.
void battery_service(bool force_event);

// ---- input.c --------------------------------------------------------------------
bool input_task_running(void);

#ifdef __cplusplus
}
#endif
