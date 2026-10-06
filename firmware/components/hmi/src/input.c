// SPDX-License-Identifier: Apache-2.0
// Input task (core 0, priority 10): wheel through PCNT quadrature decoding, buttons from
// GPIO and the I/O expander, HOLD switch, headphone detect, battery refresh. Posts
// ui_input_t into a queue that the UI task reads; the UI decides what HOLD blocks.
//
// Polling: every 10 ms while anything happens or the screen is on, every 40 ms otherwise.
// With an expander INT line (Lite GPIO39, Pro GPIO36) the expander is read only when INT is
// low, while one of its keys is busy, and every 100 ms as a fallback (input_logic.h,
// exp_sched_t); an INT line stuck low, or one that misses changes (wire not connected),
// switches to reading on every 10 ms poll.
// After a deep-sleep wake by a key, that key is ignored until it is released.
// An enabled PCNT unit holds an ESP_PM_APB_FREQ_MAX lock (its glitch filter counts APB
// cycles), which keeps the CPU at >= 80 MHz and forbids light sleep. So while the screen is
// off and nothing moved for 3 s the unit is disabled; the task then samples the A/B pins
// each poll and posts UI_IN_WAKE on the first movement, which re-enables counting.
#include <stdio.h>
#include <string.h>

#include "core/events.h"
#include "driver/gpio.h"
#include "driver/pulse_cnt.h"
#include "esp_log.h"
#include "esp_pm.h"
#include "esp_sleep.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "hmi_priv.h"
#include "hmi_util.h"
#include "input_logic.h"
#include "sdkconfig.h"

static const char *TAG = "hmi.input";

#define INPUT_TASK_STACK 4096
#define INPUT_TASK_PRIO 10
#define INPUT_TASK_CORE 0
#define INPUT_QUEUE_DEPTH 16

#define POLL_ACTIVE_MS 10
#define POLL_IDLE_MS 40
#define ACTIVE_LINGER_MS 3000      // fast polling and PCNT on after the last activity
#define STUCK_BUTTON_MS 30000      // a button held longer no longer keeps the CPU awake
#define HOLD_DEBOUNCE_MS 30
#define HP_DEBOUNCE_MS 150         // jack contacts bounce for tens of ms on insertion
#define BATTERY_PERIOD_MS 5000
#define WAKE_REPEAT_MS 500         // UI_IN_WAKE rate limit while the wheel turns in idle
#define WAKE_ROTATE_MUTE_MS 300    // the spin that woke the screen does not scroll
#define PCNT_LIMIT 30000           // counter wraps to 0 at +-limit, handled by encoder_wrap_delta
#define PCNT_GLITCH_NS 1000
#define EXP_FAILS_TO_RECOVER 20    // 200 ms of failed expander reads
#define EXP_RECOVER_INTERVAL_MS 1000
#define WAKE_READ_TRIES 5          // expander reads at start after a wake by a key
#define PENDING_STEPS_MAX (INPUT_ROTATE_MAX_STEPS * 4)

static struct {
    const board_config_t *board;
    QueueHandle_t queue;
    TaskHandle_t task;

    btn_machine_t btn[BTN_COUNT];
    bool btn_present[BTN_COUNT];
    bool btn_on_exp[BTN_COUNT];  // read from the expander (only)
    int8_t boot_back_gpio;  // Lite: BOOT button (GPIO0) as a second BACK

    level_debounce_t hold;
    bool hold_present;
    bool hold_unsent;       // HOLD change not queued yet (queue was full)
    level_debounce_t hp;
    bool hp_present;

    bool exp_needed;
    bool exp_valid;
    int8_t int_gpio;        // expander INT, -1 = none
    exp_sched_t sched;
    uint16_t exp_levels;
    uint32_t exp_fails;
    uint32_t exp_last_recover_ms;

    pcnt_unit_handle_t pcnt;
    pcnt_channel_handle_t chan_a, chan_b;
    bool pcnt_running;
    int last_count;
    encoder_accel_t enc;
    int last_ab;            // idle sampling of the A/B pins, -1 = unknown
    bool rotate_muted;      // discard steps until rotate_mute_until_ms
    uint32_t rotate_mute_until_ms;
    int32_t pending_steps;

