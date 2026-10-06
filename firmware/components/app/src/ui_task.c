// SPDX-License-Identifier: Apache-2.0
// UI task (core 0, priority 5): owns LVGL. It creates the display (display_init) and the UI
// (ui_init, boot screen first), then loops: input events from the hmi input task, events from
// the core and the platform (the event sink in app.c queues them here), ui_tick() every
// 20 ms, lv_timer_handler() at up to 30 frames per second while the screen is on.
//
// Rules applied here because they need the UI or its events:
//   - headphones pulled out in wired mode -> pause;
//   - the player's state changes -> save its state (pause/stop) via the service task;
//   - auto power-off after settings.auto_off_min without playback or key presses the UI
//     took (keys blocked by HOLD do not count), not while the card is with the USB reader,
//     a client is on our access point, or the web interface was used in the last 2 minutes
//     (station mode has no client count);
//   - battery below 3 % or 3.40 V (three readings) -> low battery screen, save, power off
//     (the UI itself warns at 10 %).
// Without a display the task still runs these rules and maps the keys to the player.
#include <string.h>

#include "app_logic.h"
#include "app_priv.h"
#include "audio_out.h"
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "hmi.h"
#include "net.h"
#include "ui/ui.h"

static const char *TAG = "ui_task";

#define UI_STACK 10240
#define UI_PRIO 5
#define UI_CORE 0
#define UI_TICK_MS 20u
#define UI_FRAME_MS 33u
#define UI_IDLE_WAIT_MS 200u   // screen off: wake at least this often
#define UI_POLICY_MS 1000u
#define UI_READY_WAIT_MS 5000u
#define LOW_BATTERY_SCREEN_MS 3000u

static struct {
    const board_config_t *b;
    const ui_model_t *model;
    TaskHandle_t task;
    SemaphoreHandle_t ready;
    QueueHandle_t events;          // core + app events (app.c posts, this task reads)
    QueueSetHandle_t set;
    QueueHandle_t input;           // member of the set once attached
    QueueHandle_t volatile input_pending;
    volatile bool ui_ready;
    bool has_display;
    uint32_t last_tick, last_policy, last_frame;
    app_autooff_t autooff;
    app_batt_policy_t batt;
    bool shutting_down;
    // Session barrier (ui_task_sync): the service task waits until the UI task is back in
    // its loop, i.e. no longer inside a call that uses an old player or library pointer.
    SemaphoreHandle_t sync_sem;
    volatile uint32_t sync_seq;    // last barrier requested (service task only)
    volatile uint32_t sync_done;   // last barrier the UI task reached
    volatile bool parked;          // the UI task waits for the service task (format, power off)
} T;

bool ui_task_is_current(void) { return T.task && xTaskGetCurrentTaskHandle() == T.task; }

void ui_task_park(bool parked) {
    T.parked = parked;
    if (parked && T.sync_sem) xSemaphoreGive(T.sync_sem);  // a waiting barrier can return now
}

bool ui_task_sync(uint32_t timeout_ms) {
    if (!T.task || !T.sync_sem || ui_task_is_current() || T.parked) return true;
    uint32_t seq = ++T.sync_seq;
    core_event_t ev;
    memset(&ev, 0, sizeof ev);
    ev.type = (core_event_type_t)APP_EV_SYNC;
    ev.a = (int32_t)seq;
    const TickType_t limit = pdMS_TO_TICKS(timeout_ms);
    const TickType_t t0 = xTaskGetTickCount();
    if (xQueueSend(T.events, &ev, limit) != pdTRUE) return false;
    for (;;) {
        if ((int32_t)(T.sync_done - seq) >= 0 || T.parked) return true;
        TickType_t elapsed = xTaskGetTickCount() - t0;
        if (elapsed >= limit) return false;
        xSemaphoreTake(T.sync_sem, limit - elapsed);  // given by the UI task (or a stale give: loop)
    }
}

bool ui_task_ui_ready(void) { return T.ui_ready || (T.task && !T.has_display); }

// ------------------------------------------------------------------ power ----

static void do_power_off(bool low_battery) {
    if (T.shutting_down) return;
    T.shutting_down = true;
    ESP_LOGW(TAG, "power off%s", low_battery ? " (battery empty)" : "");
    if (low_battery && T.ui_ready) {
        ui_debug_open("low_battery");
        ui_screen_wake();
        lv_refr_now(NULL);
        vTaskDelay(pdMS_TO_TICKS(LOW_BATTERY_SCREEN_MS));
    }
    app_power_off(low_battery);  // on this task: saves and never returns
}

static void do_reboot(void) {
    if (T.shutting_down) return;
    T.shutting_down = true;
    app_reboot();
}

