// SPDX-License-Identifier: Apache-2.0
// Output modes: wired (I2S DAC), Bluetooth (A2DP source) and Wi-Fi (web interface, no audio).
// They exclude each other because internal RAM does not hold two of the stacks at once.
//
// A switch runs on the service task:
//   1. player_cmd_set_sink(NULL), wait until the player reports no sink (it closed the old one);
//   2. tear the old side down: wired_sink_destroy / bt_audio_deinit / net_stop;
//   3. bring the new side up: wired_sink_create (+ the DAC reset hook on Pro) /
//      bt_audio_init (AVRCP buttons -> player) / net_start;
//   4. player_cmd_set_sink(new sink) (NULL in Wi-Fi mode), DSP for the new sink, EV_MODE_CHANGED.
// If Bluetooth or Wi-Fi cannot start (no memory), the player falls back to the wired output
// so it never ends up silent without a way back.
//
// Nothing is freed that another task may still use: a sink the player has not released yet
// (its loop can block for seconds in a card read) is not destroyed, and Bluetooth does not
// start while the Wi-Fi teardown still runs (both stacks do not fit in internal RAM). In
// both cases the switch stays pending and is retried.
#include <string.h>

#include "app_logic.h"
#include "app_priv.h"
#include "audio_out.h"
#include "core/events.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "hmi.h"
#include "net.h"
#include "sdkconfig.h"

static const char *TAG = "mode";

// One audio loop iteration can block for a readahead read (4 s) plus track-boundary file I/O.
#define RELEASE_WAIT_MS 15000u
#define RELEASE_WARN_MS 3000u
#define RELEASE_POLL_MS 20u
#define NET_RETRY_MS 1000u
#define SWITCH_RETRY_MS 2000u

static struct {
    const board_config_t *b;
    SemaphoreHandle_t lock;       // a switch or the shutdown is running
    SemaphoreHandle_t bt_lock;    // Bluetooth API calls vs bt_audio_init/deinit
    SemaphoreHandle_t sink_lock;  // the sink pointer vs buffered_frames()/headphones queries
    volatile output_mode_t cur, want;
    volatile bool pending, busy, up;
    audio_sink_t *wired;
    audio_sink_t *sink;
    bool hw_volume;
    uint32_t retry_at_ms;
} M;

static EXT_RAM_BSS_ATTR player_status_t s_st;  // scratch (service task / shutdown, under M.lock)

static const char *mode_name(output_mode_t m) {
    return m == OUTPUT_MODE_WIRED ? "wired" : m == OUTPUT_MODE_BLUETOOTH ? "bluetooth" : "wifi";
}

static const char *board_dac_name(board_dac_t d) {
    switch (d) {
    case BOARD_DAC_PCM5102A: return "PCM5102A";
    case BOARD_DAC_CS43131: return "CS43131";
    case BOARD_DAC_CS43198: return "CS43198";
    }
    return "DAC";
}

static void set_sink(audio_sink_t *s) {
    xSemaphoreTake(M.sink_lock, portMAX_DELAY);
    M.sink = s;
    M.hw_volume = s && (s->caps & SINK_CAP_HW_VOLUME);
    xSemaphoreGive(M.sink_lock);
}

// Detach the sink from the player and wait until the player closed it. False when the
// player still holds it after RELEASE_WAIT_MS: the caller must not tear the sink down (the
// audio loop would write into freed memory once its blocked read returns).
static bool release_from_player(void) {
    player_t *p = app_player();
    if (!p) return true;  // no session: nothing plays (the card teardown runs on this task too)
    player_cmd_set_sink(p, NULL);
    audio_task_kick();
    for (uint32_t t = 0;; t += RELEASE_POLL_MS) {
        player_get_status(p, &s_st);
        if (!s_st.sink_name[0]) return true;
        if (t == RELEASE_WARN_MS) ESP_LOGW(TAG, "the player is slow to release the sink (audio loop blocked?)");
        if (t >= RELEASE_WAIT_MS) break;
        vTaskDelay(pdMS_TO_TICKS(RELEASE_POLL_MS));
        audio_task_kick();
    }
    ESP_LOGE(TAG, "the player did not release the sink in %u ms: the output stays up", (unsigned)RELEASE_WAIT_MS);
    return false;
}