    volatile bool reverse_user;
    volatile bool hold_active;
    volatile bool hp_plugged;
    uint32_t last_activity_ms;
    bool wake_posted;
    uint32_t last_wake_post_ms;
    uint32_t next_battery_ms;
    bool battery_first;
    uint32_t drops;
} s_in = {.boot_back_gpio = -1, .last_ab = -1, .int_gpio = -1};

static uint32_t now_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

// ---------------------------------------------------------------------------
// Queue
// ---------------------------------------------------------------------------
static bool post_input(ui_input_type_t type, int16_t steps) {
    ui_input_t ev = {.type = type, .steps = steps};
    if (xQueueSend(s_in.queue, &ev, 0) == pdTRUE) return true;
    if ((s_in.drops++ % 50) == 0) ESP_LOGW(TAG, "input queue full, event %d dropped", (int)type);
    return false;
}

static void flush_rotation(void) {
    if (!s_in.pending_steps) return;
    ui_input_t ev = {.type = UI_IN_ROTATE, .steps = (int16_t)s_in.pending_steps};
    // Kept for the next poll when the queue is full: turning is merged, never lost.
    if (xQueueSend(s_in.queue, &ev, 0) == pdTRUE) s_in.pending_steps = 0;
}

static void flush_hold(void) {
    if (!s_in.hold_unsent) return;
    ui_input_t ev = {.type = s_in.hold.stable ? UI_IN_HOLD_ON : UI_IN_HOLD_OFF, .steps = 0};
    if (xQueueSend(s_in.queue, &ev, 0) == pdTRUE) s_in.hold_unsent = false;
}

// ---------------------------------------------------------------------------
// Raw sources
// ---------------------------------------------------------------------------
static bool pin_active(const board_button_pin_t *p) {
    if (p->gpio >= 0) {
        int lv = gpio_get_level((gpio_num_t)p->gpio);
        if (p->active_low ? lv == 0 : lv == 1) return true;
    }
    if (p->expander_bit >= 0 && s_in.exp_valid) {
        bool lv = (s_in.exp_levels >> p->expander_bit) & 1u;
        if (p->active_low ? !lv : lv) return true;
    }
    return false;
}

static bool button_raw(board_button_t b) {
    bool pressed = pin_active(&s_in.board->buttons[b]);
    if (b == BTN_BACK && s_in.boot_back_gpio >= 0 && gpio_get_level((gpio_num_t)s_in.boot_back_gpio) == 0) {
        pressed = true;
    }
    return pressed;
}

static bool headphones_raw(void) {
    int lv = gpio_get_level((gpio_num_t)s_in.board->headphone_detect);
    return s_in.board->headphone_detect_active_low ? lv == 0 : lv == 1;
}

static void read_expander(uint32_t now) {
    if (!s_in.exp_needed) return;
    uint16_t lv;
    esp_err_t err = hmi_expander_read(&lv);
    if (err == ESP_OK) {
        if (s_in.exp_fails >= EXP_FAILS_TO_RECOVER) {
            ESP_LOGI(TAG, "expander answers again");
            hmi_i2c_recover();  // it may have lost its outputs/configuration meanwhile
        }
        s_in.exp_levels = lv;
        s_in.exp_valid = true;
        s_in.exp_fails = 0;
        return;
    }
    // Keep the last good levels: a single failed read must not release held buttons. After
    // EXP_FAILS_TO_RECOVER failures treat every expander button as released, so a held VOL+
    // cannot keep repeating while the bus is dead.
    if (++s_in.exp_fails == EXP_FAILS_TO_RECOVER) {
        ESP_LOGW(TAG, "expander read: %s", esp_err_to_name(err));
        s_in.exp_valid = false;
    }
    if (s_in.exp_fails == EXP_FAILS_TO_RECOVER ||
        (s_in.exp_fails > EXP_FAILS_TO_RECOVER &&
         (uint32_t)(now - s_in.exp_last_recover_ms) >= EXP_RECOVER_INTERVAL_MS)) {
        s_in.exp_last_recover_ms = now;
        hmi_i2c_recover();
    }
}

static bool int_low(void) { return s_in.int_gpio >= 0 && gpio_get_level((gpio_num_t)s_in.int_gpio) == 0; }

// A key on the expander is pressed or debouncing (its release must be seen even if INT is
// missed), or the HOLD switch on it is debouncing.
static bool expander_busy(void) {
    for (int b = 0; b < BTN_COUNT; b++) {
        if (s_in.btn_present[b] && s_in.btn_on_exp[b] && btn_machine_busy(&s_in.btn[b])) return true;
    }
    return s_in.hold_present && s_in.btn_on_exp[BTN_HOLD] && s_in.hold.pending;
}

