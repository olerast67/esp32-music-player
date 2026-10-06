// SPDX-License-Identifier: Apache-2.0
// Library scan task (core 0, priority 1): incremental scan after every mount, full or
// incremental rescans on request. Progress goes to the UI and the web API as
// EV_SCAN_PROGRESS (at most 4 per second) and EV_SCAN_DONE.
//
// Pacing: between files, and every ~5 ms of CPU work (the sorts that finish a scan), the
// library calls scan_throttle(). It sleeps while music plays and the readahead ring of the
// current track is below half full, so indexing never takes card bandwidth the decoder needs,
// and otherwise sleeps one tick when its last sleep is APP_SCAN_YIELD_MS ago: the task runs
// above IDLE0, which must get the CPU now and then for the task watchdog.
//
// Lifetime: the task holds s_scan.run_lock for the whole scan, and takes the library
// pointer only under it (and records it in s_scan.holding). app_on_storage_detach()
// unpublishes the library, cancels and then takes the lock. When the scan does not stop in
// time, the teardown hands the library over (scan_adopt_library) and the scan task closes it
// when library_scan() returns; until then storage.c mounts no card (scan_close_pending), so
// the late close never touches the files of a new mount. The library is never closed under
// a running scan.
#include <string.h>

#include "app_logic.h"
#include "app_priv.h"
#include "core/events.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

static const char *TAG = "scan";

#define SCAN_STACK 8192
#define SCAN_PRIO 1
#define SCAN_CORE 0
#define SCAN_PROGRESS_MS 250u

#define REQ_INCREMENTAL (1u << 0)
#define REQ_FULL (1u << 1)

static struct {
    TaskHandle_t task;
    SemaphoreHandle_t run_lock;
    portMUX_TYPE mux;               // holding and orphan
    library_t *holding;             // the library the running scan works on
    library_t *orphan;              // handed over by a teardown that timed out: closed by the scan task
    volatile bool running;
    volatile bool cancel;
    uint32_t last_progress_ms;
    app_scan_pace_t pace;
} s_scan = {.mux = portMUX_INITIALIZER_UNLOCKED};

void scan_throttle(void *user) {
    (void)user;
    uint32_t waited = 0;
    for (;;) {
        uint32_t ms = app_scan_pace_step(&s_scan.pace, g_app_playing, readahead_level_permille(), s_scan.cancel,
                                         waited, app_now_ms());
        if (!ms) return;
        TickType_t ticks = pdMS_TO_TICKS(ms);
        vTaskDelay(ticks ? ticks : 1);
        s_scan.pace.last_sleep_ms = app_now_ms();
        waited += ms;
    }
}

static bool progress_cb(const lib_scan_progress_t *p, void *user) {
    (void)user;
    uint32_t now = app_now_ms();
    if (now - s_scan.last_progress_ms >= SCAN_PROGRESS_MS) {
        s_scan.last_progress_ms = now;
        core_event_post_simple(EV_SCAN_PROGRESS, (int32_t)p->files_seen, (int32_t)p->files_total);
    }
    return !s_scan.cancel;
}

static void scan_task(void *arg) {
    (void)arg;
    for (;;) {
        uint32_t bits = 0;
        xTaskNotifyWait(0, UINT32_MAX, &bits, portMAX_DELAY);
        if (!(bits & (REQ_INCREMENTAL | REQ_FULL))) continue;
        xSemaphoreTake(s_scan.run_lock, portMAX_DELAY);
        taskENTER_CRITICAL(&s_scan.mux);
        library_t *lib = app_library();
        s_scan.holding = lib;
        taskEXIT_CRITICAL(&s_scan.mux);
        if (!lib) {
            xSemaphoreGive(s_scan.run_lock);
            continue;
        }
        bool full = (bits & REQ_FULL) != 0;
        s_scan.cancel = false;
        s_scan.running = true;
        s_scan.last_progress_ms = 0;
        s_scan.pace.last_sleep_ms = app_now_ms();
        uint32_t t0 = app_now_ms();
        ESP_LOGI(TAG, "%s scan started", full ? "full" : "incremental");
        core_event_post_simple(EV_SCAN_PROGRESS, 0, 0);
        int rc = library_scan(lib, full, progress_cb, NULL);
        uint32_t tracks = library_track_count(lib);
        taskENTER_CRITICAL(&s_scan.mux);
        library_t *orphan = s_scan.orphan;
        s_scan.holding = NULL;
        taskEXIT_CRITICAL(&s_scan.mux);
        s_scan.running = false;
        bool cancelled = s_scan.cancel;
        if (orphan) {
            library_close(orphan);  // the session is gone: nobody else has the pointer
            taskENTER_CRITICAL(&s_scan.mux);
            s_scan.orphan = NULL;  // only now may storage.c mount a card again
            taskEXIT_CRITICAL(&s_scan.mux);
            ESP_LOGW(TAG, "library of the old session closed after its scan stopped (%u s)",
                     (unsigned)((app_now_ms() - t0) / 1000));
        }
        xSemaphoreGive(s_scan.run_lock);
        if (orphan) continue;
        ESP_LOGI(TAG, "scan %s: %s, %u tracks, %u s", cancelled ? "cancelled" : "done", core_err_name(rc),
                 (unsigned)tracks, (unsigned)((app_now_ms() - t0) / 1000));
        core_event_post_simple(EV_SCAN_DONE, (int32_t)tracks, 0);
    }
}

bool scan_init(void) {
    s_scan.run_lock = xSemaphoreCreateMutex();
    if (!s_scan.run_lock) return false;
    // File I/O only (no flash writes): the stack may live in PSRAM.
    BaseType_t ok = xTaskCreatePinnedToCoreWithCaps(scan_task, "scan", SCAN_STACK, NULL, SCAN_PRIO, &s_scan.task,
                                                    SCAN_CORE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (ok != pdPASS) {
        ok = xTaskCreatePinnedToCore(scan_task, "scan", SCAN_STACK, NULL, SCAN_PRIO, &s_scan.task, SCAN_CORE);
    }
    if (ok != pdPASS) {
        ESP_LOGE(TAG, "cannot start the scan task");
        s_scan.task = NULL;
        return false;
    }
    return true;
}

void scan_request(bool full) {
    if (!s_scan.task) return;
    if (full && s_scan.running) s_scan.cancel = true;  // restart as a full scan
    xTaskNotify(s_scan.task, full ? REQ_FULL : REQ_INCREMENTAL, eSetBits);
}

bool scan_cancel_and_wait(uint32_t timeout_ms) {
    if (!s_scan.run_lock) return true;
    s_scan.cancel = true;
    if (xSemaphoreTake(s_scan.run_lock, pdMS_TO_TICKS(timeout_ms)) == pdTRUE) {
        xSemaphoreGive(s_scan.run_lock);
        return true;
    }
    ESP_LOGE(TAG, "scan did not stop in %u ms", (unsigned)timeout_ms);
    return false;
}

bool scan_adopt_library(library_t *lib) {
    if (!lib) return false;
    bool adopted = false;
    taskENTER_CRITICAL(&s_scan.mux);
    if (s_scan.holding == lib) {
        s_scan.orphan = lib;
        adopted = true;
    }
    taskEXIT_CRITICAL(&s_scan.mux);
    return adopted;
}

bool scan_close_pending(void) {
    taskENTER_CRITICAL(&s_scan.mux);
    bool pending = s_scan.orphan != NULL;
    taskEXIT_CRITICAL(&s_scan.mux);
    return pending;
}

bool scan_running(void) { return s_scan.running; }
