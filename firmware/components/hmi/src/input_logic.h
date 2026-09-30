// SPDX-License-Identifier: Apache-2.0
// Portable input logic, no ESP-IDF: level debouncing (buttons, HOLD switch, headphone jack),
// short/long press and auto-repeat for buttons, detent counting and acceleration for the
// wheel. input.c feeds raw samples from GPIO, the I/O expander and PCNT; the host tests in
// test_host/ drive the same code with synthetic timelines.
//
// All times are monotonic milliseconds (uint32_t, wrap-safe comparisons).
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "board.h"
#include "ui/ui.h"

#ifdef __cplusplus
extern "C" {
#endif

#define INPUT_DEBOUNCE_MS 20          // buttons: level must be stable this long
#define INPUT_LONG_PRESS_MS 600       // long press threshold
#define INPUT_VOL_REPEAT_DELAY_MS 400 // VOL+/-: first repeat after the press
#define INPUT_VOL_REPEAT_MS 150       // VOL+/-: repeat period
#define INPUT_SEEK_REPEAT_MS 250      // NEXT/PREV long: repeat period while held
#define INPUT_ROTATE_MAX_STEPS 64     // cap of one UI_IN_ROTATE event (after acceleration)
#define INPUT_ACCEL_MAX 8             // largest acceleration factor

// Wrap-safe "now is at or after t".
static inline bool input_time_reached(uint32_t now_ms, uint32_t t_ms) { return (int32_t)(now_ms - t_ms) >= 0; }

// ---------------------------------------------------------------------------
// Level debouncer: the stable level changes only after the new level was seen in
// every sample for at least debounce_ms.
// ---------------------------------------------------------------------------
typedef struct {
    bool stable;             // debounced level
    bool pending;            // a level different from `stable` is being timed
    uint32_t since_ms;       // first sample with the pending level
    uint32_t changed_at_ms;  // since_ms of the last accepted change (start of the stable level)
    uint16_t debounce_ms;
} level_debounce_t;

void level_debounce_init(level_debounce_t *d, bool level, uint16_t debounce_ms, uint32_t now_ms);
// Returns true when this sample changed the stable level.
bool level_debounce_update(level_debounce_t *d, bool level, uint32_t now_ms);

// ---------------------------------------------------------------------------
// Buttons
// ---------------------------------------------------------------------------
typedef enum {
    BTN_BEHAVIOR_NONE = 0,  // not a button (HOLD switch, unknown)
    BTN_BEHAVIOR_CLICK,     // short event on release; long event once at INPUT_LONG_PRESS_MS
    BTN_BEHAVIOR_SEEK,      // like CLICK, but the long event repeats every INPUT_SEEK_REPEAT_MS
    BTN_BEHAVIOR_REPEAT,    // event on press, then every INPUT_VOL_REPEAT_MS after INPUT_VOL_REPEAT_DELAY_MS
} btn_behavior_t;

typedef struct {
    btn_behavior_t behavior;
    ui_input_type_t short_type;  // CLICK/SEEK: release before long; REPEAT: every event
    ui_input_type_t long_type;   // CLICK/SEEK only
} btn_action_t;

// Semantic mapping of a logical button. The wheel tilts map like an iPod: UP = BACK,
// DOWN = PLAY, LEFT = PREV, RIGHT = NEXT. BTN_HOLD returns BTN_BEHAVIOR_NONE.
btn_action_t input_button_action(board_button_t button);

typedef struct {
    level_debounce_t deb;  // stable = pressed
    btn_action_t action;
    uint32_t pressed_at_ms;
    uint32_t next_repeat_ms;
    bool long_fired;
    bool suppressed;  // held when the machine started (wake button): silent until released
} btn_machine_t;

// pressed_now: raw level at start. A button that is already held is ignored until it is
// released, so the button that woke the player does not also act in the UI.
void btn_machine_init(btn_machine_t *m, btn_action_t action, bool pressed_now, uint32_t now_ms);
// Feed one raw sample; writes at most max_out events and returns how many.
int btn_machine_update(btn_machine_t *m, bool raw_pressed, uint32_t now_ms, ui_input_t *out, int max_out);
// Pressed or in the middle of debouncing (the input task keeps fast polling while true).
bool btn_machine_busy(const btn_machine_t *m);

// ---------------------------------------------------------------------------
// Wheel
// ---------------------------------------------------------------------------
// Difference between two readings of a counter that wraps to 0 at +-modulus (ESP32 PCNT
// resets to 0 when it reaches its high/low limit). Valid while |true delta| < modulus / 2.
int32_t encoder_wrap_delta(int32_t prev, int32_t now, int32_t modulus);

// Acceleration factor for the average interval between detents in one direction:
// < 25 ms x8, < 50 ms x4, < 100 ms x2, otherwise x1.
int encoder_accel_multiplier(uint32_t interval_ms);

typedef struct {
    int32_t residue;            // counts not converted to detents yet
    uint8_t counts_per_detent;  // 4 for EC11 (full quadrature cycle per click), 2 for ALPS RKJXT
    int8_t last_dir;
    bool have_last;
    uint32_t last_detent_ms;
} encoder_accel_t;

void encoder_accel_init(encoder_accel_t *e, uint8_t counts_per_detent);
// Forget the partial detent and the speed history (after the counter was restarted).
void encoder_accel_reset(encoder_accel_t *e);
// Feed a signed count delta (x4 quadrature counts). Returns accelerated steps, the sign
// follows the counter direction, magnitude capped at INPUT_ROTATE_MAX_STEPS.
int32_t encoder_accel_update(encoder_accel_t *e, int32_t delta_counts, uint32_t now_ms);

#ifdef __cplusplus
}
#endif
