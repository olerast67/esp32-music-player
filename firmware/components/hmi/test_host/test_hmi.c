// SPDX-License-Identifier: Apache-2.0
// Host tests for the portable parts of hmi: debouncing, short/long press and repeat,
// wheel counter wrap and acceleration, MAX17048 conversions, LiPo curve and hysteresis,
// hours-left estimate, backlight gamma and the board pin check (against the Lite table).
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "battery_logic.h"
#include "board.h"
#include "hmi_util.h"
#include "input_logic.h"
#include "test.h"

// ------------------------------------------------------------------ helpers ----
typedef struct {
    ui_input_type_t type;
    uint32_t t;
} ev_rec_t;

typedef struct {
    ev_rec_t ev[64];
    int n;
} ev_log_t;

// Raw level: starts released and toggles at each listed time.
static bool level_at(const uint32_t *toggles, int n, uint32_t t) {
    bool lv = false;
    for (int i = 0; i < n; i++) {
        if (t >= toggles[i]) lv = !lv;
    }
    return lv;
}

static void drive(btn_machine_t *m, const uint32_t *toggles, int nt, uint32_t t0, uint32_t t1, uint32_t period,
                  ev_log_t *log) {
    for (uint32_t t = t0; t < t1; t += period) {
        ui_input_t out[2];
        int n = btn_machine_update(m, level_at(toggles, nt, t), t, out, 2);
        for (int i = 0; i < n && log->n < 64; i++) {
            log->ev[log->n].type = out[i].type;
            log->ev[log->n].t = t;
            log->n++;
        }
    }
}

static btn_machine_t make_btn(board_button_t b, bool pressed_now, uint32_t now) {
    btn_machine_t m;
    btn_machine_init(&m, input_button_action(b), pressed_now, now);
    return m;
}

// ------------------------------------------------------------ debouncing ----
TEST(level_debounce_accepts_after_window) {
    level_debounce_t d;
    level_debounce_init(&d, false, 20, 0);
    CHECK(!level_debounce_update(&d, true, 100));
    CHECK(!level_debounce_update(&d, true, 110));
    CHECK(level_debounce_update(&d, true, 120));
    CHECK(d.stable);
    CHECK_EQ_INT(d.changed_at_ms, 100);
    CHECK(!level_debounce_update(&d, true, 130));  // no repeated change
}

TEST(level_debounce_rejects_glitches) {
    level_debounce_t d;
    level_debounce_init(&d, false, 20, 0);
    CHECK(!level_debounce_update(&d, true, 100));
    CHECK(!level_debounce_update(&d, true, 110));
    CHECK(!level_debounce_update(&d, false, 120));  // back before 20 ms: timing restarts
    CHECK(!level_debounce_update(&d, true, 130));
    CHECK(!level_debounce_update(&d, true, 140));
    CHECK(!d.stable);
    CHECK(level_debounce_update(&d, true, 150));
    CHECK_EQ_INT(d.changed_at_ms, 130);
}

TEST(level_debounce_zero_window) {
    level_debounce_t d;
    level_debounce_init(&d, true, 0, 0);
    CHECK(level_debounce_update(&d, false, 5));
    CHECK(!d.stable);
}

TEST(level_debounce_wraps_time) {
    level_debounce_t d;
    level_debounce_init(&d, false, 20, 0xFFFFFFF0u);
    CHECK(!level_debounce_update(&d, true, 0xFFFFFFF5u));
    CHECK(level_debounce_update(&d, true, 0x00000010u));  // 27 ms later across the wrap
}

