// SPDX-License-Identifier: Apache-2.0
// HTTP server of the Wi-Fi mode: the embedded web UI (index.html, app.js, style.css) and
// the REST API of docs/WEB_API.md.
//
// Two URI handlers are registered: "/api/*" (any method) goes to one dispatcher with its
// own route table, so unknown paths and wrong methods get JSON errors; "/*" (GET) serves
// the static files and falls back to index.html for every other path (single-page app).
// The static files are embedded gzip-compressed (web component) and go out with
// "Content-Encoding: gzip". Every /api/ answer carries "Cache-Control: no-store".
// Each API request gets a heap context (net_req_t) so the 8 KB server stack stays free.
//
// Request bodies: every read goes through net_body_read(). If a handler answers early
// (bad path, card full) the rest of the body is drained up to NET_DRAIN_MAX so the
// browser still sees the answer; bigger leftovers close the connection instead.
#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "net_priv.h"
#include "web_assets.h"

#define HTTP_STACK 8192
#define HTTP_PRIO 5
#define HTTP_CORE 0
#define HTTP_MAX_SOCKETS 7          // LWIP_MAX_SOCKETS (10) minus the 3 the server keeps for itself
#define HTTP_RECV_TIMEOUT_S 10
#define HTTP_SEND_TIMEOUT_S 10
#define NET_RECV_RETRIES 3          // timeouts tolerated in a row while reading a body (30 s)
#define NET_SEND_RETRIES 3
#define NET_DRAIN_MAX (4u * 1024u * 1024u)
#define NET_INTERNAL_RESERVE (48 * 1024)  // keep this much internal RAM for Wi-Fi and lwIP
#define NET_FILE_CHUNK (16 * 1024)

static httpd_handle_t s_server;
static TaskHandle_t s_server_task;
static char s_etag[24];  // "\"<16 hex digits of the ELF SHA-256>\"": changes with every build

// =============================================================== routes ====

typedef esp_err_t (*api_fn_t)(net_req_t *r);
typedef struct {
    const char *path;
    int method;
    api_fn_t fn;
} route_t;

static const route_t k_routes[] = {
    {"/api/status", HTTP_GET, api_status_get},
    {"/api/player", HTTP_POST, api_player_post},
    {"/api/settings", HTTP_GET, api_settings_get},
    {"/api/settings", HTTP_PUT, api_settings_put},
    {"/api/files", HTTP_GET, api_files_get},
    {"/api/files", HTTP_DELETE, api_files_delete},
    {"/api/upload", HTTP_POST, api_upload_post},
    {"/api/mkdir", HTTP_POST, api_mkdir_post},
    {"/api/rename", HTTP_POST, api_rename_post},
    {"/api/download", HTTP_GET, api_download_get},
    {"/api/library/rescan", HTTP_POST, api_rescan_post},
    {"/api/eq", HTTP_GET, api_eq_get},
    {"/api/eq", HTTP_PUT, api_eq_put},
    {"/api/eq/preset", HTTP_GET, api_eq_preset_get},
    {"/api/eq/preset", HTTP_PUT, api_eq_preset_put},
    {"/api/eq/preset", HTTP_DELETE, api_eq_preset_delete},
    {"/api/scrobbles", HTTP_GET, api_scrobbles_get},
    {"/api/scrobbles", HTTP_DELETE, api_scrobbles_delete},
    {"/api/system", HTTP_GET, api_system_get},
    {"/api/ota", HTTP_POST, api_ota_post},
    {"/api/reboot", HTTP_POST, api_reboot_post},
    {"/api/time", HTTP_POST, api_time_post},
};

static const char *method_name(int m) {
    switch (m) {
    case HTTP_GET: return "GET";
    case HTTP_POST: return "POST";
    case HTTP_PUT: return "PUT";
    case HTTP_DELETE: return "DELETE";
    default: return "?";
    }
}

// Path part of the URI ("/api/files?path=x" -> "/api/files"), without one trailing '/'.
static size_t uri_path_len(const char *uri) {
    size_t n = strcspn(uri, "?#");
    if (n > 1 && uri[n - 1] == '/') n--;
    return n;
}

static bool path_is(const char *uri, size_t n, const char *path) { return strlen(path) == n && memcmp(uri, path, n) == 0; }

// ============================================================ responses ====

