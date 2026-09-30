// SPDX-License-Identifier: Apache-2.0
// Equalizer presets (<state_dir>/eq/<name>.txt, AutoEQ ParametricEQ.txt format) and the
// scrobble log (<state_dir>/.scrobbler.log, Rockbox format):
//   GET|PUT /api/eq, GET|PUT|DELETE /api/eq/preset?name=, GET|DELETE /api/scrobbles.
//
// The selected preset ("active") and the on/off switch (dsp.eq_enabled) are independent:
// turning the EQ off keeps the selection, so GET /api/eq reports "active" also when
// "enabled" is false.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_log.h"
#include "net_priv.h"
#include "net_settings.h"

#define EQ_LIST_MAX 1000
#define EQ_BODY_MAX 1024
#define EQ_NAME_RULES "invalid preset name: up to 47 bytes, no / \\ : * ? \" < > |"

static bool ends_with_txt(const char *s) { return core_str_ends_with_ci(s, ".txt"); }

static void eq_dir(const net_req_t *r, char *out, size_t size) {
    snprintf(out, size, "%s/%s", r->cfg->state_dir, NET_EQ_SUBDIR);
}

// Is the preset `name` the AutoEQ file linked in the settings?
static bool is_active(const settings_t *st, const char *name) {
    if (!st || !st->eq_preset_file[0]) return false;
    char act[DSP_PRESET_NAME_MAX + 8];
    net_eq_active_name(st, act, sizeof act);
    return strcmp(act, name) == 0;
}

// ?name= -> r->arg (validated) and r->abs = <state_dir>/eq/<name>.txt
static bool preset_path(net_req_t *r, esp_err_t *res) {
    const int e = net_query_get(r->query, "name", r->arg, sizeof r->arg);
    if (e != CORE_OK) {
        *res = net_send_error(r, 400, e == CORE_ENOTFOUND ? "missing parameter \"name\"" : "invalid preset name");
        return false;
    }
    if (!net_preset_name_valid(r->arg, DSP_PRESET_NAME_MAX - 1)) {
        *res = net_send_error(r, 400, EQ_NAME_RULES);
        return false;
    }
    char dir[CORE_PATH_MAX];
    eq_dir(r, dir, sizeof dir);
    if ((size_t)snprintf(r->abs, sizeof r->abs, "%s/%s.txt", dir, r->arg) >= sizeof r->abs) {
        *res = net_send_error(r, 400, "preset name is too long");
        return false;
    }
    return true;
}

esp_err_t api_eq_get(net_req_t *r) {
    char dir[CORE_PATH_MAX];
    eq_dir(r, dir, sizeof dir);
    net_dirlist_t l;
    const int e = net_fs_list(dir, EQ_LIST_MAX, false, &l);
    if (e != CORE_OK && e != CORE_ENOTFOUND) {
        net_dirlist_free(&l);
        return net_send_err_code(r, e, "EQ folder");
    }
    net_dirlist_sort(&l);
    settings_t *st = r->cfg->settings ? r->cfg->settings() : NULL;
    char act[DSP_PRESET_NAME_MAX + 8];
    net_eq_active_name(st, act, sizeof act);

    jw_t *w = net_json_begin(r, 200);
    jw_obj_begin(w);
    jw_key(w, "presets");
    jw_arr_begin(w);
    for (uint32_t i = 0; i < l.count; i++) {
        const char *name = net_dirlist_name(&l, i);
        const size_t n = strlen(name);
        if (l.items[i].is_dir || name[0] == '.' || n <= 4 || !ends_with_txt(name)) continue;
        jw_strn(w, name, n - 4);
    }
    jw_arr_end(w);
    jw_kv_str(w, "active", act);
    jw_kv_str(w, "source", st ? net_eq_source(st) : "");
    jw_kv_bool(w, "enabled", st && st->dsp.eq_enabled);
    jw_key(w, "builtin");
    jw_arr_begin(w);
    for (uint32_t i = 0; i < eq_builtin_count(); i++) {
        const eq_preset_t *p = eq_builtin_get(i);
        if (p) jw_str(w, p->name);
    }
    jw_arr_end(w);
    jw_obj_end(w);
    net_dirlist_free(&l);
    return net_json_end(r);
}

typedef struct {
    bool has_active, has_enabled, has_source, bad;
    bool enabled;
    char active[DSP_PRESET_NAME_MAX + 4];
    net_eq_from_t from;
} eq_put_args_t;