static void policies(uint32_t now) {
    if (g_app_playing) app_autooff_activity(&T.autooff, now);
    const settings_t *s = app_settings();

    battery_status_t b;
    battery_get(&b);
    if (app_battery_should_power_off(&T.batt, &b, now)) {
        do_power_off(true);
        return;
    }

    app_autooff_hold_t h = {
        .usb_reader = storage_state() == STORAGE_USB,
        .wifi_mode = mode_current() == OUTPUT_MODE_WIFI,
        .web_idle_ms = UINT32_MAX,
    };
    if (h.wifi_mode) {
        wifi_status_t w;
        net_status(&w);
        h.wifi_clients = w.clients;
        h.wifi_starting = w.state == WIFI_STATE_STARTING;
        h.web_idle_ms = net_idle_ms();  // station mode: the requests are the only sign of use
    }
    if (app_autooff_hold(&h)) app_autooff_activity(&T.autooff, now);
    if (app_autooff_due(&T.autooff, now, s->auto_off_min)) {
        ESP_LOGI(TAG, "no playback for %u min: auto power off", (unsigned)s->auto_off_min);
        do_power_off(false);
    }
}

// ------------------------------------------------------------------ events ----

static void remember_bt_device(void) {
    bt_device_t dev[8];
    if (!mode_bt_try_lock()) return;
    uint32_t n = bt_audio_devices(dev, CORE_ARRAY_SIZE(dev));
    mode_bt_unlock();
    if (n > CORE_ARRAY_SIZE(dev)) n = CORE_ARRAY_SIZE(dev);
    settings_t *s = app_settings();
    for (uint32_t i = 0; i < n; i++) {
        if (!dev[i].connected) continue;
        if (strcmp(s->bt_last_device, dev[i].addr) != 0 || strcmp(s->bt_last_name, dev[i].name) != 0) {
            core_strlcpy(s->bt_last_device, dev[i].addr, sizeof s->bt_last_device);
            core_strlcpy(s->bt_last_name, dev[i].name, sizeof s->bt_last_name);
            app_settings_changed();
        }
        return;
    }
}

static void app_event(const core_event_t *ev) {
    player_t *p = app_player();
    switch ((int)ev->type) {
    case EV_PLAYER_STATE:
        g_app_playing = ev->a == PLAYER_PLAYING;
        if (ev->a != PLAYER_PLAYING) app_request_state_save();
        app_autooff_activity(&T.autooff, app_now_ms());
        break;
    case EV_TRACK_CHANGED:
    case EV_QUEUE_CHANGED:
        app_request_state_save();
        break;
    case EV_VOLUME:
        app_settings()->volume_db = ev->f;  // saved with the player state, kept for the next session
        break;
    case EV_HEADPHONES:
        if (!ev->a && p && mode_current() == OUTPUT_MODE_WIRED && g_app_playing) {
            ESP_LOGI(TAG, "headphones out: pause");
            player_cmd_pause(p);
            audio_task_kick();
        }
        break;
    case EV_BT_STATE:
        if (ev->a == BT_STATE_CONNECTED) remember_bt_device();
        break;
    default:
        break;
    }
}

static void handle_event(const core_event_t *ev) {
    switch ((int)ev->type) {
    case APP_EV_APPLY_UI:
        if (T.ui_ready) ui_apply_settings();
        return;
    case APP_EV_OPEN_SCREEN:
        if (T.ui_ready) ui_debug_open(ev->text);
        return;
    case APP_EV_POWER_OFF:
        do_power_off(ev->a != 0);
        return;
    case APP_EV_REBOOT:
        do_reboot();
        return;
    case APP_EV_WAKE:
        return;
    case APP_EV_SYNC:
        T.sync_done = (uint32_t)ev->a;
        xSemaphoreGive(T.sync_sem);
        return;
    default:
        break;
    }
    app_event(ev);
    if (T.ui_ready) ui_on_event(ev);
}

// Keys without a display: transport and volume only.
static void headless_input(const ui_input_t *in) {
    player_t *p = app_player();
    if (!p) return;
    switch (in->type) {
    case UI_IN_PLAY: player_cmd_toggle_pause(p); break;
    case UI_IN_NEXT: player_cmd_next(p); break;
    case UI_IN_PREV: player_cmd_prev(p); break;
    case UI_IN_NEXT_LONG: player_cmd_seek_relative_ms(p, 10000); break;
    case UI_IN_PREV_LONG: player_cmd_seek_relative_ms(p, -10000); break;
    case UI_IN_VOL_UP: player_cmd_volume_step(p, 1); break;
    case UI_IN_VOL_DOWN: player_cmd_volume_step(p, -1); break;
    case UI_IN_PLAY_LONG: app_power_off(false); break;
    default: return;
    }
    audio_task_kick();
}

