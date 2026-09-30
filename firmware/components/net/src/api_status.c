// SPDX-License-Identifier: Apache-2.0
// GET /api/status, POST /api/player, POST /api/library/rescan, GET /api/system,
// POST /api/reboot, POST /api/time.
//
// /api/status always carries every field of docs/WEB_API.md, also without a running
// player or battery gauge, so the web page never has to guess the shape.
#include <inttypes.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>

#include "core/decoder.h"
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_idf_version.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "net_priv.h"

#define PLAYER_BODY_MAX 1024
#define REBOOT_DELAY_MS 700
#define VOLUME_MIN_DB (-60.0f)

static const char *state_name(player_state_t s) {
    switch (s) {
    case PLAYER_PLAYING: return "playing";
    case PLAYER_PAUSED: return "paused";
    default: return "stopped";
    }
}

static const char *repeat_name(repeat_mode_t m) {
    switch (m) {
    case REPEAT_ALL: return "all";
    case REPEAT_ONE: return "one";
    default: return "off";
    }
}

static const char *wifi_state_name(wifi_state_t s) {
    switch (s) {
    case WIFI_STATE_STARTING: return "starting";
    case WIFI_STATE_AP: return "ap";
    case WIFI_STATE_STA_CONNECTED: return "sta";
    case WIFI_STATE_ERROR: return "error";
    default: return "off";
    }
}

bool api_path_busy(net_req_t *r, const char *abs, esp_err_t *res) {
    player_t *p = r->cfg->player ? r->cfg->player() : NULL;
    if (!p) return false;
    player_status_t *st = core_malloc(sizeof *st);
    if (!st) return false;
    player_get_status(p, st);
    const bool busy = st->state != PLAYER_STOPPED && st->path[0] && net_path_within(st->path, abs);
    core_free(st);
    if (busy) *res = net_send_error(r, 409, "this file is playing right now: stop playback first");
    return busy;
}

// ================================================================ status ====

// Lower-case codec id for the API ("flac", "mp3", "wavpack"); "" when nothing is open.
static void codec_id(codec_id_t c, char *out, size_t size) {
    if (c == CODEC_UNKNOWN || (unsigned)c >= CODEC_COUNT) {
        out[0] = 0;
        return;
    }
    net_lower_ascii(codec_name(c), out, size);
}

static void write_player(jw_t *w, const net_req_t *r, const player_status_t *ps) {
    jw_obj_begin(w);
    jw_kv_str(w, "state", state_name(ps->state));
    jw_kv_str(w, "title", ps->title);
    jw_kv_str(w, "artist", ps->artist);
    jw_kv_str(w, "album", ps->album);
    jw_kv_uint(w, "year", ps->year);
    jw_kv_uint(w, "track_no", ps->track_no);
    char api[CORE_PATH_MAX];
    const bool rel = ps->path[0] && net_path_to_api(r->cfg->music_root, ps->path, api, sizeof api) == CORE_OK;
    jw_kv_str(w, "path", rel ? api : ps->path);
    jw_kv_uint(w, "position_ms", ps->position_ms);
    jw_kv_uint(w, "duration_ms", ps->duration_ms);
    jw_kv_float(w, "volume_db", ps->volume_db, 1);
    jw_kv_float(w, "volume_max_db", ps->volume_max_db, 1);
    char codec[16];
    codec_id(ps->codec, codec, sizeof codec);
    jw_kv_str(w, "codec", codec);
    // DoP carries 16 DSD bits per PCM frame: report the DSD rate (DSD64 = 2822400).
    const uint32_t rate = ps->src_fmt.dop ? ps->src_fmt.sample_rate * 16u : ps->src_fmt.sample_rate;
    jw_kv_uint(w, "sample_rate", rate);
    jw_kv_uint(w, "bits", ps->src_fmt.dop ? 1 : ps->src_fmt.bits);
    jw_kv_uint(w, "bitrate_kbps", ps->bitrate_kbps);
    jw_kv_bool(w, "bitperfect", ps->bitperfect);
    jw_kv_uint(w, "out_rate", ps->out_fmt.sample_rate);
    jw_kv_uint(w, "out_bits", ps->out_fmt.bits);
    jw_kv_uint(w, "dsp_flags", ps->dsp_flags);
    jw_kv_str(w, "output", ps->sink_name);
    jw_kv_str(w, "output_detail", ps->sink_detail);
    jw_kv_uint(w, "queue_index", ps->queue_index);
    jw_kv_uint(w, "queue_length", ps->queue_length);
    jw_kv_bool(w, "shuffle", ps->shuffle);
    jw_kv_str(w, "repeat", repeat_name(ps->repeat));
    jw_kv_uint(w, "sleep_left_s", ps->sleep_left_s);
    jw_kv_uint(w, "underruns", ps->underruns);
    jw_obj_end(w);
}