// ----------------------------------------------------------------- Bluetooth ----

static void bt_remote(bt_remote_cmd_t cmd, int value, void *user) {
    (void)user;
    player_t *p = app_player();
    const settings_t *s = app_settings();
    if (!p) return;
    bool transport = s ? s->headset_buttons : true;
    switch (cmd) {
    case BT_REMOTE_PLAY_PAUSE:
        if (transport) player_cmd_toggle_pause(p);
        break;
    case BT_REMOTE_PLAY:
        if (transport) player_cmd_resume(p);
        break;
    case BT_REMOTE_PAUSE:
    case BT_REMOTE_STOP:
        if (transport) player_cmd_pause(p);  // stop would lose the position
        break;
    case BT_REMOTE_NEXT:
        if (transport) player_cmd_next(p);
        break;
    case BT_REMOTE_PREV:
        if (transport) player_cmd_prev(p);
        break;
    case BT_REMOTE_VOL_UP:
        player_cmd_volume_step(p, 1);
        break;
    case BT_REMOTE_VOL_DOWN:
        player_cmd_volume_step(p, -1);
        break;
    case BT_REMOTE_VOLUME_ABS:
        // The headphones changed their own volume (absolute volume): the player follows, and
        // the sink sends nothing back unless the player limits it.
        player_cmd_set_volume_db(p, bt_audio_volume_to_db(value));
        break;
    case BT_REMOTE_LINK_DOWN:
        // Headphones off, gone for good (reconnect attempts used up) or never connected:
        // pause, so the position does not freeze while the player counts as playing (auto
        // power-off, state saves every 30 s).
        if (g_app_playing) {
            player_cmd_pause(p);
            core_event_post_text(EV_TOAST, 0, app_tr("Наушники не подключены", "No headphones connected"));
        }
        break;
    }
    audio_task_kick();
}

static audio_sink_t *bt_up(void) {
    const settings_t *s = app_settings();
    bt_audio_config_t cfg = {
        .device_name = s->device_name[0] ? s->device_name : "Player",
        .allow_sbc_xq = s->bt_sbc_xq,
        .auto_reconnect = s->bt_auto_reconnect,
        .last_device = s->bt_last_device[0] ? s->bt_last_device : NULL,
        .state_dir = storage_available() ? APP_STATE_DIR : NULL,
        .remote_cb = bt_remote,
        .remote_user = NULL,
    };
    xSemaphoreTake(M.bt_lock, portMAX_DELAY);
    int rc = bt_audio_init(&cfg);
    xSemaphoreGive(M.bt_lock);
    if (rc != CORE_OK) {
        ESP_LOGE(TAG, "Bluetooth did not start: %s", core_err_name(rc));
        return NULL;
    }
    return bt_audio_sink();
}

static void bt_down(void) {
    xSemaphoreTake(M.bt_lock, portMAX_DELAY);
    bt_audio_deinit();
    xSemaphoreGive(M.bt_lock);
}

// ---------------------------------------------------------------------- wired ----

static audio_sink_t *wired_up(void) {
    if (M.wired) return M.wired;
    audio_sink_t *w = wired_sink_create(M.b, hmi_i2c_bus());
    if (!w) {
        ESP_LOGE(TAG, "wired output (%s) did not start", board_dac_name(M.b->audio.dac));
        return NULL;
    }
    if (M.b->audio.dac_reset < 0 && M.b->audio.dac_reset_exp_bit >= 0) {
        wired_sink_set_dac_reset(w, board_io_dac_reset, NULL);
    }
    xSemaphoreTake(M.sink_lock, portMAX_DELAY);
    M.wired = w;
    xSemaphoreGive(M.sink_lock);
    return w;
}