// ---------------------------------------------------------------- buttons ----
TEST(button_mapping) {
    btn_action_t a = input_button_action(BTN_DOWN);
    CHECK_EQ_INT(a.behavior, BTN_BEHAVIOR_CLICK);
    CHECK_EQ_INT(a.short_type, UI_IN_PLAY);
    CHECK_EQ_INT(a.long_type, UI_IN_PLAY_LONG);
    a = input_button_action(BTN_UP);
    CHECK_EQ_INT(a.short_type, UI_IN_BACK);
    CHECK_EQ_INT(a.long_type, UI_IN_BACK_LONG);
    a = input_button_action(BTN_LEFT);
    CHECK_EQ_INT(a.behavior, BTN_BEHAVIOR_SEEK);
    CHECK_EQ_INT(a.short_type, UI_IN_PREV);
    CHECK_EQ_INT(a.long_type, UI_IN_PREV_LONG);
    a = input_button_action(BTN_RIGHT);
    CHECK_EQ_INT(a.short_type, UI_IN_NEXT);
    a = input_button_action(BTN_SELECT);
    CHECK_EQ_INT(a.short_type, UI_IN_SELECT);
    CHECK_EQ_INT(a.long_type, UI_IN_SELECT_LONG);
    a = input_button_action(BTN_VOL_DOWN);
    CHECK_EQ_INT(a.behavior, BTN_BEHAVIOR_REPEAT);
    CHECK_EQ_INT(a.short_type, UI_IN_VOL_DOWN);
    CHECK_EQ_INT(input_button_action(BTN_HOLD).behavior, BTN_BEHAVIOR_NONE);
    CHECK_EQ_INT(input_button_action(BTN_COUNT).behavior, BTN_BEHAVIOR_NONE);
}

TEST(click_short_on_release) {
    btn_machine_t m = make_btn(BTN_SELECT, false, 0);
    const uint32_t tg[] = {100, 200};
    ev_log_t log = {0};
    drive(&m, tg, 2, 0, 1000, 10, &log);
    CHECK_EQ_INT(log.n, 1);
    CHECK_EQ_INT(log.ev[0].type, UI_IN_SELECT);
    CHECK_EQ_INT(log.ev[0].t, 220);
    CHECK(!btn_machine_busy(&m));
}

TEST(click_long_fires_once_while_held) {
    btn_machine_t m = make_btn(BTN_PLAY, false, 0);
    const uint32_t tg[] = {100, 1500};
    ev_log_t log = {0};
    drive(&m, tg, 2, 0, 2000, 10, &log);
    CHECK_EQ_INT(log.n, 1);
    CHECK_EQ_INT(log.ev[0].type, UI_IN_PLAY_LONG);
    CHECK_EQ_INT(log.ev[0].t, 700);  // timed from the first sample that saw the press
}

TEST(click_bouncy_contact_counts_once) {
    btn_machine_t m = make_btn(BTN_BACK, false, 0);
    const uint32_t tg[] = {100, 103, 105, 108, 112, 300, 304, 307};
    ev_log_t log = {0};
    drive(&m, tg, 8, 0, 800, 10, &log);
    CHECK_EQ_INT(log.n, 1);
    CHECK_EQ_INT(log.ev[0].type, UI_IN_BACK);
}

TEST(click_noise_is_ignored) {
    btn_machine_t m = make_btn(BTN_BACK, false, 0);
    const uint32_t tg[] = {100, 115, 400, 405};
    ev_log_t log = {0};
    drive(&m, tg, 4, 0, 800, 10, &log);
    CHECK_EQ_INT(log.n, 0);
}

TEST(click_with_slow_idle_polling) {
    btn_machine_t m = make_btn(BTN_SELECT, false, 0);
    const uint32_t tg[] = {100, 250};
    ev_log_t log = {0};
    drive(&m, tg, 2, 0, 800, 40, &log);
    CHECK_EQ_INT(log.n, 1);
    CHECK_EQ_INT(log.ev[0].type, UI_IN_SELECT);
}

TEST(seek_repeats_long_while_held) {
    btn_machine_t m = make_btn(BTN_NEXT, false, 0);
    const uint32_t tg[] = {100, 1300};
    ev_log_t log = {0};
    drive(&m, tg, 2, 0, 2000, 10, &log);
    CHECK_EQ_INT(log.n, 3);
    for (int i = 0; i < log.n; i++) CHECK_EQ_INT(log.ev[i].type, UI_IN_NEXT_LONG);
    CHECK_EQ_INT(log.ev[0].t, 700);
    CHECK_EQ_INT(log.ev[1].t, 950);
    CHECK_EQ_INT(log.ev[2].t, 1200);
}

TEST(seek_short_press_is_next) {
    btn_machine_t m = make_btn(BTN_PREV, false, 0);
    const uint32_t tg[] = {100, 400};
    ev_log_t log = {0};
    drive(&m, tg, 2, 0, 1000, 10, &log);
    CHECK_EQ_INT(log.n, 1);
    CHECK_EQ_INT(log.ev[0].type, UI_IN_PREV);
}

