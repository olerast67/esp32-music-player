// SPDX-License-Identifier: Apache-2.0
#include "input_logic.h"

#include <stddef.h>

// ---------------------------------------------------------------------------
// Level debouncer
// ---------------------------------------------------------------------------
void level_debounce_init(level_debounce_t *d, bool level, uint16_t debounce_ms, uint32_t now_ms) {
    d->stable = level;
    d->pending = false;
    d->since_ms = now_ms;
    d->changed_at_ms = now_ms;
    d->debounce_ms = debounce_ms;
}

bool level_debounce_update(level_debounce_t *d, bool level, uint32_t now_ms) {
    if (level == d->stable) {
        d->pending = false;  // bounce back: restart timing on the next differing sample
        return false;
    }
    if (!d->pending) {
        d->pending = true;
        d->since_ms = now_ms;
    }
    if ((uint32_t)(now_ms - d->since_ms) >= d->debounce_ms) {
        d->stable = level;
        d->pending = false;
        d->changed_at_ms = d->since_ms;
        return true;
    }
    return false;
}

// ---------------------------------------------------------------------------
// Buttons
// ---------------------------------------------------------------------------
btn_action_t input_button_action(board_button_t button) {
    btn_action_t a = {BTN_BEHAVIOR_NONE, UI_IN_SELECT, UI_IN_SELECT};
    switch (button) {
    case BTN_BACK:
    case BTN_UP:  // wheel tilt up = menu / back
        a = (btn_action_t){BTN_BEHAVIOR_CLICK, UI_IN_BACK, UI_IN_BACK_LONG};
        break;
    case BTN_PLAY:
    case BTN_DOWN:  // wheel tilt down = play/pause (Pro)
        a = (btn_action_t){BTN_BEHAVIOR_CLICK, UI_IN_PLAY, UI_IN_PLAY_LONG};
        break;
    case BTN_SELECT:
        a = (btn_action_t){BTN_BEHAVIOR_CLICK, UI_IN_SELECT, UI_IN_SELECT_LONG};
        break;
    case BTN_PREV:
    case BTN_LEFT:
        a = (btn_action_t){BTN_BEHAVIOR_SEEK, UI_IN_PREV, UI_IN_PREV_LONG};
        break;
    case BTN_NEXT:
    case BTN_RIGHT:
        a = (btn_action_t){BTN_BEHAVIOR_SEEK, UI_IN_NEXT, UI_IN_NEXT_LONG};
        break;
    case BTN_VOL_UP:
        a = (btn_action_t){BTN_BEHAVIOR_REPEAT, UI_IN_VOL_UP, UI_IN_VOL_UP};
        break;
    case BTN_VOL_DOWN:
        a = (btn_action_t){BTN_BEHAVIOR_REPEAT, UI_IN_VOL_DOWN, UI_IN_VOL_DOWN};
        break;
    case BTN_HOLD:
    default:
        break;
    }
    return a;
}

void btn_machine_init(btn_machine_t *m, btn_action_t action, bool pressed_now, uint32_t now_ms) {
    level_debounce_init(&m->deb, pressed_now, INPUT_DEBOUNCE_MS, now_ms);
    m->action = action;
    m->pressed_at_ms = now_ms;
    m->next_repeat_ms = now_ms;
    m->long_fired = false;
    m->suppressed = pressed_now;
}

static int emit(ui_input_t *out, int n, int max_out, ui_input_type_t type) {
    if (out && n < max_out) {
        out[n].type = type;
        out[n].steps = 0;
        return n + 1;
    }
    return n;
}

int btn_machine_update(btn_machine_t *m, bool raw_pressed, uint32_t now_ms, ui_input_t *out, int max_out) {
    int n = 0;
    const btn_action_t *a = &m->action;
    if (a->behavior == BTN_BEHAVIOR_NONE) return 0;

    if (level_debounce_update(&m->deb, raw_pressed, now_ms)) {
        if (m->deb.stable) {
            // Pressed. Time the press from the first sample that saw it, not from the
            // end of the debounce window.
            m->pressed_at_ms = m->deb.changed_at_ms;
            m->long_fired = false;
            if (!m->suppressed && a->behavior == BTN_BEHAVIOR_REPEAT) {
                n = emit(out, n, max_out, a->short_type);
                m->next_repeat_ms = m->pressed_at_ms + INPUT_VOL_REPEAT_DELAY_MS;
            }
        } else {
            // Released.
            if (m->suppressed) {
                m->suppressed = false;
            } else if ((a->behavior == BTN_BEHAVIOR_CLICK || a->behavior == BTN_BEHAVIOR_SEEK) && !m->long_fired) {
                n = emit(out, n, max_out, a->short_type);
            }
            m->long_fired = false;
        }
    }

    if (!m->deb.stable || m->suppressed) return n;

    uint32_t held = now_ms - m->pressed_at_ms;
    switch (a->behavior) {
    case BTN_BEHAVIOR_CLICK:
        if (!m->long_fired && held >= INPUT_LONG_PRESS_MS) {
            m->long_fired = true;
            n = emit(out, n, max_out, a->long_type);
        }
        break;
    case BTN_BEHAVIOR_SEEK:
        if (!m->long_fired) {
            if (held >= INPUT_LONG_PRESS_MS) {
                m->long_fired = true;
                m->next_repeat_ms = m->pressed_at_ms + INPUT_LONG_PRESS_MS + INPUT_SEEK_REPEAT_MS;
                n = emit(out, n, max_out, a->long_type);
            }
        } else if (input_time_reached(now_ms, m->next_repeat_ms)) {
            n = emit(out, n, max_out, a->long_type);
            m->next_repeat_ms += INPUT_SEEK_REPEAT_MS;
            // The task was late (blocked, light sleep): do not burst to catch up.
            if (input_time_reached(now_ms, m->next_repeat_ms)) m->next_repeat_ms = now_ms + INPUT_SEEK_REPEAT_MS;
        }
        break;
    case BTN_BEHAVIOR_REPEAT:
        if (input_time_reached(now_ms, m->next_repeat_ms)) {
            n = emit(out, n, max_out, a->short_type);
            m->next_repeat_ms += INPUT_VOL_REPEAT_MS;
            if (input_time_reached(now_ms, m->next_repeat_ms)) m->next_repeat_ms = now_ms + INPUT_VOL_REPEAT_MS;
        }
        break;
    default:
        break;
    }
    return n;
}

