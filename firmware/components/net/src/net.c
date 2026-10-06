// SPDX-License-Identifier: Apache-2.0
// Wi-Fi mode lifecycle. net_start() only records the configuration and starts the "net"
// worker task; the worker brings up the Wi-Fi driver, the HTTP server and mDNS, reacts
// to lost connections and settings changes, and on NET_BIT_STOP tears everything down
// (driver, netifs, handlers, server, mDNS) so Bluetooth mode gets its RAM back.
// All esp_wifi calls happen on the worker; event handlers only set event bits.
//
// net_stop() waits for the teardown. Called from the HTTP server task (a handler that
// switched modes synchronously) it cannot wait for the server to stop itself, so it
// only signals the worker and returns CORE_EAGAIN. Long transfers see the stop bit in
// their read/send loops and end, so httpd_stop() does not wait for a minutes-long upload.
//
// Activity: every HTTP request marks the session busy while it runs and stamps its end;
// net_idle_ms() lets the app hold the auto power-off while the web interface is in use
// (station mode has no client count).
#include <string.h>

#include "core/events.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "net_priv.h"

#define NET_WORKER_STACK 4096
#define NET_WORKER_PRIO 5
#define NET_WORKER_CORE 0          // keep core 1 for the audio task
#define NET_STA_TIMEOUT_MS 15000   // first connection attempt, then the access point
#define NET_STA_LOST_GRACE_MS 60000 // a lost connection gets longer (router reboot)
#define NET_RECONFIG_DELAY_MS 1500 // let the HTTP answer leave before the radio restarts
#define NET_STOP_TIMEOUT_MS 20000
#define NET_REBOOT_STACK 4096
#define NET_SCAN_EVENT_STALE_MS 10000
#define NET_SCAN_PENDING_MS 5000

typedef struct {
    // Created once on first use, never deleted (static storage, no heap).
    SemaphoreHandle_t lock;
    StaticSemaphore_t lock_buf;
    SemaphoreHandle_t done;
    StaticSemaphore_t done_buf;
    EventGroupHandle_t bits;
    StaticEventGroup_t bits_buf;
    // Session.
    bool running;
    TaskHandle_t worker;
    net_config_t cfg;
    char music_root[CORE_PATH_MAX];
    char state_dir[CORE_PATH_MAX];
    // Guarded by mux.
    wifi_status_t status;
    bool scan_active;
    uint32_t scan_seen, scan_total, scan_tracks;
    uint32_t scan_last_ms, scan_pending_until_ms;
    bool reboot_pending;
    uint32_t requests_active;
    bool request_seen;
    uint32_t request_end_ms;
} net_state_t;

static net_state_t s;
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static volatile int s_init_state;  // 0 = not yet, 1 = being created, 2 = ready

static uint32_t now_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

static void globals_init(void) {
    if (s_init_state == 2) return;
    // Claim the creation under the spinlock, create outside it (FreeRTOS object creation
    // must not run inside a critical section); a concurrent first caller waits.
    taskENTER_CRITICAL(&s_mux);
    const bool mine = s_init_state == 0;
    if (mine) s_init_state = 1;
    taskEXIT_CRITICAL(&s_mux);
    if (!mine) {
        while (s_init_state != 2) vTaskDelay(1);
        return;
    }
    s.lock = xSemaphoreCreateMutexStatic(&s.lock_buf);
    s.done = xSemaphoreCreateBinaryStatic(&s.done_buf);
    s.bits = xEventGroupCreateStatic(&s.bits_buf);
    s_init_state = 2;
}

// ================================================================ bits ====

uint32_t net_bits_wait(uint32_t bits, bool clear, uint32_t timeout_ms) {
    const TickType_t t = timeout_ms == UINT32_MAX ? portMAX_DELAY : pdMS_TO_TICKS(timeout_ms);
    return (uint32_t)xEventGroupWaitBits(s.bits, (EventBits_t)bits, clear ? pdTRUE : pdFALSE, pdFALSE, t) & bits;
}

void net_bits_set(uint32_t bits) {
    if (s_init_state == 2) xEventGroupSetBits(s.bits, (EventBits_t)bits);
}