static int eq_put_member(const nj_member_t *m, void *user) {
    eq_put_args_t *a = user;
    if (strcmp(m->key, "active") == 0) {
        a->has_active = true;
        if (m->type != NJ_STRING || m->str_len >= sizeof a->active) a->bad = true;
        else memcpy(a->active, m->str, m->str_len + 1);
    } else if (strcmp(m->key, "enabled") == 0) {
        a->has_enabled = true;
        if (!nj_get_bool(m, &a->enabled)) a->bad = true;
    } else if (strcmp(m->key, "source") == 0) {
        a->has_source = true;
        if (m->type == NJ_STRING && strcmp(m->str, "file") == 0) a->from = NET_EQ_FROM_FILE;
        else if (m->type == NJ_STRING && strcmp(m->str, "builtin") == 0) a->from = NET_EQ_FROM_BUILTIN;
        else a->bad = true;
    }
    return 0;
}

// PUT /api/eq {"active": "<name>" | "", "enabled": bool, "source": "file" | "builtin"}:
// a name selects that preset (the AutoEQ file, else the built-in one) and turns the EQ on
// unless "enabled": false is given; "" turns the EQ off and keeps the selection;
// {"enabled": bool} alone switches the current selection on or off.
esp_err_t api_eq_put(net_req_t *r) {
    settings_t *st = r->cfg->settings ? r->cfg->settings() : NULL;
    if (!st) return net_send_error(r, 503, "settings are not available");
    esp_err_t res = ESP_OK;
    size_t len = 0;
    char *body = net_body_read_all(r, EQ_BODY_MAX, &len, &res);
    if (!body) return res;
    eq_put_args_t *a = core_calloc(1, sizeof *a);
    if (!a) {
        core_free(body);
        return net_send_err_code(r, CORE_ENOMEM, "equalizer");
    }
    const int pe = nj_parse_flat(body, len, eq_put_member, a);
    core_free(body);
    const char *bad = NULL;
    if (pe != CORE_OK || a->bad || (!a->has_active && !a->has_enabled)) {
        bad = "expected {\"active\": \"<preset name>\" | \"\", \"enabled\": true | false}";
    } else if (a->has_active && !a->active[0] && a->has_enabled && a->enabled) {
        bad = "\"active\": \"\" turns the equalizer off; send {\"enabled\": true} to turn it on";
    } else if (a->has_source && (!a->has_active || !a->active[0])) {
        bad = "\"source\" needs a preset name in \"active\"";
    }
    if (bad) {
        core_free(a);
        return net_send_error(r, 400, bad);
    }
    settings_t *copy = core_malloc(sizeof *copy);
    if (!copy) {
        core_free(a);
        return net_send_err_code(r, CORE_ENOMEM, "equalizer");
    }
    *copy = *st;
    bool enabled = a->has_enabled ? a->enabled : st->dsp.eq_enabled;
    if (a->has_active && a->active[0]) {
        char dir[CORE_PATH_MAX];
        eq_dir(r, dir, sizeof dir);
        const int e = net_eq_select(copy, dir, a->active, a->from);
        if (e != CORE_OK) {
            core_free(copy);
            core_free(a);
            if (e == CORE_ENOTFOUND) return net_send_error(r, 404, "preset not found");
            if (e == CORE_EINVAL) return net_send_error(r, 400, EQ_NAME_RULES);
            if (e == CORE_ECORRUPT) return net_send_error(r, 400, "the preset file holds no filters");
            return net_send_err_code(r, e, "preset");
        }
        if (!a->has_enabled) enabled = true;
    } else if (a->has_active) {
        enabled = false;
    }
    copy->dsp.eq_enabled = enabled;
    *st = *copy;  // commit in one step, like PUT /api/settings
    core_free(copy);
    core_free(a);

    char act[DSP_PRESET_NAME_MAX + 8];
    net_eq_active_name(st, act, sizeof act);
    jw_t *w = net_json_begin(r, 200);
    jw_obj_begin(w);
    jw_kv_bool(w, "ok", true);
    jw_kv_str(w, "active", act);
    jw_kv_str(w, "source", net_eq_source(st));
    jw_kv_bool(w, "enabled", st->dsp.eq_enabled);
    jw_obj_end(w);
    res = net_json_end(r);
    ESP_LOGI(NET_TAG, "equalizer: %s \"%s\"", st->dsp.eq_enabled ? "on" : "off", act);
    if (r->cfg->settings_changed) r->cfg->settings_changed();
    return res;
}