bool btn_machine_busy(const btn_machine_t *m) { return m->deb.stable || m->deb.pending; }

// ---------------------------------------------------------------------------
// Expander reads driven by its INT line
// ---------------------------------------------------------------------------
void exp_sched_init(exp_sched_t *s, bool has_int, uint32_t now_ms) {
    s->has_int = has_int;
    s->stuck = false;
    s->retry = true;  // the first poll reads
    s->low_timing = false;
    s->missed = 0;
    s->low_since_ms = now_ms;
    s->last_read_ms = now_ms;
}

exp_read_t exp_sched_reason(const exp_sched_t *s, bool int_low, bool busy, uint32_t now_ms) {
    if (!exp_sched_int_usable(s)) return EXP_READ_ALWAYS;
    if (s->retry || int_low) return EXP_READ_INT;
    if (busy) return EXP_READ_BUSY;
    return (uint32_t)(now_ms - s->last_read_ms) >= INPUT_EXP_FALLBACK_MS ? EXP_READ_FALLBACK : EXP_READ_NONE;
}

bool exp_sched_should_read(const exp_sched_t *s, bool int_low, bool busy, uint32_t now_ms) {
    return exp_sched_reason(s, int_low, busy, now_ms) != EXP_READ_NONE;
}

bool exp_sched_note_levels(exp_sched_t *s, exp_read_t why, bool changed) {
    if (!exp_sched_int_usable(s) || !changed) return false;
    if (why == EXP_READ_INT) {
        s->missed = 0;  // INT announced a change: the line works
        return false;
    }
    if (why != EXP_READ_FALLBACK) return false;
    if (++s->missed < INPUT_INT_MISSED_MAX) return false;
    s->stuck = true;
    return true;
}

bool exp_sched_after_read(exp_sched_t *s, bool ok, bool int_low_after, uint32_t now_ms) {
    s->last_read_ms = now_ms;
    s->retry = !ok;
    if (!exp_sched_int_usable(s)) return false;
    if (!ok || !int_low_after) {
        // A failed read says nothing about the line; a released line is fine.
        if (ok) s->low_timing = false;
        return false;
    }
    // Low right after a good read: a new change (bounce) or a line that never goes high.
    if (!s->low_timing) {
        s->low_timing = true;
        s->low_since_ms = now_ms;
        return false;
    }
    if ((uint32_t)(now_ms - s->low_since_ms) < INPUT_INT_STUCK_MS) return false;
    s->stuck = true;
    return true;
}

// ---------------------------------------------------------------------------
// Wheel
// ---------------------------------------------------------------------------
int32_t encoder_wrap_delta(int32_t prev, int32_t now, int32_t modulus) {
    if (modulus <= 0) return now - prev;
    int64_t d = (int64_t)now - (int64_t)prev;
    int64_t m = modulus;
    if (d >= m || d <= -m) d %= m;  // only for out-of-range inputs; normal polls skip the division
    if (d > m / 2) d -= m;
    if (d < -(m / 2)) d += m;
    return (int32_t)d;
}

int encoder_accel_multiplier(uint32_t interval_ms) {
    if (interval_ms < 25) return 8;
    if (interval_ms < 50) return 4;
    if (interval_ms < 100) return 2;
    return 1;
}

void encoder_accel_init(encoder_accel_t *e, uint8_t counts_per_detent) {
    e->counts_per_detent = counts_per_detent ? counts_per_detent : 4;
    encoder_accel_reset(e);
}

void encoder_accel_reset(encoder_accel_t *e) {
    e->residue = 0;
    e->last_dir = 0;
    e->have_last = false;
    e->last_detent_ms = 0;
}

int32_t encoder_accel_update(encoder_accel_t *e, int32_t delta_counts, uint32_t now_ms) {
    int32_t cpd = e->counts_per_detent ? e->counts_per_detent : 4;
    // Truncation toward zero gives a dead zone of +-(cpd - 1) counts around the rest
    // position, so contact jitter at a detent never produces steps.
    e->residue += delta_counts;
    int32_t detents = e->residue / cpd;
    if (detents == 0) return 0;
    e->residue -= detents * cpd;

    int8_t dir = detents > 0 ? 1 : -1;
    uint32_t count = (uint32_t)(detents > 0 ? detents : -detents);
    int mult = 1;
    if (e->have_last && dir == e->last_dir) {
        uint32_t interval = (uint32_t)(now_ms - e->last_detent_ms) / count;
        mult = encoder_accel_multiplier(interval);
    }
    if (mult > INPUT_ACCEL_MAX) mult = INPUT_ACCEL_MAX;
    e->have_last = true;
    e->last_dir = dir;
    e->last_detent_ms = now_ms;

    uint32_t steps = count * (uint32_t)mult;
    if (steps > INPUT_ROTATE_MAX_STEPS) steps = INPUT_ROTATE_MAX_STEPS;
    return dir * (int32_t)steps;
}
