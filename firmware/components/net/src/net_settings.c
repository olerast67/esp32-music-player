// SPDX-License-Identifier: Apache-2.0
// Settings and EQ-preset logic of the web API (see net_settings.h).
#include "net_settings.h"

#include <stdio.h>
#include <string.h>

#include "net_fs.h"
#include "net_json.h"
#include "net_util.h"

// ================================================================ EQ files ====

static size_t stem_len(const char *base) {
    const size_t n = strlen(base);
    return (n > 4 && core_str_ends_with_ci(base, ".txt")) ? n - 4 : n;
}

// Copy at most size-1 bytes without cutting a UTF-8 sequence.
static void copy_utf8(char *out, size_t size, const char *src, size_t n) {
    if (size == 0) return;
    if (n >= size) {
        n = size - 1;
        while (n > 0 && ((unsigned char)src[n] & 0xC0) == 0x80) n--;
    }
    memcpy(out, src, n);
    out[n] = 0;
}

int net_eq_load_file(const char *abs, eq_preset_t *out) {
    if (!abs || !out) return CORE_EINVAL;
    size_t len = 0;
    int err = CORE_OK;
    char *text = net_fs_read_all(abs, NET_EQ_FILE_MAX, &len, &err);
    if (!text) return err;
    eq_preset_t p;
    err = eq_preset_parse_autoeq(text, &p);
    core_free(text);
    if (err != CORE_OK) return err;
    if (p.band_count == 0) return CORE_ECORRUPT;
    const char *base = core_path_basename(abs);
    copy_utf8(p.name, sizeof p.name, base, stem_len(base));
    *out = p;
    return CORE_OK;
}

void net_eq_active_name(const settings_t *s, char *out, size_t size) {
    if (!out || size == 0) return;
    out[0] = 0;
    if (!s) return;
    if (s->eq_preset_file[0]) {
        const char *base = core_path_basename(s->eq_preset_file);
        copy_utf8(out, size, base, stem_len(base));
    } else {
        copy_utf8(out, size, s->dsp.eq.name, strnlen(s->dsp.eq.name, sizeof s->dsp.eq.name));
    }
}

static const eq_preset_t *builtin_by_name(const char *name) {
    for (uint32_t i = 0; i < eq_builtin_count(); i++) {
        const eq_preset_t *p = eq_builtin_get(i);
        if (p && strcmp(p->name, name) == 0) return p;
    }
    return NULL;
}

const char *net_eq_source(const settings_t *s) {
    if (!s) return "custom";
    if (s->eq_preset_file[0]) return "file";
    char name[DSP_PRESET_NAME_MAX + 1];
    copy_utf8(name, sizeof name, s->dsp.eq.name, strnlen(s->dsp.eq.name, sizeof s->dsp.eq.name));
    return builtin_by_name(name) ? "builtin" : "custom";
}

int net_eq_select(settings_t *s, const char *eq_dir, const char *name, net_eq_from_t from) {
    if (!s || !eq_dir || !name || !net_preset_name_valid(name, DSP_PRESET_NAME_MAX - 1)) return CORE_EINVAL;
    int err = CORE_ENOTFOUND;
    if (from != NET_EQ_FROM_BUILTIN) {
        char abs[CORE_PATH_MAX + 8];
        const int n = snprintf(abs, sizeof abs, "%s/%s.txt", eq_dir, name);
        if (n < 0 || (size_t)n >= sizeof s->eq_preset_file) return NET_ETOOLONG;
        eq_preset_t p;
        err = net_eq_load_file(abs, &p);
        if (err == CORE_OK) {
            s->dsp.eq = p;
            core_strlcpy(s->eq_preset_file, abs, sizeof s->eq_preset_file);
            return CORE_OK;
        }
        if (err != CORE_ENOTFOUND || from == NET_EQ_FROM_FILE) return err;
    }
    const eq_preset_t *b = builtin_by_name(name);
    if (!b) return CORE_ENOTFOUND;
    s->dsp.eq = *b;
    s->eq_preset_file[0] = 0;
    return CORE_OK;
}

// ================================================================ settings ====