static void poll_expander(uint32_t now) {
    if (!s_in.exp_needed) return;
    exp_read_t why = exp_sched_reason(&s_in.sched, int_low(), expander_busy(), now);
    if (why == EXP_READ_NONE) return;
    bool had = s_in.exp_valid;
    uint16_t before = s_in.exp_levels;
    read_expander(now);
    bool ok = s_in.exp_fails == 0;
    if (exp_sched_after_read(&s_in.sched, ok, int_low(), now)) {
        ESP_LOGW(TAG, "expander INT on GPIO%d stays low: not connected? Polling the keys every %d ms", s_in.int_gpio,
                 POLL_ACTIVE_MS);
    }
    if (ok && had && exp_sched_note_levels(&s_in.sched, why, s_in.exp_levels != before)) {
        ESP_LOGW(TAG, "expander INT on GPIO%d misses key changes: not connected? Polling the keys every %d ms",
                 s_in.int_gpio, POLL_ACTIVE_MS);
    }
}

static void config_input_pin(int gpio, bool active_low) {
    if (gpio < 0) return;
    bool pulls = hmi_gpio_has_pulls(gpio);
    gpio_config_t io = {
        .pin_bit_mask = 1ULL << gpio,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = (pulls && active_low) ? GPIO_PULLUP_ENABLE : GPIO_PULLUP_DISABLE,
        .pull_down_en = (pulls && !active_low) ? GPIO_PULLDOWN_ENABLE : GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    esp_err_t err = gpio_config(&io);
    if (err != ESP_OK) ESP_LOGW(TAG, "GPIO%d: %s", gpio, esp_err_to_name(err));
}

// ---------------------------------------------------------------------------
// Wheel
// ---------------------------------------------------------------------------
static esp_err_t encoder_setup(const board_config_t *b) {
    int a = b->encoder.a, bb = b->encoder.b;
    if (a < 0 || bb < 0) return ESP_ERR_NOT_SUPPORTED;
    // Internal pull-ups for a bare encoder to GND; GPIO34..39 need the module's resistors.
    config_input_pin(a, true);
    config_input_pin(bb, true);

    // The glitch filter threshold is computed from the APB frequency at this moment:
    // make sure DFS does not have APB at 40 MHz right now.
    esp_pm_lock_handle_t apb = NULL;
    if (esp_pm_lock_create(ESP_PM_APB_FREQ_MAX, 0, "input_init", &apb) == ESP_OK) esp_pm_lock_acquire(apb);

    pcnt_unit_config_t ucfg = {
        .low_limit = -PCNT_LIMIT,
        .high_limit = PCNT_LIMIT,
        .clk_src = PCNT_CLK_SRC_DEFAULT,
    };
    esp_err_t err = pcnt_new_unit(&ucfg, &s_in.pcnt);
    if (err == ESP_OK) {
        pcnt_glitch_filter_config_t f = {.max_glitch_ns = PCNT_GLITCH_NS};
        err = pcnt_unit_set_glitch_filter(s_in.pcnt, &f);
    }
    // x4 quadrature: each channel counts both edges of one signal, the other one gives
    // the direction.
    if (err == ESP_OK) {
        pcnt_chan_config_t ca = {.edge_gpio_num = a, .level_gpio_num = bb};
        err = pcnt_new_channel(s_in.pcnt, &ca, &s_in.chan_a);
    }
    if (err == ESP_OK) {
        pcnt_chan_config_t cb = {.edge_gpio_num = bb, .level_gpio_num = a};
        err = pcnt_new_channel(s_in.pcnt, &cb, &s_in.chan_b);
    }
    if (err == ESP_OK) {
        err = pcnt_channel_set_edge_action(s_in.chan_a, PCNT_CHANNEL_EDGE_ACTION_DECREASE,
                                           PCNT_CHANNEL_EDGE_ACTION_INCREASE);
    }
    if (err == ESP_OK) {
        err = pcnt_channel_set_level_action(s_in.chan_a, PCNT_CHANNEL_LEVEL_ACTION_KEEP,
                                            PCNT_CHANNEL_LEVEL_ACTION_INVERSE);
    }
    if (err == ESP_OK) {
        err = pcnt_channel_set_edge_action(s_in.chan_b, PCNT_CHANNEL_EDGE_ACTION_INCREASE,
                                           PCNT_CHANNEL_EDGE_ACTION_DECREASE);
    }
    if (err == ESP_OK) {
        err = pcnt_channel_set_level_action(s_in.chan_b, PCNT_CHANNEL_LEVEL_ACTION_KEEP,
                                            PCNT_CHANNEL_LEVEL_ACTION_INVERSE);
    }

    if (apb) {
        esp_pm_lock_release(apb);
        esp_pm_lock_delete(apb);
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "wheel PCNT on GPIO%d/%d: %s", a, bb, esp_err_to_name(err));
        if (s_in.chan_a) pcnt_del_channel(s_in.chan_a);
        if (s_in.chan_b) pcnt_del_channel(s_in.chan_b);
        if (s_in.pcnt) pcnt_del_unit(s_in.pcnt);
        s_in.chan_a = s_in.chan_b = NULL;
        s_in.pcnt = NULL;
        return err;
    }
    encoder_accel_init(&s_in.enc, b->encoder.steps_per_detent);
    ESP_LOGI(TAG, "wheel on GPIO%d/%d, %u counts per detent", a, bb, (unsigned)s_in.enc.counts_per_detent);
    return ESP_OK;
}

