// SPDX-License-Identifier: Apache-2.0
// Human-machine interface hardware: shared I2C bus, button expander, display + LVGL
// port, wheel/encoder and buttons, battery gauge, power management.
//
// Start-up order: hmi_init() -> display_init() -> battery_init() -> input_init() ->
// power_init(). Every part degrades gracefully when its chip is missing (logged).
#pragma once

#include "board.h"
#include "core/platform_types.h"
#include "driver/i2c_master.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "lvgl.h"
#include "ui/ui.h"

#ifdef __cplusplus
extern "C" {
#endif

// ---- I2C bus and expander (call first) --------------------------------------
// Creates the I2C master bus on the board pins and probes the button expander
// (PCF8574 or TCA9535). A missing expander is logged, not an error.
esp_err_t hmi_init(const board_config_t *board);
i2c_master_bus_handle_t hmi_i2c_bus(void);  // NULL if the board has no I2C

// True when the expander answered at init.
bool hmi_expander_present(void);
// Read all expander pins: bit n = level of pin n (PCF8574 reports bits 8..15 as 1).
esp_err_t hmi_expander_read(uint16_t *levels);
// Drive one expander pin as an output (Pro: SD power bit 8, card-reader mux bit 9, DAC
// RESET bit 10). On a PCF8574 "high" is the weak quasi-bidirectional pull-up. The pin is
// no longer read as a button. Thread-safe.
esp_err_t hmi_expander_set_output(uint8_t bit, bool level);

// ---- display -----------------------------------------------------------------
// esp_lcd SPI panel (ST7789) + LVGL 9 display with two partial buffers of
// 320 x 10 px in internal DMA RAM. The caller runs lv_timer_handler() in its task.
// Calls lv_init() if LVGL is not initialized yet and installs the LVGL tick source
// (esp_timer). The screen is cleared to black; the backlight stays off until
// display_set_backlight(). Returns NULL on failure.
// display_* functions must be called from the task that runs lv_timer_handler().
lv_display_t *display_init(const board_config_t *board);
// 0 = backlight off and panel asleep (SLPIN, ~15 uA). A non-zero value wakes the panel
// if needed and turns the backlight on once a fresh frame has been sent (no stale image).
// Percent is perceptual (gamma 2.2 on a 5 kHz, 10-bit PWM).
void display_set_backlight(uint8_t percent);
// Panel sleep in/out + backlight. Waking restores the last non-zero brightness.
void display_sleep(bool sleep);

// ---- input -------------------------------------------------------------------
// Starts a task that reads the encoder (PCNT) and buttons (GPIO + expander), handles
// debounce, long press, repeat and wheel acceleration, and posts ui_input_t events.
// Returns the queue (depth 16) the UI task reads, or NULL on failure.
// While the screen is off and nothing moves, the PCNT unit is stopped (it holds an
// APB_MAX power lock) and the buttons are polled every 40 ms instead of 10 ms; the
// first wheel movement then posts UI_IN_WAKE. HOLD does not filter anything here:
// the UI decides what is allowed while HOLD is on.
QueueHandle_t input_init(const board_config_t *board);
bool input_hold_active(void);
void input_set_wheel_reverse(bool reverse);
bool input_headphones_plugged(void);  // false if the board has no detect pin

// ---- battery -----------------------------------------------------------------
void battery_init(const board_config_t *board);
void battery_get(battery_status_t *out);  // cached, refreshed every 5 s by the input task

// ---- power -------------------------------------------------------------------
// Dynamic frequency scaling with max_mhz (default 160) and automatic light sleep.
void power_init(uint32_t max_mhz);
// Temporarily hold the CPU at max frequency (decoder falls behind). Counted.
void power_boost(bool on);
// Deep sleep until the wake button is pressed. Never returns.
void power_off(const board_config_t *board) __attribute__((noreturn));

#ifdef __cplusplus
}
#endif