void net_bits_clear(uint32_t bits) {
    if (s_init_state == 2) xEventGroupClearBits(s.bits, (EventBits_t)bits);
}

// ============================================================== status ====

void net_status_update(wifi_state_t state, const char *ssid, const char *password, const char *address) {
    char addr[sizeof s.status.address];
    taskENTER_CRITICAL(&s_mux);
    s.status.state = state;
    core_strlcpy(s.status.ssid, ssid ? ssid : "", sizeof s.status.ssid);
    core_strlcpy(s.status.password, password ? password : "", sizeof s.status.password);
    core_strlcpy(s.status.address, address ? address : "", sizeof s.status.address);
    if (state != WIFI_STATE_AP) s.status.clients = 0;
    memcpy(addr, s.status.address, sizeof addr);
    taskEXIT_CRITICAL(&s_mux);
    core_event_post_text(EV_WIFI_STATE, (int32_t)state, addr);
}

void net_status_set_clients(uint32_t clients) {
    char addr[sizeof s.status.address];
    wifi_state_t state;
    taskENTER_CRITICAL(&s_mux);
    const bool changed = s.status.clients != clients;
    s.status.clients = clients;
    state = s.status.state;
    memcpy(addr, s.status.address, sizeof addr);
    taskEXIT_CRITICAL(&s_mux);
    if (changed) core_event_post_text(EV_WIFI_STATE, (int32_t)state, addr);
}

void net_status(wifi_status_t *out) {
    if (!out) return;
    taskENTER_CRITICAL(&s_mux);
    *out = s.status;
    taskEXIT_CRITICAL(&s_mux);
}

// ============================================================ activity ====

void net_activity_begin(void) {
    taskENTER_CRITICAL(&s_mux);
    s.requests_active++;
    s.request_seen = true;
    taskEXIT_CRITICAL(&s_mux);
}

void net_activity_end(void) {
    const uint32_t now = now_ms();
    taskENTER_CRITICAL(&s_mux);
    if (s.requests_active) s.requests_active--;
    s.request_end_ms = now;
    taskEXIT_CRITICAL(&s_mux);
}

uint32_t net_idle_ms(void) {
    const uint32_t now = now_ms();
    uint32_t idle;
    taskENTER_CRITICAL(&s_mux);
    if (!s.running || !s.request_seen) {
        idle = UINT32_MAX;
    } else if (s.requests_active) {
        idle = 0;
    } else {
        idle = now - s.request_end_ms;
    }
    taskEXIT_CRITICAL(&s_mux);
    return idle;
}

bool net_stopping(void) { return s_init_state == 2 && (xEventGroupGetBits(s.bits) & NET_BIT_STOP) != 0; }

// ======================================================== library scans ====

void net_notify_event(const core_event_t *ev) {
    if (!ev) return;
    if (ev->type != EV_SCAN_PROGRESS && ev->type != EV_SCAN_DONE) return;
    const uint32_t now = now_ms();
    taskENTER_CRITICAL(&s_mux);
    if (ev->type == EV_SCAN_PROGRESS) {
        s.scan_active = true;
        s.scan_seen = ev->a > 0 ? (uint32_t)ev->a : 0;
        s.scan_total = ev->b > 0 ? (uint32_t)ev->b : 0;
        s.scan_last_ms = now;
    } else {
        s.scan_active = false;
        s.scan_pending_until_ms = now;
        s.scan_tracks = ev->a > 0 ? (uint32_t)ev->a : 0;
    }
    taskEXIT_CRITICAL(&s_mux);
}

void net_scan_requested(void) {
    const uint32_t now = now_ms();
    taskENTER_CRITICAL(&s_mux);
    s.scan_seen = 0;
    s.scan_total = 0;
    s.scan_active = false;
    s.scan_pending_until_ms = now + NET_SCAN_PENDING_MS;
    taskEXIT_CRITICAL(&s_mux);
}

