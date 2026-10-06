// SPDX-License-Identifier: Apache-2.0
// Firmware start-up and the shared services of the app component.
//
// platform_app_start() (main task, returns when everything runs):
//   core allocator/log/lock/clock hooks -> NVS -> board -> rollback state -> hmi_init ->
//   board outputs (Pro: card power, mux, DAC reset, eFuse state) -> UI task (display_init,
//   ui_init with the boot screen) -> battery_init -> input_init -> power_init -> readahead ->
//   storage -> audio, scan and service tasks.
// The service task (core 0, priority 4, internal stack: it may write the flash) mounts the
// card, creates the session (settings from the card, library, player with the readahead
// streams, resume state, DSP), applies the output mode, and then runs the periodic work:
// card presence, debounced settings saves, player state saves (every 30 s while playing
// and after pause/stop), mode switches, USB card reader mode, rollback confirmation,
// headphone detection by the DAC (Pro) and a telemetry line every minute while playing.
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "app.h"
#include "app_logic.h"
#include "app_priv.h"
#include "audio_out.h"
#include "board.h"
#include "core/base.h"
#include "core/events.h"
#include "esp_app_desc.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "hmi.h"
#include "net.h"
#include "nvs_flash.h"
#include "sdkconfig.h"

static const char *TAG = APP_TAG;

#define SVC_STACK 8192
#define SVC_PRIO 4
#define SVC_CORE 0
#define SVC_TICK_MS 250u
#define SETTINGS_SAVE_DELAY_MS 2000u
#define SETTINGS_RETRY_MS 5000u
#define STATE_SAVE_DELAY_MS 1000u
#define STATE_SAVE_PERIOD_MS 30000u
#define HP_POLL_MS 500u
#define TELEMETRY_MS 60000u
#define UI_EVENT_QUEUE_LEN 32
#define SESSION_GRACE_MS 1000u
#define UI_SYNC_WAIT_MS 5000u
#define SINK_RELEASE_WAIT_MS 2000u
#define SCAN_STOP_WAIT_MS 15000u
#define COVER_STOP_WAIT_MS 5000u

volatile bool g_app_playing;

static EXT_RAM_BSS_ATTR struct {
    const board_config_t *board;
    TaskHandle_t svc;
    QueueHandle_t ui_events;
    uint32_t ui_drops;

    // settings
    settings_t set;            // live: the UI and the web API edit it in place
    settings_t applied;        // what the side effects were last applied for
    settings_t save_copy;      // scratch for settings_save (service task)
    SemaphoreHandle_t set_lock;
    SemaphoreHandle_t save_lock;  // one settings_save() at a time
    volatile bool set_dirty;
    volatile uint32_t set_due_ms;
    volatile app_set_source_t set_src;  // where G.set comes from (app_logic.h)
    settings_t set_base;       // G.set when the file turned out unreadable (merge base)
    uint32_t set_retry_ms;     // next load attempt while set_src is APP_SET_UNREAD
    uint32_t set_retries;

    // session
    SemaphoreHandle_t session_lock;
    player_t *volatile player;
    library_t *volatile library;
    player_t *own_player;      // also while unpublished during the teardown
    library_t *own_library;
    SemaphoreHandle_t state_lock;
    volatile bool state_req;
    volatile uint32_t state_req_ms;
    uint32_t last_state_save_ms;
    player_status_t st;        // scratch (service task)

    // service
    int hp_last;
    uint32_t next_hp_ms, next_telemetry_ms;
    volatile bool shutting_down;
} G;  // ~6 KiB of settings copies and scratch: PSRAM (zeroed at start-up)

uint32_t app_now_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

static bool time_reached(uint32_t now, uint32_t t) { return (int32_t)(now - t) >= 0; }

const char *app_tr(const char *ru, const char *en) { return G.set.lang == LANG_EN ? en : ru; }

const board_config_t *app_board(void) { return G.board; }
settings_t *app_settings(void) { return &G.set; }
player_t *app_player(void) { return G.player; }
library_t *app_library(void) { return G.library; }
bool app_session_active(void) { return G.player != NULL; }

void app_svc_kick(void) {
    if (G.svc && xTaskGetCurrentTaskHandle() != G.svc) xTaskNotifyGive(G.svc);
}

// ------------------------------------------------------------------ core hooks ----