static int read_ab(void) {
    return (gpio_get_level((gpio_num_t)s_in.board->encoder.a) << 1) | gpio_get_level((gpio_num_t)s_in.board->encoder.b);
}

static void encoder_start(void) {
    esp_err_t err = pcnt_unit_enable(s_in.pcnt);
    if (err == ESP_OK) err = pcnt_unit_clear_count(s_in.pcnt);
    if (err == ESP_OK) err = pcnt_unit_start(s_in.pcnt);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "PCNT start: %s", esp_err_to_name(err));
        pcnt_unit_disable(s_in.pcnt);  // no-op error if enable failed
        return;
    }
    s_in.last_count = 0;
    encoder_accel_reset(&s_in.enc);
    s_in.pcnt_running = true;
}

static void encoder_stop(void) {
    pcnt_unit_stop(s_in.pcnt);
    esp_err_t err = pcnt_unit_disable(s_in.pcnt);  // releases the APB_MAX lock
    if (err != ESP_OK) ESP_LOGW(TAG, "PCNT stop: %s", esp_err_to_name(err));
    s_in.pcnt_running = false;
    s_in.last_ab = read_ab();
}

// Returns true on wheel activity.
static bool encoder_poll(uint32_t now, bool want_running) {
    if (!s_in.pcnt) return false;
    bool activity = false;
    if (want_running && !s_in.pcnt_running) encoder_start();
    if (!want_running && s_in.pcnt_running) encoder_stop();

    if (s_in.pcnt_running) {
        int count = 0;
        if (pcnt_unit_get_count(s_in.pcnt, &count) == ESP_OK) {
            int32_t delta = encoder_wrap_delta(s_in.last_count, count, PCNT_LIMIT);
            s_in.last_count = count;
            if (delta) activity = true;
            int32_t steps = encoder_accel_update(&s_in.enc, delta, now);
            if (s_in.rotate_muted) {
                if (input_time_reached(now, s_in.rotate_mute_until_ms)) s_in.rotate_muted = false;
                else steps = 0;
            }
            if (steps) {
                if (s_in.board->encoder.reverse != s_in.reverse_user) steps = -steps;
                int32_t p = s_in.pending_steps + steps;
                if (p > PENDING_STEPS_MAX) p = PENDING_STEPS_MAX;
                if (p < -PENDING_STEPS_MAX) p = -PENDING_STEPS_MAX;
                s_in.pending_steps = p;
            }
        }
        flush_rotation();
    } else {
        // Counter off: any change of the A/B levels between polls means the wheel moved.
        int ab = read_ab();
        if (s_in.last_ab >= 0 && ab != s_in.last_ab) {
            activity = true;
            if (!s_in.wake_posted || (uint32_t)(now - s_in.last_wake_post_ms) >= WAKE_REPEAT_MS) {
                s_in.wake_posted = true;
                s_in.last_wake_post_ms = now;
                s_in.rotate_muted = true;
                s_in.rotate_mute_until_ms = now + WAKE_ROTATE_MUTE_MS;
                post_input(UI_IN_WAKE, 0);
            }
        }
        s_in.last_ab = ab;
    }
    return activity;
}