int net_settings_get_value(const settings_t *s, const char *key, const char *music_root, char *out, size_t size) {
    if (!out || size == 0) return CORE_EINVAL;
    out[0] = 0;
    if (key && strcmp(key, "wifi_pass") == 0) return CORE_OK;  // write-only
    const int r = settings_get_string(s, key, out, size);
    if (r == CORE_OK && strcmp(key, "eq_preset_file") == 0 && out[0] && music_root) {
        char api[CORE_PATH_MAX];
        if (net_path_to_api(music_root, out, api, sizeof api) == CORE_OK) core_strlcpy(out, api, size);
    }
    return r;
}

bool net_settings_wifi_changed(const settings_t *a, const settings_t *b) {
    return strcmp(a->wifi_ssid, b->wifi_ssid) != 0 || strcmp(a->wifi_pass, b->wifi_pass) != 0 ||
           a->wifi_ap_mode != b->wifi_ap_mode || strcmp(a->device_name, b->device_name) != 0;
}

typedef struct {
    settings_t *s;
    const char *music_root;
    net_settings_result_t *res;
} apply_ctx_t;

static void reject(net_settings_result_t *res, const char *key) {
    const size_t n = strlen(key) + 1;
    if (res->rejected_len + n > sizeof res->rejected) {
        res->rejected_overflow = true;
        return;
    }
    memcpy(res->rejected + res->rejected_len, key, n);
    res->rejected_len += n;
    res->rejected_count++;
}

static bool apply_eq_file(apply_ctx_t *c, const char *value) {
    if (!value[0]) {
        c->s->eq_preset_file[0] = 0;  // unlink the file; the loaded bands stay
        return true;
    }
    if (!c->music_root) return false;
    // Accept the API form and the file-system form the player's EQ screen stores.
    char api[CORE_PATH_MAX], abs[CORE_PATH_MAX];
    const char *src = value;
    if (net_path_to_api(c->music_root, value, api, sizeof api) == CORE_OK) src = api;
    if (net_path_resolve(c->music_root, src, abs, sizeof abs, NULL, 0) != CORE_OK) return false;
    if (strlen(abs) >= sizeof c->s->eq_preset_file) return false;
    eq_preset_t p;
    if (net_eq_load_file(abs, &p) != CORE_OK) return false;
    c->s->dsp.eq = p;
    core_strlcpy(c->s->eq_preset_file, abs, sizeof c->s->eq_preset_file);
    return true;
}

static int apply_member(const nj_member_t *m, void *user) {
    apply_ctx_t *c = user;
    const char *key = m->key;
    char probe[4];
    if (strcmp(key, "version") == 0 || settings_get_string(c->s, key, probe, sizeof probe) == CORE_ENOTFOUND) {
        reject(c->res, key);
        return 0;
    }
    const char *text;
    switch (m->type) {
    case NJ_STRING:
    case NJ_NUMBER: text = m->str; break;
    case NJ_BOOL: text = m->b ? "on" : "off"; break;
    default:
        reject(c->res, key);
        return 0;
    }
    bool ok;
    if (strcmp(key, "wifi_pass") == 0) {
        if (!text[0]) return 0;  // the empty value from GET means "unchanged"
        ok = net_wpa_pass_valid(text) && settings_set_string(c->s, key, text) == CORE_OK;
    } else if (strcmp(key, "wifi_ssid") == 0) {
        ok = strlen(text) <= 32 && settings_set_string(c->s, key, text) == CORE_OK;
    } else if (strcmp(key, "eq_preset_file") == 0) {
        ok = apply_eq_file(c, text);
    } else {
        ok = settings_set_string(c->s, key, text) == CORE_OK;
    }
    if (ok) c->res->applied++;
    else reject(c->res, key);
    return 0;
}

int net_settings_apply_json(settings_t *s, char *json, size_t len, const char *music_root,
                            net_settings_result_t *res) {
    if (!s || !res) return CORE_EINVAL;
    memset(res, 0, sizeof *res);
    apply_ctx_t c = {s, music_root, res};
    const int r = nj_parse_flat(json, len, apply_member, &c);
    return r == CORE_OK ? CORE_OK : CORE_ECORRUPT;
}