static void *alloc_large(size_t n) {
    void *p = heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return p ? p : heap_caps_malloc(n, MALLOC_CAP_8BIT);
}

static void *alloc_fast(size_t n) {
    void *p = heap_caps_malloc(n, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    return p ? p : heap_caps_malloc(n, MALLOC_CAP_8BIT);
}

static void *realloc_large(void *ptr, size_t n) {
    if (n == 0) {
        heap_caps_free(ptr);
        return NULL;
    }
    void *p = heap_caps_realloc(ptr, n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return p ? p : heap_caps_realloc(ptr, n, MALLOC_CAP_8BIT);
}

static const core_allocator_t k_alloc = {
    .alloc_large = alloc_large,
    .alloc_fast = alloc_fast,
    .realloc_large = realloc_large,
    .free = heap_caps_free,
};

static void log_sink(core_log_level_t level, const char *tag, const char *msg) {
    switch (level) {
    case CORE_LOG_ERROR: ESP_LOGE(tag, "%s", msg); break;
    case CORE_LOG_WARN: ESP_LOGW(tag, "%s", msg); break;
    case CORE_LOG_INFO: ESP_LOGI(tag, "%s", msg); break;
    default: ESP_LOGD(tag, "%s", msg); break;
    }
}

static void *lock_create(void) { return xSemaphoreCreateRecursiveMutex(); }
static void lock_lock(void *m) { xSemaphoreTakeRecursive((SemaphoreHandle_t)m, portMAX_DELAY); }
static void lock_unlock(void *m) { xSemaphoreGiveRecursive((SemaphoreHandle_t)m); }
static void lock_destroy(void *m) { vSemaphoreDelete((SemaphoreHandle_t)m); }

static const core_lock_ops_t k_locks = {
    .create = lock_create,
    .lock = lock_lock,
    .unlock = lock_unlock,
    .destroy = lock_destroy,
};

static void install_core_hooks(void) {
    core_set_allocator(&k_alloc);
    core_set_lock_ops(&k_locks);
    core_set_clock(app_now_ms);
    core_set_log_sink(log_sink, CONFIG_LOG_DEFAULT_LEVEL >= 4 ? CORE_LOG_DEBUG : CORE_LOG_INFO);
}

// ------------------------------------------------------------------ events ----

void app_ui_post(const core_event_t *ev) {
    if (!ev || !G.ui_events) return;
    if (xQueueSend(G.ui_events, ev, 0) != pdTRUE && ev->type != EV_POSITION) {
        if ((G.ui_drops++ % 32) == 0) ESP_LOGW(TAG, "UI event queue full, event %d dropped", (int)ev->type);
    }
}

void app_ui_post_simple(int type, int32_t a, const char *text) {
    core_event_t ev;
    memset(&ev, 0, sizeof ev);
    ev.type = (core_event_type_t)type;
    ev.a = a;
    if (text) core_strlcpy(ev.text, text, sizeof ev.text);
    app_ui_post(&ev);
}

// Core event sink: any task. The UI task handles them; the web API gets the scan progress.
static void event_sink(const core_event_t *ev, void *user) {
    (void)user;
    app_ui_post(ev);
    net_notify_event(ev);
}

// ------------------------------------------------------------------ settings ----

void app_apply_dsp(void) {
    player_t *p = G.player;
    if (!p) return;
    dsp_config_t cfg;
    app_dsp_config(&G.set, mode_sink_hw_volume(), G.set.volume_db, &cfg);
    player_cmd_set_dsp(p, &cfg);
    audio_task_kick();
}

// Apply what changed between `old` and `now` (force: everything). Caller holds set_lock.
static void apply_changes(const settings_t *old, const settings_t *now, bool force) {
    player_t *p = G.player;
    if (p) {
        if (force || memcmp(&old->dsp, &now->dsp, sizeof now->dsp) != 0) app_apply_dsp();
        if (force || old->volume_max_db != now->volume_max_db) player_cmd_set_volume_limit(p, now->volume_max_db);
        if (force || old->gapless != now->gapless) player_cmd_set_gapless(p, now->gapless);
        audio_task_kick();
    }
    if (force || old->wheel_reverse != now->wheel_reverse) input_set_wheel_reverse(now->wheel_reverse);
    // Theme, language and brightness need the UI task; the UI applies its own edits itself.
    bool look = old->lang != now->lang || old->theme != now->theme || old->brightness != now->brightness;
    if (force || (look && !ui_task_is_current())) app_ui_post_simple(APP_EV_APPLY_UI, 0, NULL);
    if (now->mode != old->mode || force) mode_request(now->mode);
    // The eFuse screen sets first_boot_done when the user confirms (on the UI task only).
    if (app_efuse_pending() && !old->first_boot_done && now->first_boot_done && ui_task_is_current()) {
        app_efuse_set_pending(false);
        board_io_efuse_request();  // burned on the service task
    }
}

void app_settings_changed(void) {
    if (!G.set_lock) return;
    xSemaphoreTake(G.set_lock, portMAX_DELAY);
    apply_changes(&G.applied, &G.set, false);
    G.applied = G.set;
    G.set_dirty = true;
    G.set_due_ms = app_now_ms() + SETTINGS_SAVE_DELAY_MS;
    xSemaphoreGive(G.set_lock);
    app_svc_kick();
}

static void apply_all_settings(void) {
    xSemaphoreTake(G.set_lock, portMAX_DELAY);
    apply_changes(&G.applied, &G.set, true);
    G.applied = G.set;
    xSemaphoreGive(G.set_lock);
}

// Write the settings file (service task, or the task that powers off). Never while the file
// on the card exists but was not read yet: it may hold settings RAM does not know.
void app_settings_save_now(void) {
    if (!G.set_dirty || !storage_available()) return;
    if (!app_settings_may_save(G.set_src)) {
        G.set_due_ms = app_now_ms() + SETTINGS_RETRY_MS;  // saved once a load succeeded
        return;
    }
    xSemaphoreTake(G.save_lock, portMAX_DELAY);
    xSemaphoreTake(G.set_lock, portMAX_DELAY);
    G.save_copy = G.set;
    G.set_dirty = false;
    xSemaphoreGive(G.set_lock);
    int rc = settings_save(&G.save_copy, APP_SETTINGS_PATH);
    xSemaphoreGive(G.save_lock);
    if (rc != CORE_OK) {
        ESP_LOGW(TAG, "settings not saved: %s", core_err_name(rc));
        G.set_dirty = true;
        G.set_due_ms = app_now_ms() + SETTINGS_RETRY_MS;
    } else {
        storage_note_write();
    }
}

// Read the settings file and act on app_settings_load_action(): take the file (with the
// edits made while it was unreadable), write RAM to a card without a file, or keep RAM and
// try again later without ever saving over the file. Service task.
static app_set_action_t settings_load_now(void) {
    uint32_t now = app_now_ms();
    settings_t *tmp = heap_caps_malloc(sizeof *tmp, MALLOC_CAP_8BIT);
    int rc = tmp ? settings_load(tmp, APP_SETTINGS_PATH) : CORE_ENOMEM;
    app_set_action_t act = app_settings_load_action(G.set_src, rc);
    if (!tmp && act == APP_SET_TAKE_PARTIAL) act = APP_SET_KEEP_RAM;
    if (tmp && app_efuse_pending()) tmp->first_boot_done = false;  // only the eFuse screen may set it
    uint32_t edits = 0;
    xSemaphoreTake(G.set_lock, portMAX_DELAY);
    switch (act) {
    case APP_SET_TAKE_FILE:
        if (G.set_src == APP_SET_UNREAD) edits = app_settings_merge_edits(tmp, &G.set_base, &G.set);
        G.set = *tmp;
        G.set_dirty = edits > 0;
        G.set_due_ms = now + SETTINGS_SAVE_DELAY_MS;
        break;
    case APP_SET_WRITE_RAM:
        G.set_dirty = true;
        G.set_due_ms = now;
        break;
    case APP_SET_TAKE_PARTIAL:
        G.set = *tmp;
        // fall through
    case APP_SET_KEEP_RAM:
        if (G.set_src != APP_SET_UNREAD) {
            G.set_base = G.set;
            G.set_retries = 0;
        }
        G.set_retry_ms = now + app_settings_retry_delay_ms(G.set_retries);
        if (G.set_retries < 32) G.set_retries++;
        break;
    }
    G.set_src = app_settings_source_after(act);
    xSemaphoreGive(G.set_lock);
    heap_caps_free(tmp);
    switch (act) {
    case APP_SET_TAKE_FILE:
        if (edits) {
            ESP_LOGI(TAG, "settings loaded, %u change(s) made while the file was unreadable kept", (unsigned)edits);
        } else {
            ESP_LOGI(TAG, "settings loaded");
        }
        break;
    case APP_SET_WRITE_RAM:
        ESP_LOGI(TAG, "no settings file (%s): writing the current settings", core_err_name(rc));
        app_settings_save_now();
        break;
    case APP_SET_TAKE_PARTIAL:
    case APP_SET_KEEP_RAM:
        ESP_LOGW(TAG, "settings file unreadable (%s): %s, not saved until it is read, next try in %u s",
                 core_err_name(rc), act == APP_SET_TAKE_PARTIAL ? "using what was read" : "keeping the settings in RAM",
                 (unsigned)((G.set_retry_ms - now) / 1000));
        break;
    }
    return act;
}

// On mount: the card's file, except when this power cycle already had the settings of a
// card and changed them since (card back from the USB reader: the changes are newer).
static void settings_on_mount(void) {
    if (G.set_src == APP_SET_SYNCED && G.set_dirty) {
        app_settings_save_now();
        return;
    }
    settings_load_now();
    apply_all_settings();
}

// Service task: the file was unreadable at the mount; try again (card errors pass, a file
// handle frees up).
static void settings_retry(uint32_t now) {
    if (G.set_src != APP_SET_UNREAD || !storage_available() || !time_reached(now, G.set_retry_ms)) return;
    if (settings_load_now() == APP_SET_TAKE_FILE) apply_all_settings();
}

// ------------------------------------------------------------------ player state ----

void app_request_state_save(void) {
    G.state_req = true;
    G.state_req_ms = app_now_ms();
    app_svc_kick();
}

static void save_state_now(void) {
    // The session lock keeps the player alive (a card teardown may run on the service task).
    if (xSemaphoreTakeRecursive(G.session_lock, pdMS_TO_TICKS(5000)) != pdTRUE) return;
    player_t *p = G.own_player;
    if (!p || !storage_available()) {
        xSemaphoreGiveRecursive(G.session_lock);
        return;
    }
    xSemaphoreTake(G.state_lock, portMAX_DELAY);
    int rc = player_save_state(p);
    xSemaphoreGive(G.state_lock);
    xSemaphoreGiveRecursive(G.session_lock);
    G.last_state_save_ms = app_now_ms();
    if (rc != CORE_OK) ESP_LOGW(TAG, "player state not saved: %s", core_err_name(rc));
    storage_note_write();
}

// ------------------------------------------------------------------ session ----

static void make_dirs(void) {
    static const char *const dirs[] = {APP_STATE_DIR, APP_STATE_DIR "/playlists", APP_STATE_DIR "/eq", APP_DB_DIR,
                                       APP_COVER_DIR};
    for (size_t i = 0; i < CORE_ARRAY_SIZE(dirs); i++) {
        if (mkdir(dirs[i], 0775) != 0 && errno != EEXIST) ESP_LOGW(TAG, "mkdir %s: errno %d", dirs[i], errno);
    }
}

// player_config_t.wake: every player_cmd_* (UI, web API, Bluetooth buttons) wakes the audio
// task, so the idle loop can sleep for player_wait_hint_ms() (1 s) instead of polling.
static void player_wake(void *user) {
    (void)user;
    audio_task_kick();
}

void app_on_storage_attached(void) {
    xSemaphoreTakeRecursive(G.session_lock, portMAX_DELAY);
    make_dirs();
    settings_on_mount();
    cover_resume();  // before the player is published: the UI may ask for its cover at once

    const library_config_t lc = {
        .music_root = APP_MOUNT,
        .db_dir = APP_DB_DIR,
        .ignore_articles = G.set.library_ignore_articles,
        .throttle = scan_throttle,
        .throttle_user = NULL,
    };
    library_t *lib = library_open(&lc);
    if (!lib) ESP_LOGE(TAG, "library_open failed: browsing by folders only");

    const player_config_t pc = {
        .sink = NULL,
        .library = lib,
        .open_stream = readahead_open,
        .open_stream_user = NULL,
        .state_dir = APP_STATE_DIR,
        .scrobble_log = G.set.scrobble_log,
        .volume_default_db = CORE_MIN(G.set.volume_db, G.set.volume_start_max_db),
        .volume_max_db = G.set.volume_max_db,
        .volume_step_db = 1.0f,
        .wake = player_wake,
        .wake_user = NULL,
    };
    player_t *p = player_create(&pc);
    if (!p) {
        ESP_LOGE(TAG, "player_create failed");
        library_close(lib);
        xSemaphoreGiveRecursive(G.session_lock);
        return;
    }
    // The restore runs as a command in the audio loop. A temporary limit around it keeps the
    // restored volume at or below volume_start_max_db; lifting the limit keeps the volume.
    player_cmd_set_volume_limit(p, CORE_MIN(G.set.volume_start_max_db, G.set.volume_max_db));
    bool restored = G.set.resume_on_start && player_restore_state(p, false) == CORE_OK;
    if (!restored) {
        player_cmd_set_shuffle(p, G.set.shuffle);
        player_cmd_set_repeat(p, G.set.repeat);
    }
    player_cmd_set_volume_limit(p, G.set.volume_max_db);
    player_cmd_set_gapless(p, G.set.gapless);
    player_set_chunk_frames(p, CONFIG_PLAYER_AUDIO_CHUNK_FRAMES);

    G.own_library = lib;
    G.own_player = p;
    G.library = lib;
    G.player = p;
    G.last_state_save_ms = app_now_ms();
    app_apply_dsp();
    audio_task_set_player(p);
    audio_sink_t *sink = mode_sink();
    if (sink && !mode_busy()) player_cmd_set_sink(p, sink);
    audio_task_kick();
    xSemaphoreGiveRecursive(G.session_lock);

    ESP_LOGI(TAG, "session up: %u tracks in the library, state %s", lib ? (unsigned)library_track_count(lib) : 0u,
             restored ? "restored" : "new");
    core_event_post_simple(EV_QUEUE_CHANGED, 0, 0);
    if (lib) scan_request(false);
    update_check_card();
}

void app_on_storage_detach(bool card_present) {
    xSemaphoreTakeRecursive(G.session_lock, portMAX_DELAY);
    player_t *p = G.own_player;
    library_t *lib = G.own_library;
    if (!p && !lib) {
        xSemaphoreGiveRecursive(G.session_lock);
        return;
    }
    ESP_LOGI(TAG, "session down (card %s)", card_present ? "still there" : "gone");
    if (card_present && p) {
        save_state_now();
        app_settings_save_now();
    }
    // Unpublish first: the UI, the web API and the Bluetooth buttons stop finding them.
    G.player = NULL;
    G.library = NULL;
    g_app_playing = false;
    // The scan and the cover task read the card on their own: both stop before the unmount.
    bool scan_quiet = scan_cancel_and_wait(SCAN_STOP_WAIT_MS);
    cover_cancel_and_wait(COVER_STOP_WAIT_MS);
    if (p) {
        player_cmd_set_sink(p, NULL);
        audio_task_kick();
        for (uint32_t t = 0; t < SINK_RELEASE_WAIT_MS; t += 20) {
            player_get_status(p, &G.st);
            if (!G.st.sink_name[0]) break;
            vTaskDelay(pdMS_TO_TICKS(20));
        }
        audio_task_set_player(NULL);
    }
    readahead_abort_all();
    // The UI task may be inside a library or player call with the old pointers (list rows
    // read strings from the card): wait until it is back in its loop. The web API and the
    // Bluetooth buttons only hold them for a short call; the grace period covers those.
    if (!ui_task_sync(UI_SYNC_WAIT_MS)) ESP_LOGW(TAG, "UI task busy for %u ms at the session teardown", UI_SYNC_WAIT_MS);
    vTaskDelay(pdMS_TO_TICKS(SESSION_GRACE_MS));
    if (p) player_destroy(p);
    if (lib) {
        // Never closed under a running scan: a scan that did not stop takes the library over
        // and closes it when it returns (storage.c mounts no card until then).
        if (!scan_quiet && scan_adopt_library(lib)) {
            ESP_LOGE(TAG, "the scan still uses the library: the scan task closes it when it stops");
        } else {
            library_close(lib);
        }
    }
    G.own_player = NULL;
    G.own_library = NULL;
    xSemaphoreGiveRecursive(G.session_lock);
    core_event_post_simple(EV_PLAYER_STATE, PLAYER_STOPPED, 0);
    core_event_post_simple(EV_QUEUE_CHANGED, 0, 0);
}

void app_rescan(bool full) {
    if (!G.library) return;
    scan_request(full);
}

// ------------------------------------------------------------------ power ----

static void shutdown_common(void) {
    G.shutting_down = true;
    if (xSemaphoreTakeRecursive(G.session_lock, pdMS_TO_TICKS(5000)) == pdTRUE) {
        player_t *p = G.own_player;
        if (p) {
            player_cmd_pause(p);
            audio_task_kick();
            vTaskDelay(pdMS_TO_TICKS(150));  // the pause fades out and reaches the state
            save_state_now();
        }
        xSemaphoreGiveRecursive(G.session_lock);
    }
    scan_cancel_and_wait(3000);
    cover_cancel_and_wait(2000);
    app_settings_save_now();
    mode_shutdown();
}

void app_power_off(bool low_battery) {
    if (!ui_task_is_current()) {
        app_ui_post_simple(APP_EV_POWER_OFF, low_battery ? 1 : 0, NULL);
        return;
    }
    if (G.shutting_down) return;
    ui_task_park(true);  // the UI loop stops here: a card teardown must not wait for it
    shutdown_common();
    // Deep sleep must stay well below 1 mA: card unmounted and unpowered, DAC in reset (Pro;
    // the expander keeps its outputs while the ESP32 sleeps).
    storage_power_down(2000);
    board_io_prepare_sleep();
    power_off(G.board);
}

void app_reboot(void) {
    if (!ui_task_is_current()) {
        app_ui_post_simple(APP_EV_REBOOT, 0, NULL);
        // The UI task restarts the chip; if it is stuck, do it from here.
        vTaskDelay(pdMS_TO_TICKS(8000));
        esp_restart();
    }
    if (G.shutting_down) return;
    ui_task_park(true);
    shutdown_common();
    esp_restart();
}

// ------------------------------------------------------------------ service task ----

static void telemetry(uint32_t now) {
    if (!time_reached(now, G.next_telemetry_ms)) return;
    G.next_telemetry_ms = now + TELEMETRY_MS;
    if (!g_app_playing) return;
    readahead_stats_t rs;
    readahead_stats(&rs, true);
    player_t *p = G.player;
    uint32_t underruns = 0;
    if (p) {
        player_get_status(p, &G.st);
        underruns = G.st.underruns;
    }
    bt_audio_stats_t bs;
    memset(&bs, 0, sizeof bs);
    if (mode_current() == OUTPUT_MODE_BLUETOOTH && mode_bt_try_lock()) {
        bt_audio_stats(&bs);
        mode_bt_unlock();
    }
    ESP_LOGI(TAG, "heap %u/%u KiB internal (min %u), PSRAM %u KiB; readahead min %u %%, %u errors, %u timeouts; "
                  "underruns player %u, bt %u",
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
             (unsigned)(heap_caps_get_total_size(MALLOC_CAP_INTERNAL) / 1024),
             (unsigned)(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024),
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024), (unsigned)(rs.min_level_permille / 10),
             (unsigned)rs.read_errors, (unsigned)rs.timeouts, (unsigned)underruns, (unsigned)bs.underruns);
    // Unused stack of the app tasks (bytes, lowest since boot): the bench check for the stack
    // sizes in app_priv.h. -1 = no such task.
    static const char *const names[] = {"audio", "ui", "svc", "reader", "input", "scan", "cover"};
    int left[CORE_ARRAY_SIZE(names)];
    for (size_t i = 0; i < CORE_ARRAY_SIZE(names); i++) {
        TaskHandle_t t = xTaskGetHandle(names[i]);
        left[i] = t ? (int)uxTaskGetStackHighWaterMark(t) : -1;
    }
    ESP_LOGI(TAG, "stack free: audio %d, ui %d, svc %d, reader %d, input %d, scan %d, cover %d", left[0], left[1],
             left[2], left[3], left[4], left[5], left[6]);
}

static void headphones_poll(uint32_t now) {
    // Boards whose DAC detects the headphones itself (CS4313x on Pro). Lite has no detect at
    // all (GPIO39 is the expander INT, the PCM5102A has none).
    if (G.board->headphone_detect >= 0 || G.board->audio.dac == BOARD_DAC_PCM5102A) return;
    if (!time_reached(now, G.next_hp_ms)) return;
    G.next_hp_ms = now + HP_POLL_MS;
    int hp = mode_dac_headphones();
    if (hp < 0) return;
    if (G.hp_last >= 0 && hp != G.hp_last) core_event_post_simple(EV_HEADPHONES, hp, 0);
    G.hp_last = hp;
}

static void svc_task(void *arg) {
    (void)arg;
    for (;;) {
        uint32_t now = app_now_ms();
        storage_service(now);
        mode_service();
        board_io_service(now);
        board_io_efuse_service();
        now = app_now_ms();
        settings_retry(now);
        if (G.set_dirty && time_reached(now, G.set_due_ms)) app_settings_save_now();
        if (G.state_req && time_reached(now, G.state_req_ms + STATE_SAVE_DELAY_MS)) {
            G.state_req = false;
            save_state_now();
        } else if (g_app_playing && time_reached(now, G.last_state_save_ms + STATE_SAVE_PERIOD_MS)) {
            save_state_now();
        }
        update_service(now);
        headphones_poll(now);
        telemetry(now);
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(SVC_TICK_MS));
    }
}