void net_scan_info(net_scan_info_t *out) {
    memset(out, 0, sizeof *out);
    library_t *lib = s.cfg.library ? s.cfg.library() : NULL;
    const bool lib_scanning = lib && library_is_scanning(lib);
    const uint32_t now = now_ms();
    taskENTER_CRITICAL(&s_mux);
    const bool by_events = s.scan_active && now - s.scan_last_ms < NET_SCAN_EVENT_STALE_MS;
    // Right after a rescan request the scan task may not have started yet: report it as
    // running for a moment so the web page does not announce "done" too early.
    const bool pending = (int32_t)(s.scan_pending_until_ms - now) > 0;
    out->scanning = lib_scanning || by_events || pending;
    out->files_seen = s.scan_seen;
    out->files_total = s.scan_total;
    out->tracks = s.scan_tracks;
    taskEXIT_CRITICAL(&s_mux);
    if (lib) out->tracks = library_track_count(lib);
}

// ============================================================== reboot ====

static void reboot_task(void *arg) {
    vTaskDelay(pdMS_TO_TICKS((uint32_t)(uintptr_t)arg));
    void (*reboot)(void) = s.cfg.reboot;
    ESP_LOGI(NET_TAG, "rebooting (web request)");
    if (reboot) reboot();  // the app saves its state and restarts
    esp_restart();
}

bool net_schedule_reboot(uint32_t delay_ms) {
    taskENTER_CRITICAL(&s_mux);
    const bool already = s.reboot_pending;
    s.reboot_pending = true;
    taskEXIT_CRITICAL(&s_mux);
    if (already) return false;
    if (xTaskCreatePinnedToCore(reboot_task, "net_reboot", NET_REBOOT_STACK, (void *)(uintptr_t)delay_ms, 10, NULL,
                                NET_WORKER_CORE) != pdPASS) {
        ESP_LOGE(NET_TAG, "no memory for the reboot task, restarting now");
        esp_restart();
    }
    return true;
}

// ============================================================== worker ====

const net_config_t *net_cfg(void) { return &s.cfg; }

void net_request_reconfig(void) { net_bits_set(NET_BIT_RECONFIG); }

static void worker(void *arg) {
    (void)arg;
    net_wifi_params_t cur;
    wifi_params_from_settings(&cur);
    net_status_update(WIFI_STATE_STARTING, cur.sta ? cur.ssid : "", "", "");

    int r = wifi_stack_init();
    if (r == CORE_OK) r = http_start();
    if (r != CORE_OK) {
        ESP_LOGE(NET_TAG, "Wi-Fi mode failed to start (%s)", core_err_name(r));
        net_status_update(WIFI_STATE_ERROR, "", "", "");
        net_bits_wait(NET_BIT_STOP, false, UINT32_MAX);
    } else {
        if (wifi_apply(&cur, NET_STA_TIMEOUT_MS) == CORE_OK) net_mdns_start(cur.device_name);
        for (;;) {
            const uint32_t b =
                net_bits_wait(NET_BIT_STOP | NET_BIT_RECONFIG | NET_BIT_STA_DISCONNECTED, false, UINT32_MAX);
            if (b & NET_BIT_STOP) break;
            if (b & NET_BIT_RECONFIG) {
                if (net_bits_wait(NET_BIT_STOP, false, NET_RECONFIG_DELAY_MS)) break;
                net_bits_clear(NET_BIT_RECONFIG);
                net_wifi_params_t next;
                wifi_params_from_settings(&next);
                if (!wifi_params_equal(&cur, &next)) {
                    const bool renamed = strcmp(cur.device_name, next.device_name) != 0;
                    ESP_LOGI(NET_TAG, "Wi-Fi settings changed, restarting the radio");
                    cur = next;
                    wifi_apply(&cur, NET_STA_TIMEOUT_MS);
                    net_mdns_start(cur.device_name);  // no-op when already running
                    if (renamed) net_mdns_set_hostname(cur.device_name);
                }
            }
            if (b & NET_BIT_STA_DISCONNECTED) {
                net_bits_clear(NET_BIT_STA_DISCONNECTED);
                if (wifi_is_sta_connected()) wifi_handle_sta_lost(&cur, NET_STA_LOST_GRACE_MS);
            }
        }
    }

    net_mdns_stop();
    http_stop();
    wifi_stack_deinit();
    net_status_update(WIFI_STATE_OFF, "", "", "");
    ESP_LOGI(NET_TAG, "Wi-Fi mode stopped, free internal RAM %u", (unsigned)esp_get_free_internal_heap_size());

    xSemaphoreTake(s.lock, portMAX_DELAY);
    s.running = false;
    s.worker = NULL;
    xSemaphoreGive(s.lock);
    xSemaphoreGive(s.done);
    vTaskDelete(NULL);
}