TEST(volume_repeat_timing) {
    btn_machine_t m = make_btn(BTN_VOL_UP, false, 0);
    const uint32_t tg[] = {100, 1000};
    ev_log_t log = {0};
    drive(&m, tg, 2, 0, 1500, 10, &log);
    CHECK_EQ_INT(log.n, 5);
    const uint32_t want[] = {120, 500, 650, 800, 950};
    for (int i = 0; i < log.n && i < 5; i++) {
        CHECK_EQ_INT(log.ev[i].type, UI_IN_VOL_UP);
        CHECK_EQ_INT(log.ev[i].t, want[i]);
    }
}

TEST(volume_repeat_no_burst_after_stall) {
    btn_machine_t m = make_btn(BTN_VOL_DOWN, false, 0);
    const uint32_t tg[] = {100, 2000};
    ev_log_t log = {0};
    drive(&m, tg, 2, 0, 500, 10, &log);     // press + first event at 120
    CHECK_EQ_INT(log.n, 1);
    drive(&m, tg, 2, 1000, 1001, 1, &log);  // task starved 500 -> 1000
    CHECK_EQ_INT(log.n, 2);
    drive(&m, tg, 2, 1010, 1200, 10, &log);
    CHECK_EQ_INT(log.n, 3);
    CHECK_EQ_INT(log.ev[2].t, 1150);
}

TEST(button_held_at_start_is_ignored_until_released) {
    btn_machine_t m = make_btn(BTN_SELECT, true, 0);
    const uint32_t tg[] = {0, 300, 500, 600};  // held from boot, released, pressed again
    ev_log_t log = {0};
    drive(&m, tg, 4, 0, 1000, 10, &log);
    CHECK_EQ_INT(log.n, 1);
    CHECK_EQ_INT(log.ev[0].type, UI_IN_SELECT);
    CHECK_EQ_INT(log.ev[0].t, 620);
}

TEST(button_held_at_start_no_long) {
    btn_machine_t m = make_btn(BTN_PLAY, true, 0);
    const uint32_t tg[] = {0, 2000};
    ev_log_t log = {0};
    drive(&m, tg, 2, 0, 2500, 10, &log);
    CHECK_EQ_INT(log.n, 0);
}

TEST(button_out_buffer_is_bounded) {
    btn_machine_t m = make_btn(BTN_SELECT, false, 0);
    CHECK_EQ_INT(btn_machine_update(&m, true, 0, NULL, 0), 0);
    CHECK_EQ_INT(btn_machine_update(&m, true, 30, NULL, 0), 0);
    CHECK_EQ_INT(btn_machine_update(&m, false, 60, NULL, 0), 0);
    ui_input_t out[1];
    CHECK_EQ_INT(btn_machine_update(&m, false, 90, out, 1), 1);  // release accepted now
    CHECK_EQ_INT(out[0].type, UI_IN_SELECT);
}

// ------------------------------------------------------------------ wheel ----
TEST(encoder_wrap) {
    CHECK_EQ_INT(encoder_wrap_delta(5, 9, 30000), 4);
    CHECK_EQ_INT(encoder_wrap_delta(9, 5, 30000), -4);
    CHECK_EQ_INT(encoder_wrap_delta(29998, 2, 30000), 4);
    CHECK_EQ_INT(encoder_wrap_delta(-29998, -2, 30000), -4);
    CHECK_EQ_INT(encoder_wrap_delta(100, -100, 30000), -200);
    CHECK_EQ_INT(encoder_wrap_delta(0, 0, 30000), 0);
    CHECK_EQ_INT(encoder_wrap_delta(-5, 7, 0), 12);  // no modulus: plain difference
    // Out-of-range readings still land in (-modulus/2, modulus/2].
    int32_t d = encoder_wrap_delta(INT32_MIN, INT32_MAX, 30000);
    CHECK(d > -15000 && d <= 15000);
    CHECK_EQ_INT(encoder_wrap_delta(0, 90004, 30000), 4);
}

TEST(encoder_multiplier_table) {
    CHECK_EQ_INT(encoder_accel_multiplier(0), 8);
    CHECK_EQ_INT(encoder_accel_multiplier(24), 8);
    CHECK_EQ_INT(encoder_accel_multiplier(25), 4);
    CHECK_EQ_INT(encoder_accel_multiplier(49), 4);
    CHECK_EQ_INT(encoder_accel_multiplier(50), 2);
    CHECK_EQ_INT(encoder_accel_multiplier(99), 2);
    CHECK_EQ_INT(encoder_accel_multiplier(100), 1);
    CHECK_EQ_INT(encoder_accel_multiplier(100000), 1);
}

