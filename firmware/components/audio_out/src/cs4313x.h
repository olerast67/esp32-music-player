// SPDX-License-Identifier: Apache-2.0
// Cirrus Logic CS43131 (DAC + headphone amplifier) and CS43198 (line DAC) control over I2C,
// written from the datasheets DS1155F2 and DS1156F2. NOT YET TESTED ON HARDWARE.
//
// Clocking (docs/RESEARCH.md section 5.2, variant A): the ESP32 is the I2S master, the DAC
// ASP is a slave with 32-bit slots, and the ESP32 feeds MCLK (22.5792 or 24.576 MHz, from
// APLL) into XTI/MCLK. The DAC hangs until RESET if MCLK_INT disappears while it runs from
// the MCLK pin (DS1155F2 section 4.6.1), so the chip is always moved to its internal RC
// oscillator (RCO) before the ESP32 touches its clocks, and back afterwards.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "board.h"
#include "driver/i2c_master.h"
#include "wired_plan.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct cs4313x cs4313x_t;

// Drives the RESET line when it is not a plain GPIO (Pro: I/O expander). assert = RESET low.
typedef void (*cs4313x_reset_fn_t)(bool assert, void *user);

typedef struct {
    i2c_master_bus_handle_t bus;
    uint32_t scl_hz;          // 400 kHz on both boards; the chip supports up to 1 MHz
    int8_t reset_gpio;        // direct RESET GPIO, -1 if none
    board_dac_t expected;     // BOARD_DAC_CS43131 or BOARD_DAC_CS43198
} cs4313x_config_t;

// Allocate the driver state. Touches no hardware.
int cs4313x_create(const cs4313x_config_t *cfg, cs4313x_t **out);
void cs4313x_destroy(cs4313x_t *d);
void cs4313x_set_reset_hook(cs4313x_t *d, cs4313x_reset_fn_t fn, void *user);

// Reset, find the chip on 0x30..0x33 (ADR pin strap, section 4.13.1), check the device ID
// and load the static configuration with the output powered down and MCLK_INT on RCO.
// Safe to call again (does nothing once the chip is known). No MCLK needed.
int cs4313x_probe(cs4313x_t *d);
bool cs4313x_present(const cs4313x_t *d);
uint32_t cs4313x_chip_id(const cs4313x_t *d);  // 0x43131, 0x43198, 0 before probe

// Start playback for plan (MCLK from the ESP32 must already be running at plan->dac_mclk_hz,
// BCK/LRCK may start later): ASP slave setup, MCLK_INT to the MCLK pin, ASP and HP power-up
// with the pop-free sequence of Example 5-5. The PCM mute state is left as it was (muted
// after probe).
int cs4313x_start(cs4313x_t *d, const wired_clock_plan_t *plan);
// PCM power-down (Example 5-3) and MCLK_INT back to RCO (Example 5-16 steps 1-4). After this
// the ESP32 may change or stop MCLK.
int cs4313x_stop(cs4313x_t *d);
bool cs4313x_running(const cs4313x_t *d);

// PCM volume code (see cs4313x_volume_code), both channels.
int cs4313x_set_volume(cs4313x_t *d, uint8_t code);
// mute = true: zero-cross mute (quick, click-free); false: soft-ramp unmute.
int cs4313x_mute(cs4313x_t *d, bool mute);
// Headphone plug state from the HP_DETECT pin (debounced, section 4.5.1).
int cs4313x_hp_detect(cs4313x_t *d, bool *plugged);

#ifdef __cplusplus
}
#endif