static void wired_down(void) {
    if (!M.wired) return;
    xSemaphoreTake(M.sink_lock, portMAX_DELAY);
    audio_sink_t *w = M.wired;
    M.wired = NULL;
    xSemaphoreGive(M.sink_lock);
    wired_sink_destroy(w);
}

// ------------------------------------------------------------------ switching ----

// False when the old side is still going down (Wi-Fi teardown): M.up stays set.
static bool teardown(output_mode_t m) {
    set_sink(NULL);
    switch (m) {
    case OUTPUT_MODE_WIRED:
        wired_down();
        break;
    case OUTPUT_MODE_BLUETOOTH:
        bt_down();
        break;
    case OUTPUT_MODE_WIFI:
        if (net_stop() != CORE_OK) return false;
        break;
    }
    M.up = false;
    return true;
}

// Keep the switch pending and try again after delay_ms.
static void retry_later(uint32_t delay_ms) {
    M.pending = true;
    M.retry_at_ms = app_now_ms() + delay_ms;
    if (!M.retry_at_ms) M.retry_at_ms = 1;
    M.busy = false;
}

typedef enum { UP_OK = 0, UP_FAILED, UP_RETRY } up_result_t;

static up_result_t bringup(output_mode_t m, audio_sink_t **sink) {
    *sink = NULL;
    switch (m) {
    case OUTPUT_MODE_WIRED:
        *sink = wired_up();
        return UP_OK;  // a missing DAC still counts as "wired": nothing better to fall back to
    case OUTPUT_MODE_BLUETOOTH:
#if CONFIG_PLAYER_ENABLE_BLUETOOTH
        *sink = bt_up();
        return *sink ? UP_OK : UP_FAILED;
#else
        ESP_LOGW(TAG, "Bluetooth is disabled in this build (CONFIG_PLAYER_ENABLE_BLUETOOTH)");
        return UP_FAILED;
#endif
    case OUTPUT_MODE_WIFI: {
#if !CONFIG_PLAYER_ENABLE_WIFI
        ESP_LOGW(TAG, "Wi-Fi mode is disabled in this build (CONFIG_PLAYER_ENABLE_WIFI)");
        return UP_FAILED;
#endif
        net_config_t nc;
        app_net_config(&nc);
        int rc = net_start(&nc);
        if (rc == CORE_EAGAIN) return UP_RETRY;  // the previous Wi-Fi session is still tearing down
        if (rc != CORE_OK) ESP_LOGE(TAG, "Wi-Fi did not start: %s", core_err_name(rc));
        return rc == CORE_OK ? UP_OK : UP_FAILED;
    }
    }
    return UP_FAILED;
}

static void do_switch(output_mode_t target) {
    uint32_t t0 = app_now_ms();
    M.busy = true;
    if (!release_from_player()) {
        retry_later(SWITCH_RETRY_MS);
        return;
    }
    if (M.up && !teardown(M.cur)) {
        ESP_LOGW(TAG, "%s mode is still stopping: %s later", mode_name(M.cur), mode_name(target));
        retry_later(NET_RETRY_MS);
        return;
    }
    audio_sink_t *sink = NULL;
    up_result_t r = bringup(target, &sink);
    if (r == UP_RETRY) {
        M.cur = target;
        M.up = false;
        retry_later(NET_RETRY_MS);
        return;
    }
    if (r == UP_FAILED) {
        const char *msg = target == OUTPUT_MODE_BLUETOOTH ? app_tr("Bluetooth не запустился", "Bluetooth did not start")
                                                          : app_tr("Wi-Fi не запустился", "Wi-Fi did not start");
        core_event_post_text(EV_TOAST, 0, msg);
        target = OUTPUT_MODE_WIRED;
        M.want = target;
        bringup(target, &sink);
    }
    M.cur = target;
    M.up = true;
    set_sink(sink);
    player_t *p = app_player();
    if (p && sink) {
        player_cmd_set_sink(p, sink);
        audio_task_kick();
    }
    app_apply_dsp();
    settings_t *s = app_settings();
    if (s->mode != target) {
        s->mode = target;
        app_settings_changed();
    }
    M.busy = false;
    ESP_LOGI(TAG, "mode %s in %u ms", mode_name(target), (unsigned)(app_now_ms() - t0));
    core_event_post_simple(EV_MODE_CHANGED, (int32_t)target, 0);
}

