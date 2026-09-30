// SPDX-License-Identifier: Apache-2.0
// Library scan task (core 0, priority 1): incremental scan after every mount, full or
// incremental rescans on request. Progress goes to the UI and the web API as
// EV_SCAN_PROGRESS (at most 4 per second) and EV_SCAN_DONE.
//
// Pacing: between files the library calls scan_throttle(), which sleeps while music plays
// and the readahead ring of the current track is below half full, so indexing never takes
// card bandwidth the decoder needs.
//
// Lifetime: the task holds s_scan.run_lock for the whole scan, and takes the library
// pointer only under it. app_on_storage_detach() unpublishes the library, cancels and then
// takes the lock, so the library is never closed under a running scan.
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
#define SCAN_THROTTLE_SLICE_MS 50u
#define SCAN_THROTTLE_MAX_MS 30000u  // a stalled card never blocks the scan for ever

#define REQ_INCREMENTAL (1u << 0)
#define REQ_FULL (1u << 1)

static struct {
    TaskHandle_t task;
    SemaphoreHandle_t run_lock;
    volatile bool running;
    volatile bool cancel;
    uint32_t last_progress_ms;
} s_scan;

void scan_throttle(void *user) {
    (void)user;
    uint32_t waited = 0;
    while (!s_scan.cancel && waited < SCAN_THROTTLE_MAX_MS &&
           app_scan_should_wait(g_app_playing, readahead_level_permille())) {
        vTaskDelay(pdMS_TO_TICKS(SCAN_THROTTLE_SLICE_MS));
        waited += SCAN_THROTTLE_SLICE_MS;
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
        library_t *lib = app_library();
        if (!lib) {
            xSemaphoreGive(s_scan.run_lock);
            continue;
        }
        bool full = (bits & REQ_FULL) != 0;
        s_scan.cancel = false;
        s_scan.running = true;
        s_scan.last_progress_ms = 0;
        uint32_t t0 = app_now_ms();
        ESP_LOGI(TAG, "%s scan started", full ? "full" : "incremental");
        core_event_post_simple(EV_SCAN_PROGRESS, 0, 0);
        int rc = library_scan(lib, full, progress_cb, NULL);
        uint32_t tracks = library_track_count(lib);
        s_scan.running = false;
        bool cancelled = s_scan.cancel;
        xSemaphoreGive(s_scan.run_lock);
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

void scan_cancel_and_wait(uint32_t timeout_ms) {
    if (!s_scan.run_lock) return;
    s_scan.cancel = true;
    if (xSemaphoreTake(s_scan.run_lock, pdMS_TO_TICKS(timeout_ms)) == pdTRUE) {
        xSemaphoreGive(s_scan.run_lock);
    } else {
        ESP_LOGE(TAG, "scan did not stop in %u ms", (unsigned)timeout_ms);
    }
}

bool scan_running(void) { return s_scan.running; }
