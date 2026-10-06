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
// Expander reads driven by its INT line
// ---------------------------------------------------------------------------
// The expander pulls INT (open drain) low after an input changed and releases it when the
// port is read. With an INT line the expander is read only when INT is low, while one of
// its keys is busy (pressed or debouncing), after a failed read, and at least every
// INPUT_EXP_FALLBACK_MS (a change can be lost: a PCF8574 also clears INT on a port write).
// The line is given up (stuck: read on every poll, fast polling for good) when it stays low
// across successful reads for INPUT_INT_STUCK_MS (floating or shorted), or when fallback
// reads find INPUT_INT_MISSED_MAX changed levels that INT did not announce (the wire is
// missing and the pull-up holds the pin high: only 100 ms polling would see short taps).
#define INPUT_EXP_FALLBACK_MS 100
#define INPUT_INT_STUCK_MS 200
#define INPUT_INT_MISSED_MAX 2

typedef struct {
    bool has_int;         // an INT line is configured
    bool stuck;           // INT given up: read on every poll
    bool retry;           // the last read failed
    bool low_timing;      // INT seen low right after successful reads since low_since_ms
    uint8_t missed;       // changes found by fallback reads without INT
    uint32_t low_since_ms;
    uint32_t last_read_ms;
} exp_sched_t;

typedef enum {
    EXP_READ_NONE = 0,
    EXP_READ_ALWAYS,    // no usable INT line: every poll
    EXP_READ_INT,       // INT is low (or the last read failed)
    EXP_READ_BUSY,      // a key on the expander is held or debouncing
    EXP_READ_FALLBACK,  // INT high and idle: the periodic safety read
} exp_read_t;

void exp_sched_init(exp_sched_t *s, bool has_int, uint32_t now_ms);
// int_low: INT level now (ignored without INT). busy: a key on the expander is pressed or
// debouncing. Whether (and why) the expander should be read in this poll.
exp_read_t exp_sched_reason(const exp_sched_t *s, bool int_low, bool busy, uint32_t now_ms);
// True when the expander should be read in this poll.
bool exp_sched_should_read(const exp_sched_t *s, bool int_low, bool busy, uint32_t now_ms);
// After a read: ok = it succeeded, int_low_after = INT sampled right after it. Returns true
// when this call found the line stuck (log it once).
bool exp_sched_after_read(exp_sched_t *s, bool ok, bool int_low_after, uint32_t now_ms);
// After a successful read for `why`: changed = the levels differ from the previous read.
// Returns true when this call gave the INT line up (log it once).
bool exp_sched_note_levels(exp_sched_t *s, exp_read_t why, bool changed);
// Without a usable INT line: read on every poll (and, when stuck, poll fast).
static inline bool exp_sched_int_usable(const exp_sched_t *s) { return s->has_int && !s->stuck; }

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