// ------------------------------------------------------------------ public ----

void mode_init(const board_config_t *board) {
    M.b = board;
    M.lock = xSemaphoreCreateMutex();
    M.bt_lock = xSemaphoreCreateMutex();
    M.sink_lock = xSemaphoreCreateMutex();
    M.cur = M.want = OUTPUT_MODE_WIRED;
    M.pending = false;
}

void mode_request(output_mode_t m) {
    if (m > OUTPUT_MODE_WIFI) return;
    if (m == M.want && (M.pending || M.up)) return;
    M.want = m;
    M.pending = true;
    M.retry_at_ms = 0;
    app_svc_kick();
}

void mode_service(void) {
    if (!M.pending || !M.lock) return;
    if (M.retry_at_ms && (int32_t)(app_now_ms() - M.retry_at_ms) < 0) return;
    xSemaphoreTake(M.lock, portMAX_DELAY);
    M.pending = false;
    M.retry_at_ms = 0;
    output_mode_t target = M.want;
    if (!(M.up && target == M.cur)) {
        do_switch(target);
    } else {
        // Same mode, but a new session may need the sink.
        player_t *p = app_player();
        if (p && M.sink) player_cmd_set_sink(p, M.sink);
    }
    xSemaphoreGive(M.lock);
}

output_mode_t mode_current(void) { return M.cur; }

bool mode_busy(void) { return M.busy || M.pending; }

audio_sink_t *mode_sink(void) { return M.sink; }

bool mode_sink_hw_volume(void) { return M.hw_volume; }

const char *mode_dac_name(void) {
    const char *n = NULL;
    if (M.sink_lock && xSemaphoreTake(M.sink_lock, pdMS_TO_TICKS(20)) == pdTRUE) {
        if (M.wired) n = wired_sink_dac_name(M.wired);  // a static string of the driver
        xSemaphoreGive(M.sink_lock);
    }
    if (n && *n) return n;
    return M.b ? board_dac_name(M.b->audio.dac) : "";
}

bool mode_bt_try_lock(void) {
    if (!M.bt_lock || M.cur != OUTPUT_MODE_BLUETOOTH) return false;
    return xSemaphoreTake(M.bt_lock, 0) == pdTRUE;
}

void mode_bt_unlock(void) { xSemaphoreGive(M.bt_lock); }

uint32_t mode_sink_buffered_frames(void) {
    if (!M.sink_lock || xSemaphoreTake(M.sink_lock, 0) != pdTRUE) return 0;
    uint32_t n = (M.sink && M.sink->buffered_frames) ? M.sink->buffered_frames(M.sink) : 0;
    xSemaphoreGive(M.sink_lock);
    return n;
}

int mode_dac_headphones(void) {
    if (!M.sink_lock || M.cur != OUTPUT_MODE_WIRED) return -1;
    if (xSemaphoreTake(M.sink_lock, pdMS_TO_TICKS(50)) != pdTRUE) return -1;
    int r = -1;
    bool plugged = false;
    if (M.wired && M.sink == M.wired && wired_sink_headphones(M.wired, &plugged) == CORE_OK) r = plugged ? 1 : 0;
    xSemaphoreGive(M.sink_lock);
    return r;
}

void mode_shutdown(void) {
    if (!M.lock) return;
    if (xSemaphoreTake(M.lock, pdMS_TO_TICKS(25000)) != pdTRUE) {
        ESP_LOGE(TAG, "mode switch still running at shutdown");
        return;
    }
    // A sink the player still holds stays as it is: the chip goes to sleep anyway, and
    // freeing it could crash the audio loop before the state is safe.
    if (release_from_player() && M.up) teardown(M.cur);
    M.pending = false;
    xSemaphoreGive(M.lock);
}