// ------------------------------------------------------------------ start ----

static void nvs_init(void) {
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "NVS layout changed (%s): erasing", esp_err_to_name(err));
        err = nvs_flash_erase();
        if (err == ESP_OK) err = nvs_flash_init();
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "NVS: %s (Bluetooth pairing and Wi-Fi calibration are not kept)", esp_err_to_name(err));
    }
}

void platform_app_start(void) {
    install_core_hooks();
    nvs_init();

    G.board = board_get();
    G.hp_last = -1;
    const esp_app_desc_t *desc = esp_app_get_description();
    ESP_LOGI(TAG, "%s %s on %s", desc->project_name, desc->version, G.board->name);
    update_boot_init();  // checks the board tag; an update with the wrong one is rolled back

    settings_defaults(&G.set);
    G.applied = G.set;
    G.set_lock = xSemaphoreCreateMutex();
    G.save_lock = xSemaphoreCreateMutex();
    G.session_lock = xSemaphoreCreateRecursiveMutex();  // save_state_now() runs inside the teardown too
    G.state_lock = xSemaphoreCreateMutex();
    G.ui_events = xQueueCreate(UI_EVENT_QUEUE_LEN, sizeof(core_event_t));
    if (!G.set_lock || !G.save_lock || !G.session_lock || !G.state_lock || !G.ui_events) {
        ESP_LOGE(TAG, "out of memory at start-up");
        return;
    }

    esp_err_t err = hmi_init(G.board);
    if (err != ESP_OK) ESP_LOGE(TAG, "hmi_init: %s", esp_err_to_name(err));
    board_io_init(G.board);
    mode_init(G.board);

    if (!ui_task_start(G.board, app_ui_model(), G.ui_events)) ESP_LOGE(TAG, "no UI");
    core_events_set_sink(event_sink, NULL);  // after the UI queue set exists

    battery_init(G.board);
    QueueHandle_t input = input_init(G.board);
    if (input) {
        ui_task_set_input(input);
    } else {
        ESP_LOGE(TAG, "no input");
    }
    power_init(CONFIG_PLAYER_CPU_MAX_MHZ);
    input_set_wheel_reverse(G.set.wheel_reverse);

    if (board_io_efuse_needed()) {
        app_efuse_set_pending(true);
        G.set.first_boot_done = false;
        G.applied.first_boot_done = false;
        app_ui_post_simple(APP_EV_OPEN_SCREEN, 0, "efuse");
    }

    if (readahead_init() != CORE_OK) ESP_LOGE(TAG, "readahead unavailable: tracks play from plain file streams");
    storage_init(G.board, board_io_sd_4bit_allowed());
    if (!audio_task_start()) ESP_LOGE(TAG, "no audio task");
    if (!scan_init()) ESP_LOGE(TAG, "no scan task");
    if (!cover_init()) ESP_LOGE(TAG, "no cover task");
    mode_request(G.set.mode);

    // The first card mount, the session and the output mode start on the service task.
    BaseType_t ok = xTaskCreatePinnedToCore(svc_task, "svc", SVC_STACK, NULL, SVC_PRIO, &G.svc, SVC_CORE);
    if (ok != pdPASS) ESP_LOGE(TAG, "cannot start the service task");
    ESP_LOGI(TAG, "started: %u KiB internal, %u KiB PSRAM free",
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
}