TEST(encoder_acceleration) {
    encoder_accel_t e;
    encoder_accel_init(&e, 4);
    CHECK_EQ_INT(encoder_accel_update(&e, 4, 0), 1);    // first detent: x1
    CHECK_EQ_INT(encoder_accel_update(&e, 4, 200), 1);  // 200 ms: x1
    CHECK_EQ_INT(encoder_accel_update(&e, 4, 260), 2);  // 60 ms: x2
    CHECK_EQ_INT(encoder_accel_update(&e, 4, 290), 4);  // 30 ms: x4
    CHECK_EQ_INT(encoder_accel_update(&e, 4, 300), 8);  // 10 ms: x8
    CHECK_EQ_INT(encoder_accel_update(&e, -4, 305), -1);  // reversal: speed history reset
    CHECK_EQ_INT(encoder_accel_update(&e, -4, 315), -8);
}

TEST(encoder_dead_zone_and_partial_detents) {
    encoder_accel_t e;
    encoder_accel_init(&e, 4);
    CHECK_EQ_INT(encoder_accel_update(&e, 3, 0), 0);
    CHECK_EQ_INT(encoder_accel_update(&e, -3, 10), 0);  // jitter at a detent
    CHECK_EQ_INT(encoder_accel_update(&e, -1, 20), 0);
    CHECK_EQ_INT(encoder_accel_update(&e, 1, 30), 0);
    CHECK_EQ_INT(encoder_accel_update(&e, 2, 40), 0);
    CHECK_EQ_INT(encoder_accel_update(&e, 2, 1000), 1);  // completes the detent
    CHECK_EQ_INT(e.residue, 0);
}

TEST(encoder_several_detents_in_one_poll) {
    encoder_accel_t e;
    encoder_accel_init(&e, 4);
    CHECK_EQ_INT(encoder_accel_update(&e, 4, 0), 1);
    CHECK_EQ_INT(encoder_accel_update(&e, 8, 100), 4);  // 2 detents, 50 ms each: x2
    CHECK_EQ_INT(encoder_accel_update(&e, 4 * 20, 101), INPUT_ROTATE_MAX_STEPS);  // capped
}

TEST(encoder_two_counts_per_detent) {
    encoder_accel_t e;
    encoder_accel_init(&e, 2);
    CHECK_EQ_INT(encoder_accel_update(&e, 2, 0), 1);
    CHECK_EQ_INT(encoder_accel_update(&e, -1, 500), 0);
    CHECK_EQ_INT(encoder_accel_update(&e, -1, 1000), -1);
    encoder_accel_init(&e, 0);  // unset in the board table: EC11 default
    CHECK_EQ_INT(e.counts_per_detent, 4);
}

TEST(encoder_reset_forgets_residue) {
    encoder_accel_t e;
    encoder_accel_init(&e, 4);
    CHECK_EQ_INT(encoder_accel_update(&e, 3, 0), 0);
    encoder_accel_reset(&e);
    CHECK_EQ_INT(encoder_accel_update(&e, 1, 10), 0);
    CHECK_EQ_INT(encoder_accel_update(&e, 3, 20), 1);
}

// ---------------------------------------------------------------- battery ----
TEST(max17048_conversions) {
    CHECK_EQ_INT(max17048_vcell_mv(0xD000), 4160);
    CHECK_EQ_INT(max17048_vcell_mv(0), 0);
    CHECK_EQ_INT(max17048_vcell_mv(0xFFFF), 5120);
    CHECK_EQ_INT(max17048_vcell_mv(0xB800), 3680);
    CHECK_NEAR(max17048_soc_percent(0x3280), 50.5, 1e-4);
    CHECK_NEAR(max17048_soc_percent(0x6400), 100.0, 1e-4);
    CHECK_NEAR(max17048_crate_pct_per_hour(0xFFF6), -2.08, 1e-4);
    CHECK_NEAR(max17048_crate_pct_per_hour(0x000A), 2.08, 1e-4);
    CHECK(max17048_version_valid(0x0011));
    CHECK(max17048_version_valid(0x0012));
    CHECK(!max17048_version_valid(0x0000));
    CHECK(!max17048_version_valid(0xFFFF));
}