esp_err_t api_status_get(net_req_t *r) {
    const net_config_t *cfg = r->cfg;
    player_t *p = cfg->player ? cfg->player() : NULL;
    player_status_t *ps = core_calloc(1, sizeof *ps);
    if (!ps) return net_send_err_code(r, CORE_ENOMEM, "status");
    if (p) {
        player_get_status(p, ps);
    } else {
        // No player (yet): a stopped player with the stored volume and modes.
        const settings_t *st = cfg->settings ? cfg->settings() : NULL;
        if (st) {
            ps->volume_db = st->volume_db;
            ps->volume_max_db = st->volume_max_db;
            ps->shuffle = st->shuffle;
            ps->repeat = st->repeat;
        }
    }
    battery_status_t bat;
    memset(&bat, 0, sizeof bat);
    if (cfg->battery) cfg->battery(&bat);
    const bool bat_ok = cfg->battery && bat.present;
    storage_status_t sto;
    memset(&sto, 0, sizeof sto);
    if (cfg->storage) cfg->storage(&sto);
    wifi_status_t wf;
    net_status(&wf);
    net_scan_info_t scan;
    net_scan_info(&scan);
    const esp_app_desc_t *app = esp_app_get_description();

    jw_t *w = net_json_begin(r, 200);
    jw_obj_begin(w);
    jw_key(w, "player");
    write_player(w, r, ps);
    jw_key(w, "battery");
    jw_obj_begin(w);
    jw_kv_bool(w, "present", bat_ok);
    jw_kv_uint(w, "percent", bat_ok ? bat.percent : 0);
    jw_kv_bool(w, "charging", bat_ok && bat.charging);
    jw_kv_bool(w, "usb_power", bat_ok ? bat.usb_power : false);
    jw_kv_float(w, "volts", bat_ok ? bat.volts : 0.0f, 2);
    jw_kv_uint(w, "hours_left_estimate", bat_ok ? bat.hours_left_estimate : 0);
    jw_obj_end(w);
    jw_key(w, "storage");
    jw_obj_begin(w);
    jw_kv_bool(w, "mounted", sto.mounted);
    jw_kv_uint(w, "total_bytes", sto.mounted ? sto.total_bytes : 0);
    jw_kv_uint(w, "free_bytes", sto.mounted ? sto.free_bytes : 0);
    jw_kv_str(w, "fs_type", sto.mounted ? sto.fs_type : "");
    jw_obj_end(w);
    jw_key(w, "wifi");
    jw_obj_begin(w);
    jw_kv_str(w, "state", wifi_state_name(wf.state));
    jw_kv_str(w, "ssid", wf.ssid);
    jw_kv_str(w, "address", wf.address);
    jw_kv_uint(w, "clients", wf.clients);
    jw_obj_end(w);
    jw_key(w, "library");
    jw_obj_begin(w);
    jw_kv_bool(w, "scanning", scan.scanning);
    jw_kv_uint(w, "files_seen", scan.files_seen);
    jw_kv_uint(w, "files_total", scan.files_total);
    jw_kv_uint(w, "tracks", scan.tracks);
    jw_obj_end(w);
    jw_kv_str(w, "version", app ? app->version : "");
    jw_obj_end(w);
    core_free(ps);
    return net_json_end(r);
}

// ================================================================ player ====

typedef struct {
    char cmd[16];
    bool has_value;
    nj_member_t value;  // copy; str points into the request body, valid during the handler
    bool bad_cmd;
} player_args_t;

static int player_member(const nj_member_t *m, void *user) {
    player_args_t *a = user;
    if (strcmp(m->key, "cmd") == 0) {
        a->bad_cmd = m->type != NJ_STRING || m->str_len >= sizeof a->cmd;
        if (!a->bad_cmd) memcpy(a->cmd, m->str, m->str_len + 1);
    } else if (strcmp(m->key, "value") == 0) {
        a->value = *m;
        if (m->type == NJ_NUMBER) a->value.str = a->value.num;  // num lives inside the copy
        a->has_value = m->type != NJ_NULL;
    }
    return 0;
}