// ---------------------------------------------------------------------------
// Poll
// ---------------------------------------------------------------------------
static bool button_keeps_awake(const btn_machine_t *m, uint32_t now) {
    if (m->deb.pending) return true;
    return m->deb.stable && (uint32_t)(now - m->pressed_at_ms) < STUCK_BUTTON_MS;
}

// One poll; returns true when the next poll should come soon (POLL_ACTIVE_MS).
static bool poll_once(uint32_t now) {
    bool activity = false;
    bool busy = false;

    poll_expander(now);

    if (s_in.hold_present) {
        if (level_debounce_update(&s_in.hold, pin_active(&s_in.board->buttons[BTN_HOLD]), now)) {
            s_in.hold_active = s_in.hold.stable;
            s_in.hold_unsent = true;
            activity = true;
        }
        flush_hold();
    }

    for (int b = 0; b < BTN_COUNT; b++) {
        if (!s_in.btn_present[b]) continue;
        ui_input_t evs[2];
        int n = btn_machine_update(&s_in.btn[b], button_raw((board_button_t)b), now, evs, 2);
        for (int i = 0; i < n; i++) post_input(evs[i].type, 0);
        if (n) activity = true;
        if (button_keeps_awake(&s_in.btn[b], now)) busy = true;
    }

    bool screen = display_is_awake();
    bool recent = (uint32_t)(now - s_in.last_activity_ms) < ACTIVE_LINGER_MS;
    if (encoder_poll(now, screen || recent || busy || activity)) activity = true;

    if (s_in.hp_present && level_debounce_update(&s_in.hp, headphones_raw(), now)) {
        s_in.hp_plugged = s_in.hp.stable;
        ESP_LOGI(TAG, "headphones %s", s_in.hp_plugged ? "plugged" : "unplugged");
        core_event_post_simple(EV_HEADPHONES, s_in.hp_plugged ? 1 : 0, 0);
    }

    if (input_time_reached(now, s_in.next_battery_ms)) {
        s_in.next_battery_ms = now + BATTERY_PERIOD_MS;
        battery_service(s_in.battery_first);  // first run: tell the (now running) UI once
        s_in.battery_first = false;
    }

    if (activity || busy) s_in.last_activity_ms = now;
    // An INT line stuck low: the keys on the expander are only seen by fast polling.
    bool int_stuck = s_in.exp_needed && s_in.sched.stuck;
    return busy || screen || int_stuck || s_in.pending_steps || s_in.hold_unsent ||
           (uint32_t)(now - s_in.last_activity_ms) < ACTIVE_LINGER_MS;
}

static void input_task(void *arg) {
    TickType_t last = xTaskGetTickCount();
    for (;;) {
        bool active = poll_once(now_ms());
        TickType_t period = pdMS_TO_TICKS(active ? POLL_ACTIVE_MS : POLL_IDLE_MS);
        if (period == 0) period = 1;
        // Late (the task was starved): restart the schedule instead of polling in a burst.
        if (xTaskDelayUntil(&last, period) == pdFALSE) last = xTaskGetTickCount();
    }
}

