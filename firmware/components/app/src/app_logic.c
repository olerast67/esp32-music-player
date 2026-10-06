// SPDX-License-Identifier: Apache-2.0
#include "app_logic.h"

#include <math.h>
#include <string.h>

#include "core/base.h"

// ---------------------------------------------------------------- versions ----
static bool tag_char_ok(char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-'; }

bool app_version_board_tag(const char *version, char *out, size_t out_size) {
    if (out && out_size) out[0] = '\0';
    if (!version) return false;
    const char *plus = strchr(version, '+');
    if (!plus || !plus[1]) return false;
    const char *tag = strrchr(plus + 1, '.');
    tag = tag ? tag + 1 : plus + 1;
    size_t n = strlen(tag);
    if (n == 0 || n > 15) return false;
    for (size_t i = 0; i < n; i++)
        if (!tag_char_ok(tag[i])) return false;
    if (out && out_size) {
        if (n >= out_size) return false;
        memcpy(out, tag, n + 1);
    }
    return true;
}

bool app_version_tag_matches(const char *version, const char *board_tag) {
    char tag[16];
    if (!board_tag || !*board_tag) return false;
    return app_version_board_tag(version, tag, sizeof tag) && strcmp(tag, board_tag) == 0;
}

app_boot_action_t app_boot_action(bool pending_verify, const char *version, const char *board_tag) {
    bool ok = app_version_tag_matches(version, board_tag);
    if (pending_verify) return ok ? APP_BOOT_CONFIRM_LATER : APP_BOOT_ROLL_BACK;
    return ok ? APP_BOOT_RUN : APP_BOOT_WRONG_TAG;
}

// ------------------------------------------------------------ image header ----
static uint32_t rd_le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

// Copy a fixed-size, possibly unterminated text field.
static void copy_field(char *out, size_t out_size, const uint8_t *field, size_t field_len) {
    if (!out || !out_size) return;
    size_t n = 0;
    while (n < field_len && field[n]) n++;
    if (n >= out_size) n = out_size - 1;
    memcpy(out, field, n);
    out[n] = '\0';
}

app_img_result_t app_image_check(const uint8_t *head, size_t len, const app_image_expect_t *expect,
                                 char *version_out, size_t version_size) {
    if (version_out && version_size) version_out[0] = '\0';
    if (!head || len < APP_IMG_HEAD_LEN) return APP_IMG_TOO_SHORT;
    if (head[0] != APP_IMG_MAGIC) return APP_IMG_BAD_MAGIC;
    uint16_t chip = (uint16_t)(head[APP_IMG_CHIP_ID_OFFSET] | (head[APP_IMG_CHIP_ID_OFFSET + 1] << 8));
    if (expect && chip != expect->chip_id) return APP_IMG_WRONG_CHIP;
    const uint8_t *desc = head + APP_IMG_DESC_OFFSET;
    if (rd_le32(desc) != APP_DESC_MAGIC) return APP_IMG_NOT_APP;
    char version[APP_DESC_TEXT_LEN + 1], project[APP_DESC_TEXT_LEN + 1];
    copy_field(version, sizeof version, desc + APP_DESC_VERSION_OFFSET, APP_DESC_TEXT_LEN);
    copy_field(project, sizeof project, desc + APP_DESC_PROJECT_OFFSET, APP_DESC_TEXT_LEN);
    if (version_out) core_strlcpy(version_out, version, version_size);
    if (expect && expect->project_name && strcmp(project, expect->project_name) != 0) return APP_IMG_WRONG_PROJECT;
    if (expect && expect->board_tag && !app_version_tag_matches(version, expect->board_tag))
        return APP_IMG_WRONG_BOARD;
    return APP_IMG_OK;
}

const char *app_image_result_text(app_img_result_t r) {
    switch (r) {
    case APP_IMG_OK: return "ok";
    case APP_IMG_TOO_SHORT: return "the file is too short for a firmware image";
    case APP_IMG_BAD_MAGIC: return "not an ESP32 firmware image";
    case APP_IMG_WRONG_CHIP: return "the firmware is built for another chip";
    case APP_IMG_NOT_APP: return "not an application image (bootloader or data file?)";
    case APP_IMG_WRONG_PROJECT: return "this firmware belongs to another project";
    case APP_IMG_WRONG_BOARD: return "this firmware is built for another board";
    }
    return "invalid image";
}

// ---------------------------------------------------------------------- DSP ----
void app_dsp_config(const settings_t *s, bool sink_hw_volume, float volume_db, dsp_config_t *out) {
    if (!out) return;
    if (s) {
        *out = s->dsp;
    } else {
        dsp_config_defaults(out);
    }
    out->sw_volume = !sink_hw_volume;
    if (!(volume_db <= 0.0f)) volume_db = 0.0f;  // also catches NAN
    if (volume_db < -120.0f) volume_db = -120.0f;
    out->volume_db = volume_db;
    out->out_bits = 32;
    if (out->eq.band_count > DSP_MAX_BANDS) out->eq.band_count = DSP_MAX_BANDS;
}

// ------------------------------------------------------------ settings file ----
app_set_action_t app_settings_load_action(app_set_source_t src, int load_rc) {
    if (load_rc == CORE_OK) return APP_SET_TAKE_FILE;
    if (load_rc == CORE_ENOTFOUND) return APP_SET_WRITE_RAM;
    // Any other result: the file may exist. What was read beats the boot defaults; settings
    // already in RAM (an earlier card read, or edits since) beat a partial read.
    return src == APP_SET_DEFAULTS ? APP_SET_TAKE_PARTIAL : APP_SET_KEEP_RAM;
}

app_set_source_t app_settings_source_after(app_set_action_t action) {
    return (action == APP_SET_TAKE_FILE || action == APP_SET_WRITE_RAM) ? APP_SET_SYNCED : APP_SET_UNREAD;
}

bool app_settings_may_save(app_set_source_t src) { return src == APP_SET_SYNCED; }

uint32_t app_settings_retry_delay_ms(uint32_t attempt) {
    uint32_t ms = 2000u;
    while (attempt-- && ms < APP_SETTINGS_RETRY_MAX_MS) ms *= 2u;
    return ms < APP_SETTINGS_RETRY_MAX_MS ? ms : APP_SETTINGS_RETRY_MAX_MS;
}

#define SETTINGS_VALUE_MAX 320  // VALUE_MAX of settings.c

uint32_t app_settings_merge_edits(settings_t *file, const settings_t *base, const settings_t *now) {
    if (!file || !base || !now) return 0;
    uint32_t copied = 0;
    char was[SETTINGS_VALUE_MAX], is[SETTINGS_VALUE_MAX];
    for (uint32_t i = 0;; i++) {
        const char *key = settings_key_at(i);
        if (!key) break;
        if (strcmp(key, "version") == 0) continue;  // format version, not a setting
        if (settings_get_string(base, key, was, sizeof was) != CORE_OK ||
            settings_get_string(now, key, is, sizeof is) != CORE_OK || strcmp(was, is) == 0)
            continue;
        if (settings_set_string(file, key, is) == CORE_OK) copied++;
    }
    return copied;
}

// ------------------------------------------------------------------- power ----
static bool time_ge(uint32_t now, uint32_t t) { return (int32_t)(now - t) >= 0; }

bool app_battery_should_power_off(app_batt_policy_t *p, const battery_status_t *b, uint32_t now_ms) {
    if (!p || !b) return false;
    if (!b->present || b->charging || b->usb_power) {
        p->low_samples = 0;
        return false;
    }
    // Readings closer than 4 s are the same cached gauge value: count them once.
    if (p->low_samples && !time_ge(now_ms, p->last_sample_ms + 4000u)) return p->low_samples >= APP_BATT_OFF_SAMPLES;
    p->last_sample_ms = now_ms;
    bool volts_valid = b->volts > 2.5f && b->volts < 5.0f;
    bool low = b->percent < APP_BATT_OFF_PERCENT || (volts_valid && b->volts < APP_BATT_OFF_VOLTS);
    if (!low) {
        p->low_samples = 0;
        return false;
    }
    if (p->low_samples < 255) p->low_samples++;
    return p->low_samples >= APP_BATT_OFF_SAMPLES;
}

void app_autooff_activity(app_autooff_t *a, uint32_t now_ms) {
    if (a) a->last_active_ms = now_ms;
}

bool app_autooff_due(const app_autooff_t *a, uint32_t now_ms, uint16_t minutes) {
    if (!a || minutes == 0) return false;
    return now_ms - a->last_active_ms >= (uint32_t)minutes * 60000u;
}

bool app_autooff_hold(const app_autooff_hold_t *h) {
    if (!h) return false;
    if (h->usb_reader) return true;
    if (!h->wifi_mode) return false;
    return h->wifi_clients > 0 || h->wifi_starting || h->web_idle_ms < APP_WEB_IDLE_HOLD_MS;
}

#define BOOST_LOW_PCT 30u
#define BOOST_HIGH_PCT 70u
#define BOOST_HOLD_MS 3000u

void app_boost_reset(app_boost_t *b) {
    if (b) memset(b, 0, sizeof *b);
}

int app_boost_update(app_boost_t *b, bool playing, uint32_t buffered, uint32_t now_ms) {
    if (!b) return 0;
    if (!playing) {
        if (b->on) {
            b->on = false;
            return -1;
        }
        return 0;
    }
    if (buffered > b->peak) b->peak = buffered;
    if (b->peak < 64) return 0;  // nothing learnt yet
    uint64_t pct = (uint64_t)buffered * 100u / b->peak;
    if (!b->on) {
        if (pct < BOOST_LOW_PCT) {
            b->on = true;
            b->on_since_ms = now_ms;
            b->healthy_since_ms = 0;
            return +1;
        }
        return 0;
    }
    if (pct >= BOOST_HIGH_PCT) {
        if (!b->healthy_since_ms) b->healthy_since_ms = now_ms ? now_ms : 1;
        if (time_ge(now_ms, b->healthy_since_ms + BOOST_HOLD_MS) && time_ge(now_ms, b->on_since_ms + BOOST_HOLD_MS)) {
            b->on = false;
            return -1;
        }
    } else {
        b->healthy_since_ms = 0;
    }
    return 0;
}

// ------------------------------------------------------------------- scan ----
bool app_scan_should_wait(bool playing, uint32_t readahead_permille) { return playing && readahead_permille < 500u; }

uint32_t app_scan_pace_step(const app_scan_pace_t *p, bool playing, uint32_t readahead_permille, bool cancel,
                            uint32_t waited_ms, uint32_t now_ms) {
    if (!cancel && waited_ms < APP_SCAN_WAIT_MAX_MS && app_scan_should_wait(playing, readahead_permille))
        return APP_SCAN_WAIT_SLICE_MS;
    if (waited_ms == 0 && (!p || now_ms - p->last_sleep_ms >= APP_SCAN_YIELD_MS)) return 1;
    return 0;
}

// ------------------------------------------------------------------ paths ----
bool app_path_below(const char *root, const char *path) {
    if (!root || !path || root[0] != '/' || path[0] != '/') return false;
    size_t rl = strlen(root);
    while (rl > 1 && root[rl - 1] == '/') rl--;
    if (strncmp(path, root, rl) != 0 || path[rl] != '/') return false;
    const char *p = path + rl + 1;
    if (!*p) return false;
    while (*p) {
        const char *e = strchr(p, '/');
        size_t n = e ? (size_t)(e - p) : strlen(p);
        if (n == 0) return false;                                            // "//" or trailing '/'
        if ((n == 1 && p[0] == '.') || (n == 2 && p[0] == '.' && p[1] == '.')) return false;
        p += n;
        if (*p == '/') p++;
        if (e && !*p) return false;
    }
    return strlen(path) < CORE_PATH_MAX;
}

bool app_eq_preset_name(const char *file_name, char *out, size_t out_size) {
    if (!file_name || !out || !out_size || file_name[0] == '.' || !core_str_ends_with_ci(file_name, ".txt"))
        return false;
    size_t n = strlen(file_name) - 4;
    if (n == 0 || n >= out_size) return false;
    memcpy(out, file_name, n);
    out[n] = '\0';
    return true;
}

size_t app_utf8_complete_len(const char *s, size_t len) {
    if (!s || !len) return 0;
    size_t i = len;
    size_t back = 0;
    while (i > 0 && back < 4 && ((uint8_t)s[i - 1] & 0xC0) == 0x80) {
        i--;
        back++;
    }
    if (i == 0) return len;  // only continuation bytes: nothing sensible to cut
    uint8_t lead = (uint8_t)s[i - 1];
    size_t need = 1;
    if ((lead & 0xE0) == 0xC0) {
        need = 2;
    } else if ((lead & 0xF0) == 0xE0) {
        need = 3;
    } else if ((lead & 0xF8) == 0xF0) {
        need = 4;
    }
    return (i - 1) + need > len ? i - 1 : len;
}

// ---------------------------------------------------------------- readahead ----
size_t app_ra_next_read(int64_t pos, size_t chunk, size_t space, int64_t remaining) {
    if (chunk == 0 || space == 0 || pos < 0) return 0;
    size_t n = chunk - (size_t)(pos % (int64_t)chunk);  // up to the next chunk boundary
    if (n > space) n = space;
    if (remaining >= 0 && (int64_t)n > remaining) n = (size_t)remaining;
    return n;
}