// ================================================================ API ====

int net_start(const net_config_t *cfg) {
    if (!cfg || !cfg->settings || !cfg->music_root || !cfg->state_dir) return CORE_EINVAL;
    if (strlen(cfg->music_root) >= sizeof s.music_root || strlen(cfg->state_dir) >= sizeof s.state_dir)
        return CORE_EINVAL;
    globals_init();
    // A handler cannot restart its own server, the worker cannot wait for its own end.
    if (http_in_server_task() || (s.worker && xTaskGetCurrentTaskHandle() == s.worker)) return CORE_EAGAIN;

    xSemaphoreTake(s.lock, portMAX_DELAY);
    if (s.running) {
        const bool stopping = (xEventGroupGetBits(s.bits) & NET_BIT_STOP) != 0;
        xSemaphoreGive(s.lock);
        if (!stopping) return CORE_OK;  // already running
        // An asynchronous stop is still tearing down: wait for it, then start fresh.
        if (xSemaphoreTake(s.done, pdMS_TO_TICKS(NET_STOP_TIMEOUT_MS)) != pdTRUE) return CORE_EAGAIN;
        xSemaphoreTake(s.lock, portMAX_DELAY);
        if (s.running) {
            xSemaphoreGive(s.lock);
            return CORE_EAGAIN;
        }
    }
    xSemaphoreTake(s.done, 0);  // drop the token of a stop nobody waited for
    xEventGroupClearBits(s.bits, 0x00FFFFFF);

    s.cfg = *cfg;
    core_strlcpy(s.music_root, cfg->music_root, sizeof s.music_root);
    core_strlcpy(s.state_dir, cfg->state_dir, sizeof s.state_dir);
    size_t n = strlen(s.music_root);
    while (n > 1 && s.music_root[n - 1] == '/') s.music_root[--n] = 0;
    n = strlen(s.state_dir);
    while (n > 1 && s.state_dir[n - 1] == '/') s.state_dir[--n] = 0;
    s.cfg.music_root = s.music_root;
    s.cfg.state_dir = s.state_dir;
    taskENTER_CRITICAL(&s_mux);
    s.requests_active = 0;
    s.request_seen = false;
    taskEXIT_CRITICAL(&s_mux);

    s.running = true;
    if (xTaskCreatePinnedToCore(worker, "net", NET_WORKER_STACK, NULL, NET_WORKER_PRIO, &s.worker, NET_WORKER_CORE) !=
        pdPASS) {
        s.running = false;
        s.worker = NULL;
        xSemaphoreGive(s.lock);
        ESP_LOGE(NET_TAG, "no memory for the net task");
        return CORE_ENOMEM;
    }
    xSemaphoreGive(s.lock);
    return CORE_OK;
}

int net_stop(void) {
    globals_init();
    xSemaphoreTake(s.lock, portMAX_DELAY);
    if (!s.running) {
        xSemaphoreGive(s.lock);
        return CORE_OK;
    }
    xEventGroupSetBits(s.bits, NET_BIT_STOP);
    const bool async = http_in_server_task() || xTaskGetCurrentTaskHandle() == s.worker;
    xSemaphoreGive(s.lock);
    if (async) {
        ESP_LOGW(NET_TAG, "net_stop from the HTTP server task: teardown continues in the background");
        return CORE_EAGAIN;
    }
    if (xSemaphoreTake(s.done, pdMS_TO_TICKS(NET_STOP_TIMEOUT_MS)) != pdTRUE) {
        ESP_LOGE(NET_TAG, "Wi-Fi teardown did not finish in %d ms", NET_STOP_TIMEOUT_MS);
        return CORE_EAGAIN;
    }
    // The token of this stop is consumed; a later net_start() must not wait for it.
    return CORE_OK;
}