// ---------------------------------------------------------------------------
// Public
// ---------------------------------------------------------------------------
QueueHandle_t input_init(const board_config_t *board) {
    if (s_in.task) return s_in.queue;
    if (!board) return NULL;
    s_in.board = board;
    s_in.queue = xQueueCreate(INPUT_QUEUE_DEPTH, sizeof(ui_input_t));
    if (!s_in.queue) {
        ESP_LOGE(TAG, "no mem for the input queue");
        return NULL;
    }

    // Which buttons exist and where.
    bool exp = hmi_expander_present();
    uint16_t out_mask = hmi_expander_output_mask();
    for (int b = 0; b < BTN_COUNT; b++) {
        const board_button_pin_t *p = &board->buttons[b];
        bool on_gpio = p->gpio >= 0;
        bool on_exp = p->expander_bit >= 0 && p->expander_bit < 16 && exp && !(out_mask & (1u << p->expander_bit));
        if (p->expander_bit >= 0 && !on_exp && !on_gpio) {
            ESP_LOGW(TAG, "button %d is on expander bit %d, which is not available", b, p->expander_bit);
        }
        if (on_gpio) config_input_pin(p->gpio, p->active_low);
        if (on_exp) s_in.exp_needed = true;
        s_in.btn_on_exp[b] = on_exp && !on_gpio;
        if (b == BTN_HOLD) {
            s_in.hold_present = on_gpio || on_exp;
        } else {
            s_in.btn_present[b] = on_gpio || on_exp;
        }
    }
#if CONFIG_PLAYER_BOARD_LITE
    // DevKitC BOOT button: a free extra BACK key, unless the board uses GPIO0 elsewhere.
    if (!board_gpio_in_use(board, 0)) {
        s_in.boot_back_gpio = 0;
        config_input_pin(0, true);
        s_in.btn_present[BTN_BACK] = true;
    }
#endif

    uint32_t now = now_ms();
    if (s_in.exp_needed && board->expander.int_gpio >= 0) {
        // Open drain, active low: the board carries the pull-up (GPIO34..39 have none).
        s_in.int_gpio = board->expander.int_gpio;
        config_input_pin(s_in.int_gpio, true);
    }
    exp_sched_init(&s_in.sched, s_in.int_gpio >= 0, now);
    // Woken from deep sleep by a key (wake GPIO or expander INT): that key must not act as
    // well. btn_machine_init() ignores keys held now until they are released, so the
    // expander read has to succeed here; retry a few times.
    const uint32_t causes = esp_sleep_get_wakeup_causes();
    bool key_wake = (causes & ((1u << ESP_SLEEP_WAKEUP_EXT0) | (1u << ESP_SLEEP_WAKEUP_EXT1))) != 0;
    read_expander(now);
    for (int i = 1; key_wake && s_in.exp_needed && s_in.exp_fails && i < WAKE_READ_TRIES; i++) {
        vTaskDelay(pdMS_TO_TICKS(5));
        read_expander(now_ms());
    }
    exp_sched_after_read(&s_in.sched, s_in.exp_fails == 0, int_low(), now);
    bool wake_key_held = false;
    for (int b = 0; b < BTN_COUNT; b++) {
        if (!s_in.btn_present[b]) continue;
        bool held = button_raw((board_button_t)b);
        btn_machine_init(&s_in.btn[b], input_button_action((board_button_t)b), held, now);
        if (held) wake_key_held = true;
    }
    if (key_wake) ESP_LOGI(TAG, "woken by a key%s", wake_key_held ? ": ignored until released" : "");
    if (s_in.hold_present) {
        level_debounce_init(&s_in.hold, pin_active(&board->buttons[BTN_HOLD]), HOLD_DEBOUNCE_MS, now);
        s_in.hold_active = s_in.hold.stable;
        s_in.hold_unsent = s_in.hold.stable;  // tell the UI when the player starts in HOLD
        flush_hold();
    }
    if (board->headphone_detect >= 0) {
        config_input_pin(board->headphone_detect, board->headphone_detect_active_low);
        level_debounce_init(&s_in.hp, headphones_raw(), HP_DEBOUNCE_MS, now);
        s_in.hp_plugged = s_in.hp.stable;
        s_in.hp_present = true;
    }
    if (encoder_setup(board) != ESP_OK) ESP_LOGW(TAG, "no wheel");

    s_in.last_activity_ms = now;
    s_in.next_battery_ms = now + BATTERY_PERIOD_MS;
    s_in.battery_first = true;

    BaseType_t ok = xTaskCreatePinnedToCore(input_task, "input", INPUT_TASK_STACK, NULL, INPUT_TASK_PRIO, &s_in.task,
                                            INPUT_TASK_CORE);
    if (ok != pdPASS) {
        ESP_LOGE(TAG, "cannot start the input task");
        s_in.task = NULL;
        return NULL;
    }
    char exp_mode[24] = "unused";
    if (s_in.exp_needed && s_in.int_gpio >= 0) {
        snprintf(exp_mode, sizeof exp_mode, "INT on GPIO%d", s_in.int_gpio);
    } else if (s_in.exp_needed) {
        snprintf(exp_mode, sizeof exp_mode, "polled");
    }
    ESP_LOGI(TAG, "input ready: HOLD %s, headphone detect %s, expander %s", s_in.hold_present ? "yes" : "no",
             s_in.hp_present ? "yes" : "no", exp_mode);
    return s_in.queue;
}

bool input_hold_active(void) { return s_in.hold_active; }

void input_set_wheel_reverse(bool reverse) { s_in.reverse_user = reverse; }

bool input_headphones_plugged(void) { return s_in.hp_present && s_in.hp_plugged; }

bool input_task_running(void) { return s_in.task != NULL; }