TEST(lipo_curve) {
    CHECK_EQ_INT(lipo_percent_from_mv(-5), 0);
    CHECK_EQ_INT(lipo_percent_from_mv(3000), 0);
    CHECK_EQ_INT(lipo_percent_from_mv(3270), 0);
    CHECK_EQ_INT(lipo_percent_from_mv(3840), 50);
    CHECK_EQ_INT(lipo_percent_from_mv(3845), 53);
    CHECK_EQ_INT(lipo_percent_from_mv(4200), 100);
    CHECK_EQ_INT(lipo_percent_from_mv(4350), 100);
    int prev = -1;
    bool monotonic = true;
    for (int mv = 3200; mv <= 4300; mv += 5) {
        int p = lipo_percent_from_mv(mv);
        if (p < prev || p > 100) monotonic = false;
        prev = p;
    }
    CHECK(monotonic);
}

TEST(percent_hysteresis_discharge) {
    pct_hysteresis_t h = {0};
    CHECK_EQ_INT(pct_hysteresis_update(&h, 80, false), 80);
    CHECK_EQ_INT(pct_hysteresis_update(&h, 79, false), 79);
    CHECK_EQ_INT(pct_hysteresis_update(&h, 80, false), 79);  // recovery under the threshold
    CHECK_EQ_INT(pct_hysteresis_update(&h, 81, false), 79);
    CHECK_EQ_INT(pct_hysteresis_update(&h, 82, false), 82);  // load removed: real rise
    CHECK_EQ_INT(pct_hysteresis_update(&h, 150, false), 100);
}

TEST(percent_hysteresis_charge) {
    pct_hysteresis_t h = {0};
    CHECK_EQ_INT(pct_hysteresis_update(&h, 50, false), 50);
    CHECK_EQ_INT(pct_hysteresis_update(&h, 58, true), 58);  // charger on: restart
    CHECK_EQ_INT(pct_hysteresis_update(&h, 57, true), 58);
    CHECK_EQ_INT(pct_hysteresis_update(&h, 60, true), 60);
    CHECK_EQ_INT(pct_hysteresis_update(&h, 57, true), 57);
    CHECK_EQ_INT(pct_hysteresis_update(&h, 52, false), 52);  // unplugged: restart
}

TEST(percent_round_band) {
    CHECK_EQ_INT(pct_round_hysteresis(0, false, 56.4f, 0.6f), 56);
    CHECK_EQ_INT(pct_round_hysteresis(56, true, 56.5f, 0.6f), 56);
    CHECK_EQ_INT(pct_round_hysteresis(56, true, 55.5f, 0.6f), 56);
    CHECK_EQ_INT(pct_round_hysteresis(56, true, 56.7f, 0.6f), 57);
    CHECK_EQ_INT(pct_round_hysteresis(56, true, 150.0f, 0.6f), 100);
    CHECK_EQ_INT(pct_round_hysteresis(56, true, -3.0f, 0.6f), 0);
    CHECK_EQ_INT(pct_round_hysteresis(56, true, NAN, 0.6f), 0);
}

TEST(ema) {
    CHECK_NEAR(ema_update(0.0f, 10.0f, 0.3f, true), 10.0, 1e-6);
    CHECK_NEAR(ema_update(10.0f, 20.0f, 0.3f, false), 13.0, 1e-5);
}

TEST(hours_left) {
    CHECK_EQ_INT(battery_hours_left(50.0f, 5.0f), 10);
    CHECK_EQ_INT(battery_hours_left(50.0f, 0.05f), 0);   // rate too small: unknown
    CHECK_EQ_INT(battery_hours_left(50.0f, -3.0f), 0);   // charging
    CHECK_EQ_INT(battery_hours_left(0.0f, 5.0f), 0);
    CHECK_EQ_INT(battery_hours_left(100.0f, 0.11f), 909);
    CHECK_EQ_INT(battery_hours_left(100.0f, 0.101f), 990);
    CHECK_EQ_INT(battery_hours_left(1.0f, 100.0f), 1);
    CHECK_EQ_INT(battery_hours_left(NAN, 5.0f), 0);
    CHECK_EQ_INT(battery_hours_left(50.0f, NAN), 0);
}