esp_err_t api_player_post(net_req_t *r) {
    esp_err_t res = ESP_OK;
    size_t len = 0;
    char *body = net_body_read_all(r, PLAYER_BODY_MAX, &len, &res);
    if (!body) return res;
    player_args_t a;
    memset(&a, 0, sizeof a);
    const int pe = nj_parse_flat(body, len, player_member, &a);
    if (pe != CORE_OK || a.bad_cmd || !a.cmd[0]) {
        core_free(body);
        return net_send_error(r, 400, pe != CORE_OK ? "body is not a JSON object" : "missing \"cmd\"");
    }
    player_t *p = r->cfg->player ? r->cfg->player() : NULL;
    if (!p) {
        core_free(body);
        return net_send_error(r, 503, "the player is not running");
    }

    const char *c = a.cmd;
    const char *err = NULL;
    float f = 0.0f;
    int64_t i = 0;
    bool b = false;
    if (strcmp(c, "toggle") == 0) {
        player_cmd_toggle_pause(p);
    } else if (strcmp(c, "play") == 0) {
        player_cmd_resume(p);
    } else if (strcmp(c, "pause") == 0) {
        player_cmd_pause(p);
    } else if (strcmp(c, "next") == 0) {
        player_cmd_next(p);
    } else if (strcmp(c, "prev") == 0) {
        player_cmd_prev(p);
    } else if (strcmp(c, "stop") == 0) {
        player_cmd_stop(p);
    } else if (strcmp(c, "volume") == 0) {
        if (!a.has_value || !nj_get_float(&a.value, &f)) {
            err = "\"volume\" needs a number in dB (-60..0)";
        } else {
            player_cmd_set_volume_db(p, CORE_CLAMP(f, VOLUME_MIN_DB, 0.0f));  // the player applies its limit too
        }
    } else if (strcmp(c, "seek") == 0) {
        if (!a.has_value || !nj_get_float(&a.value, &f)) {
            err = "\"seek\" needs a position in milliseconds";
        } else {
            player_cmd_seek_ms(p, f <= 0.0f ? 0u : f >= 4.0e9f ? 4000000000u : (uint32_t)f);
        }
    } else if (strcmp(c, "volume_step") == 0) {
        if (!a.has_value || !nj_get_int(&a.value, &i)) {
            err = "\"volume_step\" needs a whole number of steps";
        } else {
            player_cmd_volume_step(p, (int)CORE_CLAMP(i, -100, 100));
        }
    } else if (strcmp(c, "shuffle") == 0) {
        if (!a.has_value || !nj_get_bool(&a.value, &b)) {
            err = "\"shuffle\" needs 0 or 1";
        } else {
            player_cmd_set_shuffle(p, b);
        }
    } else if (strcmp(c, "repeat") == 0) {
        // 0/1/2 as documented; the names of the settings file are accepted too.
        repeat_mode_t m = REPEAT_OFF;
        bool ok = false;
        if (a.has_value) {
            const char *v = a.value.type == NJ_STRING ? a.value.str : "";
            ok = true;
            if (strcmp(v, "off") == 0) m = REPEAT_OFF;
            else if (strcmp(v, "all") == 0) m = REPEAT_ALL;
            else if (strcmp(v, "one") == 0) m = REPEAT_ONE;
            else if (nj_get_int(&a.value, &i) && i >= 0 && i <= 2) m = (repeat_mode_t)i;
            else ok = false;
        }
        if (ok) player_cmd_set_repeat(p, m);
        else err = "\"repeat\" needs 0 (off), 1 (all) or 2 (one)";
    } else if (strcmp(c, "jump") == 0) {
        if (!a.has_value || !nj_get_int(&a.value, &i) || i < 0 || i >= (int64_t)player_queue_count(p)) {
            err = "\"jump\" needs a queue index";
        } else {
            player_cmd_queue_jump(p, (uint32_t)i);
        }
    } else {
        err = "unknown command";
    }
    core_free(body);
    return err ? net_send_error(r, 400, err) : net_send_ok(r);
}

// =============================================================== library ====

typedef struct {
    bool full;
    bool bad;
} rescan_args_t;

static int rescan_member(const nj_member_t *m, void *user) {
    rescan_args_t *a = user;
    if (strcmp(m->key, "full") == 0 && !nj_get_bool(m, &a->full)) a->bad = true;
    return 0;
}

esp_err_t api_rescan_post(net_req_t *r) {
    esp_err_t res = ESP_OK;
    size_t len = 0;
    char *body = net_body_read_all(r, PLAYER_BODY_MAX, &len, &res);
    if (!body) return res;
    rescan_args_t a = {false, false};
    const int pe = nj_parse_flat(body, len, rescan_member, &a);
    core_free(body);
    if (pe != CORE_OK || a.bad) return net_send_error(r, 400, "expected {\"full\": true|false}");
    const net_config_t *cfg = r->cfg;
    if (cfg->storage) {
        storage_status_t sto;
        memset(&sto, 0, sizeof sto);
        cfg->storage(&sto);
        if (!sto.mounted) return net_send_error(r, 503, "no card inserted");
    }
    if (!cfg->library_rescan) return net_send_error(r, 503, "the library is not available");
    net_scan_requested();
    cfg->library_rescan(a.full);
    return net_send_ok(r);
}

