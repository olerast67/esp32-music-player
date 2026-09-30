// SPDX-License-Identifier: Apache-2.0
// File manager of the web API: GET|DELETE /api/files, POST /api/upload, POST /api/mkdir,
// POST /api/rename, GET /api/download. Every path is relative to the music root and
// sandboxed by net_path_resolve(). The card root, the state folder itself and the
// library index (<state_dir>/db) cannot be deleted, renamed or overwritten from here;
// the track that is playing cannot be deleted or replaced either.
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "net_priv.h"

#define LIST_MAX 5000
#define RMTREE_DEPTH 32
#define UPLOAD_BUF 16384
#define UPLOAD_BUF_MIN 4096
#define UPLOAD_FREE_MARGIN (256u * 1024u)  // FAT needs a few clusters for directory entries

static bool card_ready(net_req_t *r, esp_err_t *res) {
    if (!r->cfg->storage) return true;
    storage_status_t st;
    memset(&st, 0, sizeof st);
    r->cfg->storage(&st);
    if (st.mounted) return true;
    *res = net_send_error(r, 503, "no card inserted");
    return false;
}

static bool same_path(const char *a, const char *b) { return net_path_within(a, b) && net_path_within(b, a); }

// Paths the file manager must not change.
static bool is_protected(const net_req_t *r, const char *abs) {
    char db[CORE_PATH_MAX];
    snprintf(db, sizeof db, "%s/%s", r->cfg->state_dir, NET_DB_SUBDIR);
    return same_path(abs, r->cfg->music_root) || same_path(abs, r->cfg->state_dir) || net_path_within(abs, db);
}

static bool check_protected(net_req_t *r, const char *abs, esp_err_t *res) {
    if (!is_protected(r, abs)) return false;
    *res = net_send_error(r, 403, "this folder belongs to the player and cannot be changed here");
    return true;
}

// Resolve ?key= where a missing parameter means the card root.
static bool path_or_root(net_req_t *r, const char *key, esp_err_t *res) {
    char tmp[4];
    if (net_query_get(r->query, key, tmp, sizeof tmp) == CORE_ENOTFOUND) {
        net_path_resolve(r->cfg->music_root, "/", r->abs, sizeof r->abs, r->api, sizeof r->api);
        return true;
    }
    return net_query_path(r, key, false, res);
}

// ============================================================== listing ====

esp_err_t api_files_get(net_req_t *r) {
    esp_err_t res = ESP_OK;
    if (!card_ready(r, &res) || !path_or_root(r, "path", &res)) return res;
    net_dirlist_t l;
    const int e = net_fs_list(r->abs, LIST_MAX, true, &l);
    if (e != CORE_OK) {
        net_dirlist_free(&l);
        return net_send_err_code(r, e, "folder");
    }
    net_dirlist_sort(&l);
    jw_t *w = net_json_begin(r, 200);
    jw_obj_begin(w);
    jw_kv_str(w, "path", r->api);
    jw_key(w, "entries");
    jw_arr_begin(w);
    for (uint32_t i = 0; i < l.count; i++) {
        jw_obj_begin(w);
        jw_kv_str(w, "name", net_dirlist_name(&l, i));
        jw_kv_str(w, "type", l.items[i].is_dir ? "dir" : "file");
        if (!l.items[i].is_dir) jw_kv_uint(w, "size", l.items[i].size);
        jw_obj_end(w);
    }
    jw_arr_end(w);
    if (l.truncated) jw_kv_bool(w, "truncated", true);
    jw_obj_end(w);
    net_dirlist_free(&l);
    return net_json_end(r);
}

// =============================================================== delete ====

esp_err_t api_files_delete(net_req_t *r) {
    esp_err_t res = ESP_OK;
    if (!card_ready(r, &res) || !net_query_path(r, "path", false, &res)) return res;
    if (check_protected(r, r->abs, &res)) return res;
    bool is_dir = false;
    int e = net_fs_stat(r->abs, &is_dir, NULL);
    if (e != CORE_OK) return net_send_err_code(r, e, "path");
    if (api_path_busy(r, r->abs, &res)) return res;
    if (!is_dir) {
        e = net_fs_remove_file(r->abs);
    } else if (net_query_flag(r->query, "recursive")) {
        const int64_t t0 = esp_timer_get_time();
        e = net_fs_rmtree(r->abs, RMTREE_DEPTH);
        ESP_LOGI(NET_TAG, "deleted folder %s in %u ms (%s)", r->api, (unsigned)((esp_timer_get_time() - t0) / 1000),
                 core_err_name(e));
    } else {
        // FAT reports a non-empty folder as "access denied": look first for a clear answer.
        net_dirlist_t l;
        e = net_fs_list(r->abs, 1, false, &l);
        const bool empty = e == CORE_OK && l.count == 0;
        net_dirlist_free(&l);
        if (e == CORE_OK && !empty) return net_send_err_code(r, NET_ENOTEMPTY, "folder");
        if (e == CORE_OK) e = net_fs_rmdir(r->abs);
    }
    if (e != CORE_OK) return net_send_err_code(r, e, is_dir ? "folder" : "file");
    return net_send_ok(r);
}

// =============================================================== upload ====

static int upload_read(void *user, char *buf, size_t len) { return net_body_read(user, buf, len); }

