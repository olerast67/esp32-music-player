// SPDX-License-Identifier: Apache-2.0
// Internal interfaces of the net component (ESP-IDF side): lifecycle state (net.c),
// Wi-Fi (wifi.c), mDNS (mdns_svc.c), the HTTP server and its request helpers
// (http_server.c) and the REST handlers (api_*.c).
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_http_server.h"
#include "net.h"
#include "net_fs.h"
#include "net_json.h"
#include "net_util.h"

#ifdef __cplusplus
extern "C" {
#endif

#define NET_TAG "net"

// Paths inside state_dir.
#define NET_EQ_SUBDIR "eq"
#define NET_DB_SUBDIR "db"           // library index: never written through the file manager
#define NET_SCROBBLE_FILE ".scrobbler.log"

// ============================================================ lifecycle ====
// Configuration of the running session (valid between net_start and the end of the
// teardown; handlers only run inside that window).
const net_config_t *net_cfg(void);
// Settings that affect Wi-Fi or mDNS changed through the API: re-apply them shortly
// after the current response has gone out.
void net_request_reconfig(void);
// Reboot (cfg->reboot or esp_restart) from a helper task after delay_ms, so the HTTP
// response is delivered first. Returns false if a reboot is already pending.
bool net_schedule_reboot(uint32_t delay_ms);
// Library scan progress as seen through net_notify_event() and library_is_scanning().
typedef struct {
    bool scanning;
    uint32_t files_seen;
    uint32_t files_total;
    uint32_t tracks;
} net_scan_info_t;
void net_scan_info(net_scan_info_t *out);
void net_scan_requested(void);  // a rescan was just started through the API

// HTTP requests in progress (the auto power-off waits while the web interface is used).
void net_activity_begin(void);
void net_activity_end(void);
// The stop bit is set: long transfers end so the server can stop (net_stop).
bool net_stopping(void);

// Status shared between the worker, event handlers and API readers.
void net_status_update(wifi_state_t state, const char *ssid, const char *password, const char *address);
void net_status_set_clients(uint32_t clients);

// ================================================================ Wi-Fi ====
typedef struct {
    bool sta;                  // join ssid; false = own access point
    char ssid[33];
    char pass[65];
    char device_name[32];
} net_wifi_params_t;

// Read the Wi-Fi part of the settings (thread-safe copy); generates and stores the AP
// password when needed (see wifi.c).
void wifi_params_from_settings(net_wifi_params_t *p);
int wifi_stack_init(void);      // netif, event loop, driver (no radio yet)
void wifi_stack_deinit(void);   // stop radio, driver deinit, destroy netifs, unregister handlers
// Bring the radio up with the given parameters. Station mode tries for timeout_ms and
// falls back to the access point. Returns CORE_OK when some mode is up. stop_bits:
// event bits that abort a waiting connection attempt (net_stop).
int wifi_apply(const net_wifi_params_t *p, uint32_t timeout_ms);
// Station mode lost its connection: retry for grace_ms, then fall back to the access point.
void wifi_handle_sta_lost(const net_wifi_params_t *p, uint32_t grace_ms);
bool wifi_is_sta_connected(void);
bool wifi_params_equal(const net_wifi_params_t *a, const net_wifi_params_t *b);

// Event bits of the worker's event group (net.c owns the group).
#define NET_BIT_STOP (1u << 0)
#define NET_BIT_RECONFIG (1u << 1)
#define NET_BIT_STA_START (1u << 2)
#define NET_BIT_STA_GOT_IP (1u << 3)
#define NET_BIT_STA_DISCONNECTED (1u << 4)
uint32_t net_bits_wait(uint32_t bits, bool clear, uint32_t timeout_ms);
void net_bits_set(uint32_t bits);
void net_bits_clear(uint32_t bits);

// ================================================================= mDNS ====
int net_mdns_start(const char *hostname);
void net_mdns_set_hostname(const char *hostname);
void net_mdns_stop(void);

// ================================================================= HTTP ====
int http_start(void);
void http_stop(void);
bool http_in_server_task(void);

// One request. Allocated per request (heap, PSRAM on the device) so handlers keep the
// 8 KB server stack free.
#define NET_QUERY_MAX (CONFIG_HTTPD_MAX_URI_LEN + 1)
#define NET_JSON_BUF 1536
#define NET_HDR_MAX (CORE_PATH_MAX * 3 + 96)

typedef struct {
    httpd_req_t *req;
    const net_config_t *cfg;
    char query[NET_QUERY_MAX];     // raw query string, "" when absent
    char abs[CORE_PATH_MAX];       // file-system paths
    char abs2[CORE_PATH_MAX];
    char api[CORE_PATH_MAX];       // normalized API paths
    char api2[CORE_PATH_MAX];
    char arg[CORE_PATH_MAX];       // decoded query value
    char hdr[NET_HDR_MAX];         // header values that must live until the response is sent
    size_t body_read;              // request body bytes consumed so far
    bool close_after;              // response carries "Connection: close"
    bool json_open;
    jw_t jw;
    char jbuf[NET_JSON_BUF];
} net_req_t;

// Status line for an HTTP code ("404 Not Found"); unknown codes map to 500.
const char *net_http_status(int code);
// {"error": msg} with the given status.
esp_err_t net_send_error(net_req_t *r, int code, const char *msg);
// Map a CORE_* / NET_* error to a status and message ("what" names the object).
esp_err_t net_send_err_code(net_req_t *r, int err, const char *what);
esp_err_t net_send_ok(net_req_t *r);
// Streaming JSON response: begin, write through r->jw, end. Small documents go out with
// Content-Length, bigger ones in chunks.
jw_t *net_json_begin(net_req_t *r, int code);
esp_err_t net_json_end(net_req_t *r);

// Request body helpers. Every read goes through net_body_read so the dispatcher knows
// how much of the body is left to drain after an early error.
int net_body_read(net_req_t *r, char *buf, size_t len);  // >0 bytes, <=0 client gone
bool net_body_has_length(net_req_t *r);                  // Content-Length header present
// Whole body (<= max) into a NUL-terminated heap buffer. On failure the error response
// is already sent and NULL returned (*res receives the handler result).
char *net_body_read_all(net_req_t *r, size_t max, size_t *len, esp_err_t *res);

// Query value -> sandboxed path (r->abs / r->api or r->abs2 / r->api2 when second).
// Sends the error response itself and returns false on failure.
bool net_query_path(net_req_t *r, const char *key, bool second, esp_err_t *res);
// Stream a file with Content-Length (raw send). disposition may be NULL.
esp_err_t net_send_file(net_req_t *r, const char *abs, const char *mime, const char *disposition);

// ================================================================ API ====
esp_err_t api_status_get(net_req_t *r);
esp_err_t api_player_post(net_req_t *r);
esp_err_t api_rescan_post(net_req_t *r);
esp_err_t api_system_get(net_req_t *r);
esp_err_t api_reboot_post(net_req_t *r);
esp_err_t api_time_post(net_req_t *r);
esp_err_t api_settings_get(net_req_t *r);
esp_err_t api_settings_put(net_req_t *r);
esp_err_t api_files_get(net_req_t *r);
esp_err_t api_files_delete(net_req_t *r);
esp_err_t api_upload_post(net_req_t *r);
esp_err_t api_mkdir_post(net_req_t *r);
esp_err_t api_rename_post(net_req_t *r);
esp_err_t api_download_get(net_req_t *r);
esp_err_t api_eq_get(net_req_t *r);
esp_err_t api_eq_put(net_req_t *r);
esp_err_t api_eq_preset_get(net_req_t *r);
esp_err_t api_eq_preset_put(net_req_t *r);
esp_err_t api_eq_preset_delete(net_req_t *r);
esp_err_t api_scrobbles_get(net_req_t *r);
esp_err_t api_scrobbles_delete(net_req_t *r);
esp_err_t api_ota_post(net_req_t *r);

// Shared by the file and EQ handlers: true (and a 409 response) when path is, or holds,
// the track the player is reading right now.
bool api_path_busy(net_req_t *r, const char *abs, esp_err_t *res);
// Staging buffer for uploads/OTA/downloads: internal DMA-capable RAM when available
// (faster SD and flash writes), PSRAM otherwise. Free with heap_caps_free/free.
void *net_alloc_io_buffer(size_t want, size_t min, size_t *got);

#ifdef __cplusplus
}
#endif