TEST(percent_rate_estimate) {
    pct_rate_t r;
    pct_rate_reset(&r);
    const uint32_t min6 = 6u * 60u * 1000u;  // 1 % per 6 min = 10 %/h
    pct_rate_update(&r, 90, false, 0);
    pct_rate_update(&r, 90, false, 60000);
    pct_rate_update(&r, 89, false, min6);  // first drop: time at 90 % unknown
    CHECK_NEAR(r.rate, 0.0, 1e-6);
    pct_rate_update(&r, 88, false, 2 * min6);
    CHECK_NEAR(r.rate, 10.0, 1e-3);
    pct_rate_update(&r, 87, false, 3 * min6);
    CHECK_NEAR(r.rate, 10.0, 1e-3);
    pct_rate_update(&r, 86, false, 3 * min6 + min6 / 2);  // 20 %/h sample, EMA 0.3
    CHECK_NEAR(r.rate, 13.0, 1e-3);
    CHECK_EQ_INT(battery_hours_left(86.0f, r.rate), 7);
    pct_rate_update(&r, 90, false, 4 * min6);  // rise (new cell): reference restarts
    CHECK_NEAR(r.rate, 13.0, 1e-3);
    CHECK(!r.ref_exact);
    pct_rate_update(&r, 86, true, 5 * min6);  // charging: unknown
    CHECK_NEAR(r.rate, 0.0, 1e-6);
    CHECK(!r.have_ref);
}

// -------------------------------------------------------------- backlight ----
TEST(backlight_gamma) {
    CHECK_EQ_INT(backlight_duty_from_percent(0, 1024), 0);
    CHECK_EQ_INT(backlight_duty_from_percent(100, 1024), 1024);
    CHECK_EQ_INT(backlight_duty_from_percent(200, 1024), 1024);
    CHECK_EQ_INT(backlight_duty_from_percent(1, 1024), 1);
    CHECK_EQ_INT(backlight_duty_from_percent(50, 1024), 223);
    CHECK_EQ_INT(backlight_duty_from_percent(30, 1024), 72);
    CHECK_EQ_INT(backlight_duty_from_percent(50, 0), 0);
    bool monotonic = true;
    uint32_t prev = 0;
    for (int p = 0; p <= 100; p++) {
        uint32_t d = backlight_duty_from_percent((uint8_t)p, 1024);
        if (d < prev || (p > 0 && d == 0)) monotonic = false;
        prev = d;
    }
    CHECK(monotonic);
}

// ------------------------------------------------------- expander INT reads ----
TEST(exp_sched_without_int_reads_every_poll) {
    exp_sched_t s;
    exp_sched_init(&s, false, 0);
    for (uint32_t t = 0; t < 100; t += 10) {
        CHECK(exp_sched_should_read(&s, false, false, t));
        CHECK(!exp_sched_after_read(&s, true, true, t));  // the level means nothing without INT
    }
    CHECK(!s.stuck);
}

TEST(exp_sched_reads_on_int_and_fallback) {
    exp_sched_t s;
    exp_sched_init(&s, true, 1000);
    CHECK(exp_sched_should_read(&s, false, false, 1000));  // first poll reads
    exp_sched_after_read(&s, true, false, 1000);
    // Idle and INT high: only the fallback poll.
    CHECK(!exp_sched_should_read(&s, false, false, 1010));
    CHECK(!exp_sched_should_read(&s, false, false, 1099));
    CHECK(exp_sched_should_read(&s, false, false, 1100));
    exp_sched_after_read(&s, true, false, 1100);
    // INT low: read at once.
    CHECK(exp_sched_should_read(&s, true, false, 1110));
    exp_sched_after_read(&s, true, false, 1110);
    // A key is busy (held or debouncing): read every poll, INT or not.
    CHECK(exp_sched_should_read(&s, false, true, 1120));
    // A failed read is retried on the next poll.
    exp_sched_after_read(&s, false, false, 1120);
    CHECK(exp_sched_should_read(&s, false, false, 1130));
    exp_sched_after_read(&s, true, false, 1130);
    CHECK(!exp_sched_should_read(&s, false, false, 1140));
    // Wrap-safe time.
    exp_sched_init(&s, true, 0xFFFFFFF0u);
    exp_sched_after_read(&s, true, false, 0xFFFFFFF0u);
    CHECK(!exp_sched_should_read(&s, false, false, 0x00000010u));
    CHECK(exp_sched_should_read(&s, false, false, 0x00000060u));
}