esp_err_t api_upload_post(net_req_t *r) {
    esp_err_t res = ESP_OK;
    if (!card_ready(r, &res) || !net_query_path(r, "path", false, &res)) return res;
    if (!net_api_path_creatable(r->api)) return net_send_error(r, 400, "invalid file name");
    if (check_protected(r, r->abs, &res)) return res;
    if (!net_body_has_length(r)) return net_send_error(r, 411, "Content-Length is required");
    const uint64_t total = r->req->content_len;
    if (r->cfg->storage) {
        storage_status_t st;
        memset(&st, 0, sizeof st);
        r->cfg->storage(&st);
        if (st.total_bytes > 0 && total + UPLOAD_FREE_MARGIN > st.free_bytes)
            return net_send_err_code(r, NET_ENOSPC, "file");
    }
    bool is_dir = false;
    if (net_fs_stat(r->abs, &is_dir, NULL) == CORE_OK) {
        if (is_dir) return net_send_err_code(r, NET_EISDIR, "target");
        if (api_path_busy(r, r->abs, &res)) return res;
    }
    char parent[CORE_PATH_MAX];
    core_path_dirname(r->abs, parent, sizeof parent);
    int e = net_fs_mkdirs(parent, strlen(r->cfg->music_root));
    if (e != CORE_OK) return net_send_err_code(r, e, "parent path");

    size_t cap = 0;
    char *buf = net_alloc_io_buffer(UPLOAD_BUF, UPLOAD_BUF_MIN, &cap);
    if (!buf) return net_send_err_code(r, CORE_ENOMEM, "upload");
    const int64_t t0 = esp_timer_get_time();
    uint64_t written = 0;
    e = net_fs_receive(r->abs, total, upload_read, r, buf, cap, &written);
    heap_caps_free(buf);
    const uint32_t ms = (uint32_t)((esp_timer_get_time() - t0) / 1000);
    if (e != CORE_OK) {
        ESP_LOGW(NET_TAG, "upload %s failed after %u ms: %s", r->api, (unsigned)ms, core_err_name(e));
        res = net_send_err_code(r, e, "file");
        return e == NET_ECLIENT ? ESP_FAIL : res;  // a vanished client: just close
    }
    ESP_LOGI(NET_TAG, "uploaded %s: %" PRIu64 " bytes in %u ms (%u KB/s)", r->api, written, (unsigned)ms,
             (unsigned)(ms ? written / ms : 0));
    jw_t *w = net_json_begin(r, 200);
    jw_obj_begin(w);
    jw_kv_bool(w, "ok", true);
    jw_kv_uint(w, "size", written);
    jw_kv_str(w, "path", r->api);
    jw_obj_end(w);
    return net_json_end(r);
}

// ================================================================ mkdir ====

esp_err_t api_mkdir_post(net_req_t *r) {
    esp_err_t res = ESP_OK;
    if (!card_ready(r, &res) || !net_query_path(r, "path", false, &res)) return res;
    if (!net_api_path_creatable(r->api)) return net_send_error(r, 400, "invalid folder name");
    if (check_protected(r, r->abs, &res)) return res;
    bool is_dir = false;
    if (net_fs_stat(r->abs, &is_dir, NULL) == CORE_OK) {
        if (is_dir) return net_send_ok(r);  // already there
        return net_send_err_code(r, NET_EEXIST, "a file with this name");
    }
    const int e = net_fs_mkdirs(r->abs, strlen(r->cfg->music_root));
    if (e != CORE_OK) return net_send_err_code(r, e, "folder");
    return net_send_ok(r);
}

// =============================================================== rename ====

esp_err_t api_rename_post(net_req_t *r) {
    esp_err_t res = ESP_OK;
    if (!card_ready(r, &res) || !net_query_path(r, "from", false, &res) || !net_query_path(r, "to", true, &res))
        return res;
    if (!net_api_path_creatable(r->api2)) return net_send_error(r, 400, "invalid new name");
    if (check_protected(r, r->abs, &res) || check_protected(r, r->abs2, &res)) return res;
    bool from_dir = false;
    int e = net_fs_stat(r->abs, &from_dir, NULL);
    if (e != CORE_OK) return net_send_err_code(r, e, "source");
    const bool case_only = same_path(r->abs, r->abs2);
    if (case_only && strcmp(r->abs, r->abs2) == 0) return net_send_ok(r);  // nothing to do
    if (from_dir && !case_only && net_path_within(r->abs2, r->abs))
        return net_send_error(r, 400, "a folder cannot be moved into itself");
    if (!case_only && net_fs_stat(r->abs2, NULL, NULL) == CORE_OK) return net_send_err_code(r, NET_EEXIST, "target");
    char parent[CORE_PATH_MAX];
    core_path_dirname(r->abs2, parent, sizeof parent);
    bool parent_dir = false;
    if (net_fs_stat(parent, &parent_dir, NULL) != CORE_OK && !same_path(parent, r->cfg->music_root))
        return net_send_error(r, 404, "target folder not found");
    if (!parent_dir && !same_path(parent, r->cfg->music_root))
        return net_send_err_code(r, NET_ENOTDIR, "target folder");
    if (api_path_busy(r, r->abs, &res)) return res;
    e = net_fs_rename(r->abs, r->abs2);
    if (e != CORE_OK) return net_send_err_code(r, e, "target");
    return net_send_ok(r);
}

// ============================================================= download ====

esp_err_t api_download_get(net_req_t *r) {
    esp_err_t res = ESP_OK;
    if (!card_ready(r, &res) || !net_query_path(r, "path", false, &res)) return res;
    if (strcmp(r->api, "/") == 0) return net_send_err_code(r, NET_EISDIR, "path");
    const char *name = core_path_basename(r->abs);
    if (net_content_disposition(name, true, r->hdr, sizeof r->hdr) != CORE_OK)
        net_content_disposition("download", true, r->hdr, sizeof r->hdr);
    return net_send_file(r, r->abs, net_mime_type(r->abs), r->hdr);
}