const char *net_http_status(int code) {
    switch (code) {
    case 200: return "200 OK";
    case 204: return "204 No Content";
    case 304: return "304 Not Modified";
    case 400: return "400 Bad Request";
    case 403: return "403 Forbidden";
    case 404: return "404 Not Found";
    case 405: return "405 Method Not Allowed";
    case 408: return "408 Request Timeout";
    case 409: return "409 Conflict";
    case 411: return "411 Length Required";
    case 413: return "413 Content Too Large";
    case 414: return "414 URI Too Long";
    case 503: return "503 Service Unavailable";
    case 507: return "507 Insufficient Storage";
    default: return "500 Internal Server Error";
    }
}

static size_t body_left(const net_req_t *r) {
    return r->req->content_len > r->body_read ? r->req->content_len - r->body_read : 0;
}

// Before any response: a body too big to drain means this answer closes the connection.
static void prepare_response(net_req_t *r) {
    if (!r->close_after && body_left(r) > NET_DRAIN_MAX) {
        r->close_after = true;
        httpd_resp_set_hdr(r->req, "Connection", "close");
    }
}

esp_err_t net_send_error(net_req_t *r, int code, const char *msg) {
    if (r->json_open && r->jw.flushed) return ESP_FAIL;  // a streamed answer is already on its way
    r->json_open = false;
    prepare_response(r);
    jw_t w;
    jw_init(&w, r->jbuf, sizeof r->jbuf, NULL, NULL);
    jw_obj_begin(&w);
    jw_kv_str(&w, "error", msg ? msg : "error");
    jw_obj_end(&w);
    if (jw_finish(&w) != CORE_OK) {
        jw_init(&w, r->jbuf, sizeof r->jbuf, NULL, NULL);
        jw_obj_begin(&w);
        jw_kv_str(&w, "error", "error");
        jw_obj_end(&w);
        jw_finish(&w);
    }
    httpd_resp_set_status(r->req, net_http_status(code));
    httpd_resp_set_type(r->req, "application/json; charset=utf-8");
    ESP_LOGD(NET_TAG, "%s %s -> %d %s", method_name(r->req->method), r->req->uri, code, msg ? msg : "");
    return httpd_resp_send(r->req, r->jbuf, (ssize_t)jw_len(&w));
}

esp_err_t net_send_err_code(net_req_t *r, int err, const char *what) {
    char msg[96];
    const char *w = what && *what ? what : "item";
    int code = 500;
    switch (err) {
    case CORE_ENOTFOUND:
        code = 404;
        snprintf(msg, sizeof msg, "%s not found", w);
        break;
    case CORE_EINVAL:
        code = 400;
        snprintf(msg, sizeof msg, "invalid %s", w);
        break;
    case CORE_ECORRUPT:
        code = 400;
        snprintf(msg, sizeof msg, "%s is malformed", w);
        break;
    case NET_ETOOLONG:
        code = 400;
        snprintf(msg, sizeof msg, "%s is too long", w);
        break;
    case NET_EEXIST:
        code = 409;
        snprintf(msg, sizeof msg, "%s already exists", w);
        break;
    case NET_ENOTEMPTY:
        code = 409;
        snprintf(msg, sizeof msg, "folder is not empty");
        break;
    case NET_EISDIR:
        code = 409;
        snprintf(msg, sizeof msg, "%s is a folder", w);
        break;
    case NET_ENOTDIR:
        code = 409;
        snprintf(msg, sizeof msg, "%s is not a folder", w);
        break;
    case NET_ENOSPC:
        code = 507;
        snprintf(msg, sizeof msg, "the card is full");
        break;
    case NET_ETOODEEP:
        code = 400;
        snprintf(msg, sizeof msg, "folders are nested too deep");
        break;
    case NET_ECLIENT:
        code = 400;
        snprintf(msg, sizeof msg, "the upload was interrupted");
        break;
    case CORE_ENOMEM:
        code = 503;
        snprintf(msg, sizeof msg, "not enough memory, try again");
        break;
    default:
        snprintf(msg, sizeof msg, "%s: %s", w, err == CORE_EIO ? "card read/write error" : core_err_name(err));
        break;
    }
    return net_send_error(r, code, msg);
}