TEST(exp_sched_bounce_is_not_stuck) {
    exp_sched_t s;
    exp_sched_init(&s, true, 0);
    exp_sched_after_read(&s, true, false, 0);
    // A bouncing contact: INT low again right after some reads, but never for 200 ms.
    for (uint32_t t = 10; t < 2000; t += 10) {
        bool low_after = (t / 10) % 3 != 0;
        CHECK(!exp_sched_after_read(&s, true, low_after, t));
    }
    CHECK(exp_sched_int_usable(&s));
}

TEST(exp_sched_stuck_low_line) {
    exp_sched_t s;
    exp_sched_init(&s, true, 0);
    bool reported = false;
    uint32_t t = 0;
    for (; t <= 400 && !reported; t += 10) {
        CHECK(exp_sched_should_read(&s, true, false, t));
        reported = exp_sched_after_read(&s, true, true, t);
    }
    CHECK(reported);
    CHECK(t >= INPUT_INT_STUCK_MS && t <= INPUT_INT_STUCK_MS + 20);
    CHECK(!exp_sched_int_usable(&s));
    // From now on every poll reads, and the stuck state is reported once.
    CHECK(exp_sched_should_read(&s, false, false, t + 1));
    CHECK(!exp_sched_after_read(&s, true, true, t + 10));
    // Failed reads while low do not count as stuck (the bus is the problem, not INT).
    exp_sched_init(&s, true, 0);
    for (uint32_t u = 0; u < 1000; u += 10) CHECK(!exp_sched_after_read(&s, false, true, u));
    CHECK(exp_sched_int_usable(&s));
}

TEST(exp_sched_int_missing_with_pull_up) {
    exp_sched_t s;
    exp_sched_init(&s, true, 0);
    CHECK_EQ_INT(exp_sched_reason(&s, false, false, 0), EXP_READ_INT);  // first read
    exp_sched_after_read(&s, true, false, 0);
    CHECK_EQ_INT(exp_sched_reason(&s, false, false, 50), EXP_READ_NONE);
    CHECK_EQ_INT(exp_sched_reason(&s, false, true, 50), EXP_READ_BUSY);
    CHECK_EQ_INT(exp_sched_reason(&s, false, false, 100), EXP_READ_FALLBACK);
    // Changes seen while a key is busy or after INT say nothing against the line.
    CHECK(!exp_sched_note_levels(&s, EXP_READ_BUSY, true));
    CHECK(!exp_sched_note_levels(&s, EXP_READ_INT, true));
    CHECK(!exp_sched_note_levels(&s, EXP_READ_FALLBACK, false));
    // One change only the fallback read found (a race with the INT sample): not yet.
    CHECK(!exp_sched_note_levels(&s, EXP_READ_FALLBACK, true));
    CHECK(exp_sched_int_usable(&s));
    // INT announcing a change in between resets the count.
    CHECK(!exp_sched_note_levels(&s, EXP_READ_INT, true));
    CHECK(!exp_sched_note_levels(&s, EXP_READ_FALLBACK, true));
    CHECK(exp_sched_int_usable(&s));
    // The second unannounced change: the wire is missing, poll fast from now on.
    CHECK(exp_sched_note_levels(&s, EXP_READ_FALLBACK, true));
    CHECK(!exp_sched_int_usable(&s));
    CHECK(s.stuck);
    CHECK_EQ_INT(exp_sched_reason(&s, false, false, 101), EXP_READ_ALWAYS);
    CHECK(!exp_sched_note_levels(&s, EXP_READ_ALWAYS, true));  // reported once
    // Without INT nothing is counted.
    exp_sched_init(&s, false, 0);
    CHECK_EQ_INT(exp_sched_reason(&s, false, false, 0), EXP_READ_ALWAYS);
    for (int i = 0; i < 5; i++) CHECK(!exp_sched_note_levels(&s, EXP_READ_FALLBACK, true));
}

