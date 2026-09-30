// SPDX-License-Identifier: Apache-2.0
// GET /api/settings and PUT /api/settings.
//
// GET lists every key of settings_key_at() with its text value; wifi_pass is write-only
// and always comes back empty. eq_preset_file is shown as an API path ("/.player/eq/x.txt").
//
// PUT applies a flat object to a copy of the settings (net_settings_apply_json) and
// commits the copy in one assignment, so a request with a syntax error changes nothing
// and other tasks never see half of it. Rejected keys are listed in the answer.
// settings_changed() runs after the answer has been sent; Wi-Fi changes restart the
// radio shortly after (net worker).
#include <stdlib.h>
#include <string.h>

#include "esp_log.h"
#include "net_priv.h"
#include "net_settings.h"

#define SETTINGS_BODY_MAX 8192

esp_err_t api_settings_get(net_req_t *r) {
    settings_t *st = r->cfg->settings ? r->cfg->settings() : NULL;
    if (!st) return net_send_error(r, 503, "settings are not available");
    char *val = r->hdr;  // scratch: settings values stay far below its size
    jw_t *w = net_json_begin(r, 200);
    jw_obj_begin(w);
    const char *key;
    for (uint32_t i = 0; (key = settings_key_at(i)) != NULL; i++) {
        if (net_settings_get_value(st, key, r->cfg->music_root, val, NET_HDR_MAX) != CORE_OK) continue;
        jw_kv_str(w, key, val);
    }
    jw_obj_end(w);
    return net_json_end(r);
}

esp_err_t api_settings_put(net_req_t *r) {
    settings_t *st = r->cfg->settings ? r->cfg->settings() : NULL;
    if (!st) return net_send_error(r, 503, "settings are not available");
    esp_err_t res = ESP_OK;
    size_t len = 0;
    char *body = net_body_read_all(r, SETTINGS_BODY_MAX, &len, &res);
    if (!body) return res;
    net_settings_result_t *out = core_malloc(sizeof *out);
    settings_t *copy = core_malloc(sizeof *copy);
    if (!out || !copy) {
        core_free(body);
        core_free(out);
        core_free(copy);
        return net_send_err_code(r, CORE_ENOMEM, "settings");
    }
    *copy = *st;
    const int pe = net_settings_apply_json(copy, body, len, r->cfg->music_root, out);
    core_free(body);
    if (pe != CORE_OK) {
        core_free(out);
        core_free(copy);
        return net_send_error(r, 400, "body is not a flat JSON object");
    }
    bool wifi_changed = false;
    if (out->applied) {
        wifi_changed = net_settings_wifi_changed(st, copy);
        *st = *copy;  // commit in one step
    }

    jw_t *w = net_json_begin(r, 200);
    jw_obj_begin(w);
    jw_kv_bool(w, "ok", true);
    jw_key(w, "rejected");
    jw_arr_begin(w);
    for (size_t off = 0; off < out->rejected_len; off += strlen(out->rejected + off) + 1) jw_str(w, out->rejected + off);
    jw_arr_end(w);
    if (out->rejected_overflow) jw_kv_bool(w, "rejected_truncated", true);
    jw_obj_end(w);
    res = net_json_end(r);

    if (out->applied) {
        ESP_LOGI(NET_TAG, "settings: %u applied, %u rejected", (unsigned)out->applied, (unsigned)out->rejected_count);
        if (r->cfg->settings_changed) r->cfg->settings_changed();
        if (wifi_changed) net_request_reconfig();
    }
    core_free(out);
    core_free(copy);
    return res;
}