esp_err_t net_send_ok(net_req_t *r) {
    jw_t *w = net_json_begin(r, 200);
    jw_obj_begin(w);
    jw_kv_bool(w, "ok", true);
    jw_obj_end(w);
    return net_json_end(r);
}

static int json_flush(void *user, const char *data, size_t len) {
    net_req_t *r = user;
    return httpd_resp_send_chunk(r->req, data, (ssize_t)len) == ESP_OK ? 0 : CORE_EIO;
}

jw_t *net_json_begin(net_req_t *r, int code) {
    prepare_response(r);
    httpd_resp_set_status(r->req, net_http_status(code));
    httpd_resp_set_type(r->req, "application/json; charset=utf-8");
    jw_init(&r->jw, r->jbuf, sizeof r->jbuf, json_flush, r);
    r->json_open = true;
    return &r->jw;
}

esp_err_t net_json_end(net_req_t *r) {
    jw_t *w = &r->jw;
    r->json_open = false;
    if (!w->err && w->flushed == 0 && w->depth == 0 && !w->after_key) {
        return httpd_resp_send(r->req, w->buf, (ssize_t)w->len);  // small: one piece with Content-Length
    }
    const int e = jw_finish(w);
    if (w->flushed) {
        if (e != CORE_OK) return ESP_FAIL;  // cannot repair a half-sent answer: drop the connection
        return httpd_resp_send_chunk(r->req, NULL, 0);
    }
    ESP_LOGE(NET_TAG, "JSON response invalid (%d)", e);
    return net_send_error(r, 500, "internal error");
}

// ================================================================ bodies ====

int net_body_read(net_req_t *r, char *buf, size_t len) {
    const size_t left = body_left(r);
    if (len > left) len = left;
    if (len == 0) return 0;
    for (int tries = 0;; tries++) {
        if (net_stopping()) return -1;  // Wi-Fi mode ends: the upload fails like a lost client
        const int n = httpd_req_recv(r->req, buf, len);
        if (n > 0) {
            r->body_read += (size_t)n;
            return n;
        }
        if (n == HTTPD_SOCK_ERR_TIMEOUT && tries < NET_RECV_RETRIES) continue;
        return n < 0 ? n : -1;
    }
}

bool net_body_has_length(net_req_t *r) { return httpd_req_get_hdr_value_len(r->req, "Content-Length") > 0; }

char *net_body_read_all(net_req_t *r, size_t max, size_t *len, esp_err_t *res) {
    *len = 0;
    const size_t total = r->req->content_len;
    if (total > max) {
        *res = net_send_error(r, 413, "request body is too large");
        return NULL;
    }
    char *buf = core_malloc(total + 1);
    if (!buf) {
        *res = net_send_error(r, 503, "not enough memory, try again");
        return NULL;
    }
    size_t got = 0;
    while (got < total) {
        const int n = net_body_read(r, buf + got, total - got);
        if (n <= 0) {
            core_free(buf);
            *res = ESP_FAIL;  // the client is gone or stalled: close the connection
            return NULL;
        }
        got += (size_t)n;
    }
    buf[got] = 0;
    *len = got;
    return buf;
}

// ============================================================= helpers ====

bool net_query_path(net_req_t *r, const char *key, bool second, esp_err_t *res) {
    char msg[64];
    int e = net_query_get(r->query, key, r->arg, sizeof r->arg);
    if (e != CORE_OK) {
        if (e == CORE_ENOTFOUND) snprintf(msg, sizeof msg, "missing parameter \"%s\"", key);
        else if (e == NET_ETOOLONG) snprintf(msg, sizeof msg, "parameter \"%s\" is too long", key);
        else snprintf(msg, sizeof msg, "parameter \"%s\" is not valid UTF-8 / URL encoding", key);
        *res = net_send_error(r, 400, msg);
        return false;
    }
    char *abs = second ? r->abs2 : r->abs;
    char *api = second ? r->api2 : r->api;
    e = net_path_resolve(r->cfg->music_root, r->arg, abs, CORE_PATH_MAX, api, CORE_PATH_MAX);
    if (e != CORE_OK) {
        *res = net_send_error(r, 400, e == NET_ETOOLONG ? "path is too long" : "invalid path");
        return false;
    }
    return true;
}