esp_err_t api_eq_preset_get(net_req_t *r) {
    esp_err_t res = ESP_OK;
    if (!preset_path(r, &res)) return res;
    bool is_dir = false;
    if (net_fs_stat(r->abs, &is_dir, NULL) != CORE_OK || is_dir) return net_send_error(r, 404, "preset not found");
    return net_send_file(r, r->abs, "text/plain; charset=utf-8", NULL);
}

esp_err_t api_eq_preset_put(net_req_t *r) {
    esp_err_t res = ESP_OK;
    if (!preset_path(r, &res)) return res;
    size_t len = 0;
    char *text = net_body_read_all(r, NET_EQ_FILE_MAX, &len, &res);
    if (!text) return res;
    if (memchr(text, 0, len) || !net_utf8_valid(text, len)) {
        core_free(text);
        return net_send_error(r, 400, "the preset must be UTF-8 text");
    }
    eq_preset_t p;
    if (eq_preset_parse_autoeq(text, &p) != CORE_OK || p.band_count == 0) {
        core_free(text);
        return net_send_error(r, 400, "no filters found: expected AutoEQ ParametricEQ.txt text");
    }
    char dir[CORE_PATH_MAX];
    eq_dir(r, dir, sizeof dir);
    int e = net_fs_mkdirs(dir, strlen(r->cfg->music_root));
    if (e == CORE_OK) e = net_fs_write_atomic(r->abs, text, len);
    core_free(text);
    if (e != CORE_OK) return net_send_err_code(r, e, "preset");

    // Re-saving the active preset takes effect at once.
    settings_t *st = r->cfg->settings ? r->cfg->settings() : NULL;
    const bool active = is_active(st, r->arg);
    if (active) {
        core_strlcpy(p.name, r->arg, sizeof p.name);
        st->dsp.eq = p;
    }
    jw_t *w = net_json_begin(r, 200);
    jw_obj_begin(w);
    jw_kv_bool(w, "ok", true);
    jw_kv_uint(w, "bands", p.band_count);
    jw_obj_end(w);
    res = net_json_end(r);
    if (active && r->cfg->settings_changed) r->cfg->settings_changed();
    return res;
}

esp_err_t api_eq_preset_delete(net_req_t *r) {
    esp_err_t res = ESP_OK;
    if (!preset_path(r, &res)) return res;
    const int e = net_fs_remove_file(r->abs);
    if (e == CORE_ENOTFOUND) return net_send_error(r, 404, "preset not found");
    if (e != CORE_OK) return net_send_err_code(r, e, "preset");
    settings_t *st = r->cfg->settings ? r->cfg->settings() : NULL;
    const bool active = is_active(st, r->arg);
    if (active) st->eq_preset_file[0] = 0;  // the bands stay loaded; the file link is gone
    res = net_send_ok(r);
    if (active && r->cfg->settings_changed) r->cfg->settings_changed();
    return res;
}

// ============================================================ scrobbles ====

esp_err_t api_scrobbles_get(net_req_t *r) {
    snprintf(r->abs, sizeof r->abs, "%s/%s", r->cfg->state_dir, NET_SCROBBLE_FILE);
    bool is_dir = false;
    if (net_fs_stat(r->abs, &is_dir, NULL) != CORE_OK || is_dir) {
        httpd_resp_set_type(r->req, "text/plain; charset=utf-8");
        return httpd_resp_send(r->req, "", 0);  // nothing played yet: an empty log
    }
    if (net_content_disposition(NET_SCROBBLE_FILE, false, r->hdr, sizeof r->hdr) != CORE_OK) r->hdr[0] = 0;
    return net_send_file(r, r->abs, "text/plain; charset=utf-8", r->hdr[0] ? r->hdr : NULL);
}

esp_err_t api_scrobbles_delete(net_req_t *r) {
    snprintf(r->abs, sizeof r->abs, "%s/%s", r->cfg->state_dir, NET_SCROBBLE_FILE);
    const int e = net_fs_remove_file(r->abs);
    if (e != CORE_OK && e != CORE_ENOTFOUND) return net_send_err_code(r, e, "scrobble log");
    ESP_LOGI(NET_TAG, "scrobble log cleared");
    return net_send_ok(r);
}