// A key counts as use for the auto power-off only when the UI took it: keys blocked by HOLD
// (a player in a pocket) must not keep it on. Before the UI is up every key counts.
static void handle_input(const ui_input_t *in) {
    bool used = true;
    if (T.ui_ready) {
        used = ui_input(in);
        audio_task_kick();  // the UI may have queued a player command
    } else {
        headless_input(in);
    }
    if (used) app_autooff_activity(&T.autooff, app_now_ms());
}

// ------------------------------------------------------------------ loop ----
// The task blocks on a queue set of the event queue and the input queue. Items of a set
// member are only received after xQueueSelectFromSet() returned that member (FreeRTOS rule),
// except for the input items drained while the input queue is added to the set.

// Add the input queue to the set once input_init() created it. A queue must be empty to join
// a set, and the input task may post at any time: drain, try, repeat.
static void attach_input(void) {
    QueueHandle_t q = T.input_pending;
    if (!q || T.input) return;
    ui_input_t in;
    for (int tries = 0; tries < 100; tries++) {
        while (xQueueReceive(q, &in, 0) == pdTRUE) handle_input(&in);
        if (xQueueAddToSet(q, T.set) == pdPASS) {
            T.input = q;
            return;
        }
    }
    ESP_LOGE(TAG, "cannot add the input queue to the queue set");
}

static void ui_task(void *arg) {
    (void)arg;
    lv_display_t *disp = display_init(T.b);
    T.has_display = disp != NULL;
    if (disp) {
        ui_init(disp, T.model);
        T.ui_ready = true;
        lv_timer_handler();  // first frame: the boot screen
    } else {
        ESP_LOGE(TAG, "no display: running without a UI");
    }
    uint32_t now = app_now_ms();
    app_autooff_activity(&T.autooff, now);
    T.last_tick = T.last_policy = T.last_frame = now;
    xSemaphoreGive(T.ready);

    ui_input_t in;
    core_event_t ev;
    uint32_t wait = UI_TICK_MS;
    for (;;) {
        // Everything that is queued, then the periodic work.
        TickType_t block = pdMS_TO_TICKS(wait);
        for (int i = 0; i < 48; i++) {
            QueueSetMemberHandle_t m = xQueueSelectFromSet(T.set, i == 0 ? (block ? block : 1) : 0);
            if (!m) break;
            if (m == (QueueSetMemberHandle_t)T.events) {
                if (xQueueReceive(T.events, &ev, 0) == pdTRUE) handle_event(&ev);
            } else if (T.input && m == (QueueSetMemberHandle_t)T.input) {
                if (xQueueReceive(T.input, &in, 0) == pdTRUE) handle_input(&in);
            }
        }
        attach_input();

        now = app_now_ms();
        if (now - T.last_tick >= UI_TICK_MS) {
            T.last_tick = now;
            if (T.ui_ready) ui_tick(now);
        }
        if (now - T.last_policy >= UI_POLICY_MS) {
            T.last_policy = now;
            policies(now);
        }
        bool screen_on = T.ui_ready && ui_screen_is_on();
        wait = UI_IDLE_WAIT_MS;
        if (T.ui_ready && (screen_on || now - T.last_frame >= UI_IDLE_WAIT_MS)) {
            T.last_frame = now;
            uint32_t next = lv_timer_handler();
            if (screen_on) wait = next < UI_FRAME_MS ? next : UI_FRAME_MS;
        }
        if (screen_on && wait > UI_TICK_MS) wait = UI_TICK_MS;
        if (wait < 2) wait = 2;
    }
}

bool ui_task_start(const board_config_t *board, const ui_model_t *model, QueueHandle_t events) {
    T.b = board;
    T.model = model;
    T.events = events;
    T.ready = xSemaphoreCreateBinary();
    T.sync_sem = xSemaphoreCreateBinary();
    // Room for every item of both member queues (events + 16 inputs).
    T.set = xQueueCreateSet(uxQueueSpacesAvailable(events) + uxQueueMessagesWaiting(events) + 16);
    if (!T.ready || !T.sync_sem || !T.set || xQueueAddToSet(events, T.set) != pdPASS) {
        ESP_LOGE(TAG, "no memory for the UI queues");
        return false;
    }
    BaseType_t ok = xTaskCreatePinnedToCore(ui_task, "ui", UI_STACK, NULL, UI_PRIO, &T.task, UI_CORE);
    if (ok != pdPASS) {
        ESP_LOGE(TAG, "cannot start the UI task");
        T.task = NULL;
        return false;
    }
    if (xSemaphoreTake(T.ready, pdMS_TO_TICKS(UI_READY_WAIT_MS)) != pdTRUE) ESP_LOGW(TAG, "UI start is slow");
    return true;
}

void ui_task_set_input(QueueHandle_t q) {
    T.input_pending = q;
    app_ui_post_simple(APP_EV_WAKE, 0, NULL);  // the UI task adds it to its queue set
}