void *net_alloc_io_buffer(size_t want, size_t min, size_t *got) {
    // Internal DMA-capable RAM lets the SD and flash drivers write straight from the buffer.
    for (size_t sz = want; sz >= min && sz > 0; sz /= 2) {
        if (heap_caps_get_free_size(MALLOC_CAP_INTERNAL) < sz + NET_INTERNAL_RESERVE) continue;
        void *p = heap_caps_malloc(sz, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA | MALLOC_CAP_8BIT);
        if (p) {
            *got = sz;
            return p;
        }
    }
    void *p = heap_caps_malloc(want, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (p) {
        *got = want;
        return p;
    }
    p = heap_caps_malloc(min, MALLOC_CAP_8BIT);
    *got = p ? min : 0;
    return p;
}

static bool send_all(httpd_req_t *req, const char *data, size_t len) {
    int timeouts = 0;
    while (len) {
        if (net_stopping()) return false;  // Wi-Fi mode ends: do not hold up the teardown
        const int n = httpd_send(req, data, len);
        if (n > 0) {
            data += n;
            len -= (size_t)n;
            timeouts = 0;
            continue;
        }
        if (n == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts <= NET_SEND_RETRIES) continue;
        return false;
    }
    return true;
}

esp_err_t net_send_file(net_req_t *r, const char *abs, const char *mime, const char *disposition) {
    bool is_dir = false;
    uint64_t size = 0;
    int e = net_fs_stat(abs, &is_dir, &size);
    if (e != CORE_OK) return net_send_err_code(r, e, "file");
    if (is_dir) return net_send_err_code(r, NET_EISDIR, "path");
    FILE *f = fopen(abs, "rb");
    if (!f) return net_send_err_code(r, net_errno_to_err(errno), "file");
    size_t cap = 0;
    char *buf = net_alloc_io_buffer(NET_FILE_CHUNK, 2048, &cap);
    if (!buf) {
        fclose(f);
        return net_send_err_code(r, CORE_ENOMEM, "file");
    }
    setvbuf(f, NULL, _IONBF, 0);
    // Raw response with Content-Length (httpd_resp_send_chunk has none): browsers then
    // show real download progress. The body is exactly size bytes or the connection closes.
    const int hl = snprintf(buf, cap,
                            "HTTP/1.1 200 OK\r\nContent-Type: %s\r\nContent-Length: %" PRIu64
                            "\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\n%s%s%s\r\n",
                            mime ? mime : "application/octet-stream", size, disposition ? "Content-Disposition: " : "",
                            disposition ? disposition : "", disposition ? "\r\n" : "");
    esp_err_t res = ESP_OK;
    if (hl <= 0 || (size_t)hl >= cap || !send_all(r->req, buf, (size_t)hl)) {
        res = ESP_FAIL;
    } else {
        uint64_t left = size;
        while (left > 0) {
            const size_t want = left < cap ? (size_t)left : cap;
            const size_t n = fread(buf, 1, want, f);
            if (n == 0 || !send_all(r->req, buf, n)) {
                ESP_LOGW(NET_TAG, "download of %s stopped at %" PRIu64 " of %" PRIu64, abs, size - left, size);
                res = ESP_FAIL;  // declared length cannot be met: close the connection
                break;
            }
            left -= n;
        }
    }
    heap_caps_free(buf);
    fclose(f);
    return res;
}

// ============================================================ dispatch ====

static void drain_body(net_req_t *r, esp_err_t *res) {
    const size_t left = body_left(r);
    if (*res != ESP_OK || left == 0) return;
    if (r->close_after || left > NET_DRAIN_MAX) {
        *res = ESP_FAIL;
        return;
    }
    char *tmp = core_malloc(4096);
    if (!tmp) {
        *res = ESP_FAIL;
        return;
    }
    while (body_left(r) > 0) {
        if (net_body_read(r, tmp, 4096) <= 0) {
            *res = ESP_FAIL;
            break;
        }
    }
    core_free(tmp);
}

// Minimal JSON error for the rare case the request context cannot be allocated.
static esp_err_t send_static_error(httpd_req_t *req, const char *status, const char *json) {
    httpd_resp_set_status(req, status);
    httpd_resp_set_type(req, "application/json; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_sendstr(req, json);
}

static esp_err_t api_dispatch_req(httpd_req_t *req) {
    const size_t n = uri_path_len(req->uri);
    const route_t *route = NULL;
    char allow[40] = "";
    for (size_t i = 0; i < CORE_ARRAY_SIZE(k_routes); i++) {
        if (!path_is(req->uri, n, k_routes[i].path)) continue;
        if (k_routes[i].method == req->method) {
            route = &k_routes[i];
            break;
        }
        if (allow[0]) core_strlcat(allow, ", ", sizeof allow);
        core_strlcat(allow, method_name(k_routes[i].method), sizeof allow);
    }

    // A page from another web site must not drive the API: DNS rebinding (a foreign name
    // resolving to the player) is caught by the Host check, plain cross-site requests
    // (CSRF: delete files, flash firmware) by the Origin check.
    char host[128] = "";
    const esp_err_t he = httpd_req_get_hdr_value_str(req, "Host", host, sizeof host);
    if ((he != ESP_OK && he != ESP_ERR_NOT_FOUND) || !net_host_allowed(host)) {
        ESP_LOGW(NET_TAG, "refused API request for host \"%s\"", host);
        httpd_resp_set_hdr(req, "Connection", "close");
        send_static_error(req, "403 Forbidden",
                          "{\"error\":\"unknown host name: open the player by its IP address or name.local\"}");
        return ESP_FAIL;
    }
    if (route && req->method != HTTP_GET) {
        char origin[128] = "";
        const esp_err_t oe = httpd_req_get_hdr_value_str(req, "Origin", origin, sizeof origin);
        // A truncated Origin (a long foreign domain) must not pass as "no Origin".
        const bool refused = oe == ESP_OK ? !net_origin_allowed(origin, host) : oe != ESP_ERR_NOT_FOUND;
        if (refused) {
            ESP_LOGW(NET_TAG, "refused cross-site %s %s from %s", method_name(req->method), route->path, origin);
            httpd_resp_set_hdr(req, "Connection", "close");
            send_static_error(req, "403 Forbidden", "{\"error\":\"cross-site request refused\"}");
            return ESP_FAIL;
        }
    }

    net_req_t *r = core_calloc(1, sizeof *r);
    if (!r) {
        httpd_resp_set_hdr(req, "Connection", "close");
        send_static_error(req, "503 Service Unavailable", "{\"error\":\"not enough memory, try again\"}");
        return ESP_FAIL;
    }
    r->req = req;
    r->cfg = net_cfg();
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");

    esp_err_t res;
    const esp_err_t qe = httpd_req_get_url_query_str(req, r->query, sizeof r->query);
    if (qe != ESP_OK && qe != ESP_ERR_NOT_FOUND) {
        r->query[0] = 0;
        res = net_send_error(r, 414, "query string is too long");
    } else if (!route && allow[0]) {
        httpd_resp_set_hdr(req, "Allow", allow);
        res = net_send_error(r, 405, "method not allowed");
    } else if (!route) {
        res = net_send_error(r, 404, "no such API endpoint");
    } else {
        if (qe != ESP_OK) r->query[0] = 0;
        res = route->fn(r);
    }
    drain_body(r, &res);
    core_free(r);
    return res;
}

// Every request counts as use of the web interface (auto power-off, net_idle_ms).
static esp_err_t api_dispatch(httpd_req_t *req) {
    s_server_task = xTaskGetCurrentTaskHandle();
    net_activity_begin();
    const esp_err_t res = api_dispatch_req(req);
    net_activity_end();
    return res;
}

// ======================================================== static files ====

static esp_err_t static_get_req(httpd_req_t *req) {
    const size_t n = uri_path_len(req->uri);
    if (path_is(req->uri, n, "/favicon.ico")) {
        // index.html declares an empty icon; old bookmarks and some browsers still ask.
        httpd_resp_set_status(req, "404 Not Found");
        httpd_resp_set_hdr(req, "Cache-Control", "max-age=86400");
        return httpd_resp_send(req, NULL, 0);
    }
    if (path_is(req->uri, n, "/api")) {
        // "/api" without the slash is not the page either.
        send_static_error(req, "404 Not Found", "{\"error\":\"no such API endpoint\"}");
        return ESP_OK;
    }
    web_asset_t a;
    if (!web_asset_get(req->uri, n, &a)) web_asset_index(&a);  // the single-page app; its router reads location.hash

    // "no-cache" + ETag: the browser revalidates every time (cheap 304) and picks up a new
    // web UI right after an OTA update.
    httpd_resp_set_hdr(req, "Cache-Control", "no-cache");
    httpd_resp_set_hdr(req, "ETag", s_etag);
    httpd_resp_set_hdr(req, "X-Content-Type-Options", "nosniff");
    char inm[sizeof s_etag + 8];
    if (httpd_req_get_hdr_value_str(req, "If-None-Match", inm, sizeof inm) == ESP_OK && strstr(inm, s_etag)) {
        httpd_resp_set_status(req, "304 Not Modified");
        return httpd_resp_send(req, NULL, 0);
    }
    if (strcmp(a.path, "/index.html") == 0) httpd_resp_set_hdr(req, "X-Frame-Options", "DENY");
    // Every browser accepts gzip; the page is never sent uncompressed when the build made .gz files.
    if (a.gzip) httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
    httpd_resp_set_type(req, a.mime);
    return httpd_resp_send(req, (const char *)a.data, (ssize_t)a.size);
}

static esp_err_t static_get(httpd_req_t *req) {
    s_server_task = xTaskGetCurrentTaskHandle();
    net_activity_begin();
    const esp_err_t res = static_get_req(req);
    net_activity_end();
    return res;
}

// Methods other than GET on non-API paths.
static esp_err_t on_http_error(httpd_req_t *req, httpd_err_code_t err) {
    if (err == HTTPD_405_METHOD_NOT_ALLOWED) {
        httpd_resp_set_hdr(req, "Allow", "GET");
        send_static_error(req, "405 Method Not Allowed", "{\"error\":\"method not allowed\"}");
    } else {
        send_static_error(req, "404 Not Found", "{\"error\":\"not found\"}");
    }
    return ESP_OK;
}

// ============================================================= lifetime ====

int http_start(void) {
    if (s_server) return CORE_OK;
    char sha[17] = "";
    esp_app_get_elf_sha256(sha, sizeof sha);
    snprintf(s_etag, sizeof s_etag, "\"%s\"", sha[0] ? sha : "0");

    httpd_config_t c = HTTPD_DEFAULT_CONFIG();
    c.stack_size = HTTP_STACK;
    c.task_priority = HTTP_PRIO;
    c.core_id = HTTP_CORE;
    c.max_open_sockets = HTTP_MAX_SOCKETS;
    c.max_uri_handlers = 4;
    c.lru_purge_enable = true;
    c.recv_wait_timeout = HTTP_RECV_TIMEOUT_S;
    c.send_wait_timeout = HTTP_SEND_TIMEOUT_S;
    c.uri_match_fn = httpd_uri_match_wildcard;
    esp_err_t e = httpd_start(&s_server, &c);
    if (e != ESP_OK) {
        ESP_LOGE(NET_TAG, "HTTP server failed: %s", esp_err_to_name(e));
        s_server = NULL;
        return e == ESP_ERR_NO_MEM || e == ESP_ERR_HTTPD_ALLOC_MEM ? CORE_ENOMEM : CORE_EIO;
    }
    const httpd_uri_t api = {.uri = "/api/*", .method = HTTP_ANY, .handler = api_dispatch};
    const httpd_uri_t files = {.uri = "/*", .method = HTTP_GET, .handler = static_get};
    e = httpd_register_uri_handler(s_server, &api);  // first: handlers match in order
    if (e == ESP_OK) e = httpd_register_uri_handler(s_server, &files);
    if (e == ESP_OK) e = httpd_register_err_handler(s_server, HTTPD_405_METHOD_NOT_ALLOWED, on_http_error);
    if (e == ESP_OK) e = httpd_register_err_handler(s_server, HTTPD_404_NOT_FOUND, on_http_error);
    if (e != ESP_OK) {
        ESP_LOGE(NET_TAG, "HTTP handlers: %s", esp_err_to_name(e));
        http_stop();
        return CORE_EIO;
    }
    ESP_LOGI(NET_TAG, "HTTP server on port %u", (unsigned)c.server_port);
    return CORE_OK;
}

void http_stop(void) {
    if (!s_server) return;
    httpd_stop(s_server);
    s_server = NULL;
    s_server_task = NULL;
}

bool http_in_server_task(void) { return s_server_task && xTaskGetCurrentTaskHandle() == s_server_task; }