// ================================================================ system ====

esp_err_t api_system_get(net_req_t *r) {
    system_info_t si;
    memset(&si, 0, sizeof si);
    if (r->cfg->system_info) r->cfg->system_info(&si);
    const esp_app_desc_t *app = esp_app_get_description();
    if (!si.firmware_version[0] && app) core_strlcpy(si.firmware_version, app->version, sizeof si.firmware_version);
    if (!si.idf_version[0]) core_strlcpy(si.idf_version, esp_get_idf_version(), sizeof si.idf_version);
    if (!si.free_internal) si.free_internal = (uint32_t)heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    if (!si.min_free_internal) si.min_free_internal = (uint32_t)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL);
    if (!si.free_psram) si.free_psram = (uint32_t)heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    if (!si.uptime_s) si.uptime_s = (uint32_t)(esp_timer_get_time() / 1000000);
    const esp_partition_t *running = esp_ota_get_running_partition();
    const esp_partition_t *next = esp_ota_get_next_update_partition(NULL);
    char sha[17] = "";
    esp_app_get_elf_sha256(sha, sizeof sha);

    jw_t *w = net_json_begin(r, 200);
    jw_obj_begin(w);
    jw_kv_str(w, "firmware", si.firmware_version);
    jw_kv_str(w, "board", si.board_name);
    jw_kv_str(w, "dac", si.dac_name);
    jw_kv_str(w, "idf", si.idf_version);
    jw_kv_uint(w, "free_internal", si.free_internal);
    jw_kv_uint(w, "min_free_internal", si.min_free_internal);
    jw_kv_uint(w, "free_psram", si.free_psram);
    jw_kv_uint(w, "uptime_s", si.uptime_s);
    jw_kv_str(w, "project", app ? app->project_name : "");
    char built[40] = "";
    if (app) snprintf(built, sizeof built, "%.16s %.16s", app->date, app->time);
    jw_kv_str(w, "built", built);
    jw_kv_str(w, "elf_sha256", sha);
    jw_kv_str(w, "partition", running ? running->label : "");
    jw_kv_str(w, "update_partition", next ? next->label : "");
    jw_kv_uint(w, "update_max_bytes", next ? next->size : 0);
    jw_obj_end(w);
    return net_json_end(r);
}

esp_err_t api_reboot_post(net_req_t *r) {
    const esp_err_t res = net_send_ok(r);
    net_schedule_reboot(REBOOT_DELAY_MS);  // after the answer has left
    return res;
}

// ================================================================= clock ====

typedef struct {
    bool has_unix;
    bool bad;
    int64_t sec;
    int32_t usec;
} time_args_t;

static int time_member(const nj_member_t *m, void *user) {
    time_args_t *a = user;
    if (strcmp(m->key, "unix") != 0) return 0;
    a->has_unix = true;
    a->bad = (m->type != NJ_NUMBER && m->type != NJ_STRING) || net_parse_unix_time(m->str, &a->sec, &a->usec) != CORE_OK;
    return 0;
}

// POST /api/time {"unix": seconds}: the web page sends the browser clock on load. The
// ESP32 clock starts at 1970 after every boot, so without this the scrobble log would
// carry useless timestamps. A clock that is already right (within 5 s) is left alone.
esp_err_t api_time_post(net_req_t *r) {
    esp_err_t res = ESP_OK;
    size_t len = 0;
    char *body = net_body_read_all(r, PLAYER_BODY_MAX, &len, &res);
    if (!body) return res;
    time_args_t a = {false, false, 0, 0};
    const int pe = nj_parse_flat(body, len, time_member, &a);
    core_free(body);
    if (pe != CORE_OK || !a.has_unix || a.bad)
        return net_send_error(r, 400, "expected {\"unix\": seconds since 1970 (UTC), year 2024..2099}");

    struct timeval now;
    gettimeofday(&now, NULL);
    const bool set = net_time_should_set((int64_t)now.tv_sec, a.sec);
    if (set) {
        const struct timeval tv = {.tv_sec = (time_t)a.sec, .tv_usec = (suseconds_t)a.usec};
        if (settimeofday(&tv, NULL) != 0) return net_send_error(r, 500, "cannot set the clock");
        ESP_LOGI(NET_TAG, "clock set from the web page: %" PRId64 " (was %" PRId64 ")", a.sec, (int64_t)now.tv_sec);
    }
    jw_t *w = net_json_begin(r, 200);
    jw_obj_begin(w);
    jw_kv_bool(w, "ok", true);
    jw_kv_bool(w, "set", set);
    jw_obj_end(w);
    return net_json_end(r);
}