// ------------------------------------------------------------------ board ----
TEST(board_pins_lite) {
    const board_config_t *b = board_get();
    CHECK(b != NULL);
    if (!b) return;
    CHECK_STR(b->name, "lite-devkitc");
    // BOOT (GPIO0) is free on Lite, so input.c may use it as a second BACK key.
    CHECK(!board_gpio_in_use(b, 0));
    const int used[] = {18, 23, 5, 27, 32, 14, 13, 19, 15, 26, 25, 33, 4, 21, 22, 34, 35, 36, 39};
    for (unsigned i = 0; i < sizeof used / sizeof used[0]; i++) CHECK(board_gpio_in_use(b, used[i]));
    CHECK(!board_gpio_in_use(b, 2));
    // GPIO12 is the MTDI flash-voltage strap: a pull-up on it stops the module from booting.
    CHECK(!board_gpio_in_use(b, 12));
    CHECK(b->wake_gpio != 12);
    // Encoder push on the expander, INT on GPIO39 (input only, external pull-up), which is
    // also the wake line; no headphone detect.
    CHECK_EQ_INT(b->buttons[BTN_SELECT].gpio, -1);
    CHECK_EQ_INT(b->buttons[BTN_SELECT].expander_bit, 7);
    CHECK_EQ_INT(b->expander.int_gpio, 39);
    CHECK_EQ_INT(b->wake_gpio, 39);
    CHECK_EQ_INT(b->headphone_detect, -1);
    for (int i = 0; i < BTN_COUNT; i++) {
        CHECK(b->buttons[i].gpio != 12);
        CHECK(b->buttons[i].gpio != 39);
        // Every expander bit is used once at most.
        for (int j = i + 1; j < BTN_COUNT; j++) {
            if (b->buttons[i].expander_bit >= 0) CHECK(b->buttons[i].expander_bit != b->buttons[j].expander_bit);
        }
    }
    CHECK(!board_gpio_in_use(b, -1));
    CHECK(!board_gpio_in_use(NULL, 18));
    // What the input layer relies on.
    CHECK_EQ_INT(b->encoder.steps_per_detent, 4);
    CHECK_EQ_INT(b->buttons[BTN_HOLD].expander_bit, 6);
}

TEST(board_gpio_in_use_synthetic) {
    board_config_t b;
    memset(&b, 0xFF, sizeof b);  // every int8 pin = -1
    b.name = "synthetic";
    b.description = "";
    CHECK(!board_gpio_in_use(&b, 0));
    b.audio.mclk = 0;  // Pro routes MCLK to GPIO0: BOOT must not be used as BACK
    CHECK(board_gpio_in_use(&b, 0));
    b.audio.mclk = -1;
    b.buttons[BTN_VOL_UP].gpio = 0;
    CHECK(board_gpio_in_use(&b, 0));
    b.buttons[BTN_VOL_UP].gpio = -1;
    b.wake_gpio = 0;  // a wake role alone is not a use
    CHECK(!board_gpio_in_use(&b, 0));
    CHECK(hmi_gpio_has_pulls(33));
    CHECK(!hmi_gpio_has_pulls(34));
    CHECK(!hmi_gpio_has_pulls(39));
    CHECK(!hmi_gpio_has_pulls(-1));
}

TEST_MAIN(
    RUN(level_debounce_accepts_after_window)
    RUN(level_debounce_rejects_glitches)
    RUN(level_debounce_zero_window)
    RUN(level_debounce_wraps_time)
    RUN(button_mapping)
    RUN(click_short_on_release)
    RUN(click_long_fires_once_while_held)
    RUN(click_bouncy_contact_counts_once)
    RUN(click_noise_is_ignored)
    RUN(click_with_slow_idle_polling)
    RUN(seek_repeats_long_while_held)
    RUN(seek_short_press_is_next)
    RUN(volume_repeat_timing)
    RUN(volume_repeat_no_burst_after_stall)
    RUN(button_held_at_start_is_ignored_until_released)
    RUN(button_held_at_start_no_long)
    RUN(button_out_buffer_is_bounded)
    RUN(encoder_wrap)
    RUN(encoder_multiplier_table)
    RUN(encoder_acceleration)
    RUN(encoder_dead_zone_and_partial_detents)
    RUN(encoder_several_detents_in_one_poll)
    RUN(encoder_two_counts_per_detent)
    RUN(encoder_reset_forgets_residue)
    RUN(max17048_conversions)
    RUN(lipo_curve)
    RUN(percent_hysteresis_discharge)
    RUN(percent_hysteresis_charge)
    RUN(percent_round_band)
    RUN(ema)
    RUN(hours_left)
    RUN(percent_rate_estimate)
    RUN(backlight_gamma)
    RUN(exp_sched_without_int_reads_every_poll)
    RUN(exp_sched_reads_on_int_and_fallback)
    RUN(exp_sched_bounce_is_not_stuck)
    RUN(exp_sched_stuck_low_line)
    RUN(exp_sched_int_missing_with_pull_up)
    RUN(board_pins_lite)
    RUN(board_gpio_in_use_synthetic)
)
