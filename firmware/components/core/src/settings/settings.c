// SPDX-License-Identifier: Apache-2.0
// settings.ini: a readable "key = value" file on the SD card.
//
// One table describes every key (name, type, field, range), and the file loader,
// the file writer and the web API (settings_get_string / settings_set_string) all
// go through it, so a key behaves the same everywhere.
//
// File rules:
//   - "#" or ";" at the start of a line is a comment; "[section]" lines are ignored;
//   - garbage lines, unknown values and overlong lines are skipped with a warning,
//     the key keeps its default;
//   - keys this firmware does not know are copied into the new file on save, so
//     settings of a newer firmware survive a downgrade;
//   - strings with leading/trailing spaces or a leading quote are written in quotes;
//   - saving writes <path>.tmp, removes <path> and renames (FAT cannot rename over a
//     file). If power fails between the two, the next load and save use <path>.tmp.
#include "core/settings.h"

#include <errno.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "dsp/dsp_text.h"

#define TAG "settings"

#define SETTINGS_VERSION 1u
#define LINE_MAX_LEN 512
#define VALUE_MAX 320
#define KEY_MAX 64

typedef enum { K_BOOL = 0, K_INT, K_FLOAT, K_STR, K_ENUM, K_BAND, K_OUTBITS } kind_t;
typedef enum { V_NONE = 0, V_MAC, V_HOSTNAME } check_t;

typedef struct {
    const char *key;
    uint8_t kind;
    uint8_t check;       // K_STR validator
    uint8_t band;        // K_BAND: band index
    uint16_t offset;     // field offset in settings_t
    uint16_t size;       // field size
    float min, max;      // K_INT / K_FLOAT range; values outside are clamped
    const char *const *names;  // K_ENUM names in value order
    uint8_t name_count;
    const char *section; // comment written before this key in the file
} key_desc_t;

static const char *const k_modes[] = {"wired", "bluetooth", "wifi"};
static const char *const k_repeat[] = {"off", "all", "one"};
static const char *const k_rg_modes[] = {"off", "track", "album", "auto"};
static const char *const k_themes[] = {"dark", "light", "contrast"};
static const char *const k_langs[] = {"ru", "en"};
static const char *const k_wheel_roles[] = {"volume", "seek"};

#define FIELD(f) (uint16_t) offsetof(settings_t, f), (uint16_t)sizeof(((settings_t *)0)->f)
#define E_BOOL(k, f, sec) {k, K_BOOL, V_NONE, 0, FIELD(f), 0.0f, 1.0f, NULL, 0, sec}
#define E_INT(k, f, lo, hi, sec) {k, K_INT, V_NONE, 0, FIELD(f), lo, hi, NULL, 0, sec}
#define E_FLOAT(k, f, lo, hi, sec) {k, K_FLOAT, V_NONE, 0, FIELD(f), lo, hi, NULL, 0, sec}
#define E_STR(k, f, chk, sec) {k, K_STR, chk, 0, FIELD(f), 0.0f, 0.0f, NULL, 0, sec}
#define E_ENUM(k, f, n, sec) {k, K_ENUM, V_NONE, 0, FIELD(f), 0.0f, 0.0f, n, (uint8_t)CORE_ARRAY_SIZE(n), sec}
#define E_BAND(k, i) {k, K_BAND, V_NONE, i, FIELD(dsp.eq.bands), 0.0f, 0.0f, NULL, 0, NULL}

static const key_desc_t k_keys[] = {
    E_INT("version", version, 0.0f, 1000000.0f, NULL),

    E_ENUM("mode", mode, k_modes, "Output"),
    E_FLOAT("volume_db", volume_db, -96.0f, 0.0f, NULL),
    E_FLOAT("volume_max_db", volume_max_db, -60.0f, 0.0f, NULL),
    E_FLOAT("volume_start_max_db", volume_start_max_db, -96.0f, 0.0f, NULL),
    E_BOOL("gapless", gapless, NULL),
    E_BOOL("resume_on_start", resume_on_start, NULL),
    E_BOOL("shuffle", shuffle, NULL),
    E_ENUM("repeat", repeat, k_repeat, NULL),

    E_BOOL("dsp.eq_enabled", dsp.eq_enabled, "Sound. EQ bands use the AutoEQ filter syntax"),
    E_STR("dsp.eq.name", dsp.eq.name, V_NONE, NULL),
    E_FLOAT("dsp.eq.preamp_db", dsp.eq.preamp_db, PEQ_PREAMP_MIN, PEQ_PREAMP_MAX, NULL),
    E_BAND("dsp.eq.band1", 0),
    E_BAND("dsp.eq.band2", 1),
    E_BAND("dsp.eq.band3", 2),
    E_BAND("dsp.eq.band4", 3),
    E_BAND("dsp.eq.band5", 4),
    E_BAND("dsp.eq.band6", 5),
    E_BAND("dsp.eq.band7", 6),
    E_BAND("dsp.eq.band8", 7),
    E_BAND("dsp.eq.band9", 8),
    E_BAND("dsp.eq.band10", 9),
    E_ENUM("dsp.rg_mode", dsp.rg_mode, k_rg_modes, NULL),
    E_FLOAT("dsp.rg_preamp_db", dsp.rg_preamp_db, -30.0f, 30.0f, NULL),
    E_FLOAT("dsp.rg_fallback_db", dsp.rg_fallback_db, -30.0f, 30.0f, NULL),
    E_BOOL("dsp.rg_prevent_clip", dsp.rg_prevent_clip, NULL),
    E_BOOL("dsp.crossfeed_enabled", dsp.crossfeed_enabled, NULL),
    E_INT("dsp.crossfeed_fcut_hz", dsp.crossfeed_fcut_hz, 300.0f, 2000.0f, NULL),
    E_FLOAT("dsp.crossfeed_level_db", dsp.crossfeed_level_db, 1.0f, 15.0f, NULL),
    E_BOOL("dsp.sw_volume", dsp.sw_volume, NULL),
    E_FLOAT("dsp.volume_db", dsp.volume_db, -127.0f, 0.0f, NULL),
    E_BOOL("dsp.limiter_enabled", dsp.limiter_enabled, NULL),
    {"dsp.out_bits", K_OUTBITS, V_NONE, 0, FIELD(dsp.out_bits), 16.0f, 32.0f, NULL, 0, NULL},
    E_STR("eq_preset_file", eq_preset_file, V_NONE, NULL),

    E_STR("bt_last_device", bt_last_device, V_MAC, "Bluetooth"),
    E_STR("bt_last_name", bt_last_name, V_NONE, NULL),
    E_BOOL("bt_sbc_xq", bt_sbc_xq, NULL),
    E_BOOL("bt_auto_reconnect", bt_auto_reconnect, NULL),

    E_STR("wifi_ssid", wifi_ssid, V_NONE, "Wi-Fi"),
    E_STR("wifi_pass", wifi_pass, V_NONE, NULL),
    E_BOOL("wifi_ap_mode", wifi_ap_mode, NULL),
    E_STR("device_name", device_name, V_HOSTNAME, NULL),

    E_INT("brightness", brightness, 1.0f, 100.0f, "Display and controls"),
    E_BOOL("auto_brightness", auto_brightness, NULL),
    E_INT("screen_timeout_s", screen_timeout_s, 0.0f, 3600.0f, NULL),
    E_ENUM("theme", theme, k_themes, NULL),
    E_ENUM("lang", lang, k_langs, NULL),
    E_BOOL("wheel_reverse", wheel_reverse, NULL),
    E_ENUM("wheel_role", wheel_role, k_wheel_roles, NULL),
    E_BOOL("hold_allows_volume", hold_allows_volume, NULL),
    E_BOOL("headset_buttons", headset_buttons, NULL),
    E_INT("sleep_timer_default_min", sleep_timer_default_min, 0.0f, 600.0f, NULL),

    E_INT("auto_off_min", auto_off_min, 0.0f, 600.0f, "System"),
    E_BOOL("scrobble_log", scrobble_log, NULL),
    E_BOOL("library_ignore_articles", library_ignore_articles, NULL),
    E_BOOL("first_boot_done", first_boot_done, NULL),
};

// An unused band slot (bands are numbered, so gaps are filled with this).
static const peq_band_t k_band_placeholder = {PEQ_PEAK, 1000.0f, 0.0f, 1.0f, false};

// ---------------------------------------------------------------- defaults ----
void settings_defaults(settings_t *s) {
    if (!s) return;
    memset(s, 0, sizeof *s);
    s->version = SETTINGS_VERSION;
    s->mode = OUTPUT_MODE_WIRED;
    s->volume_db = -20.0f;
    s->volume_max_db = -6.0f;
    s->volume_start_max_db = -20.0f;
    s->gapless = true;
    s->resume_on_start = true;
    s->shuffle = false;
    s->repeat = REPEAT_OFF;
    dsp_config_defaults(&s->dsp);  // EQ off (Flat), ReplayGain off, crossfeed off
    s->eq_preset_file[0] = 0;
    s->bt_sbc_xq = true;
    s->bt_auto_reconnect = true;
    s->wifi_ap_mode = true;
    core_strlcpy(s->device_name, "player", sizeof s->device_name);
    s->brightness = 60;
    s->auto_brightness = true;
    s->screen_timeout_s = 15;
    s->theme = THEME_DARK;
    s->lang = LANG_RU;
    s->wheel_reverse = false;
    s->wheel_role = WHEEL_ROLE_VOLUME;
    s->hold_allows_volume = false;  // a locked player in a pocket must not get louder
    s->headset_buttons = true;
    s->sleep_timer_default_min = 30;
    s->auto_off_min = 20;
    s->scrobble_log = true;
    s->library_ignore_articles = false;
    s->first_boot_done = false;
}

// ------------------------------------------------------------ text helpers ----
static char lower(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c; }
static bool is_blank(char c) { return c == ' ' || c == '\t'; }

static bool eq_ci(const char *a, const char *b) {
    for (; *a && *b; a++, b++) {
        if (lower(*a) != lower(*b)) return false;
    }
    return *a == *b;
}

static char *trim(char *s) {
    while (is_blank(*s)) s++;
    size_t n = strlen(s);
    while (n && is_blank(s[n - 1])) s[--n] = 0;
    return s;
}

// Copy value without surrounding blanks into buf.
static bool trimmed_copy(const char *v, char *buf, size_t size) {
    while (is_blank(*v)) v++;
    size_t n = strlen(v);
    while (n && is_blank(v[n - 1])) n--;
    if (n >= size) return false;
    memcpy(buf, v, n);
    buf[n] = 0;
    return true;
}

static bool valid_key(const char *k) {
    size_t n = 0;
    for (; k[n]; n++) {
        const char c = k[n];
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' ||
                        c == '.' || c == '-';
        if (!ok) return false;
    }
    return n > 0 && n < KEY_MAX;
}

// After a number: optional blanks and a unit word ("dB", "Hz", "s", "%"), then the end.
static bool tail_ok(const char *p) {
    while (is_blank(*p)) p++;
    while ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || *p == '%') p++;
    while (is_blank(*p)) p++;
    return *p == 0;
}

static bool parse_int(const char *v, int64_t *out) {
    while (is_blank(*v)) v++;
    bool neg = false;
    if (*v == '+' || *v == '-') {
        neg = *v == '-';
        v++;
    }
    if (!(*v >= '0' && *v <= '9')) return false;
    int64_t x = 0;
    while (*v >= '0' && *v <= '9') {
        if (x < 1000000000000LL) x = x * 10 + (*v - '0');
        v++;
    }
    if (!tail_ok(v)) return false;
    *out = neg ? -x : x;
    return true;
}

static bool parse_float(const char *v, float *out) {
    float x;
    if (!dsp_text_parse_float(&v, &x) || !tail_ok(v)) return false;
    *out = x;
    return true;
}

static bool parse_bool(const char *v, bool *out) {
    char buf[8];
    if (!trimmed_copy(v, buf, sizeof buf)) return false;
    if (eq_ci(buf, "on") || eq_ci(buf, "true") || eq_ci(buf, "yes") || eq_ci(buf, "1")) {
        *out = true;
        return true;
    }
    if (eq_ci(buf, "off") || eq_ci(buf, "false") || eq_ci(buf, "no") || eq_ci(buf, "0")) {
        *out = false;
        return true;
    }
    return false;
}

static int hex_val(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    c = lower(c);
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

// "" or six hex pairs separated by ':' or '-'; normalised to "aa:bb:cc:dd:ee:ff".
static bool normalize_mac(const char *v, char *out, size_t size) {
    if (size < 18) return false;
    if (!*v) {
        out[0] = 0;
        return true;
    }
    if (strlen(v) != 17) return false;
    for (int i = 0; i < 6; i++) {
        const char *p = v + i * 3;
        if (hex_val(p[0]) < 0 || hex_val(p[1]) < 0) return false;
        if (i < 5 && p[2] != ':' && p[2] != '-') return false;
        out[i * 3] = lower(p[0]);
        out[i * 3 + 1] = lower(p[1]);
        if (i < 5) out[i * 3 + 2] = ':';
    }
    out[17] = 0;
    return true;
}

// mDNS host label: letters, digits and '-', not at the ends.
static bool valid_hostname(const char *v) {
    size_t n = strlen(v);
    if (n == 0 || n > 31 || v[0] == '-' || v[n - 1] == '-') return false;
    for (size_t i = 0; i < n; i++) {
        const char c = v[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-')) return false;
    }
    return true;
}

// --------------------------------------------------------------- field I/O ----
static void *field_ptr(settings_t *s, const key_desc_t *kd) { return (uint8_t *)s + kd->offset; }
static const void *field_cptr(const settings_t *s, const key_desc_t *kd) { return (const uint8_t *)s + kd->offset; }

static uint32_t read_uint(const void *p, size_t size) {
    switch (size) {
    case 1: {
        uint8_t v;
        memcpy(&v, p, 1);
        return v;
    }
    case 2: {
        uint16_t v;
        memcpy(&v, p, 2);
        return v;
    }
    default: {
        uint32_t v;
        memcpy(&v, p, 4);
        return v;
    }
    }
}

static void write_uint(void *p, size_t size, uint32_t v) {
    switch (size) {
    case 1: {
        const uint8_t x = (uint8_t)v;
        memcpy(p, &x, 1);
        break;
    }
    case 2: {
        const uint16_t x = (uint16_t)v;
        memcpy(p, &x, 2);
        break;
    }
    default: memcpy(p, &v, 4); break;
    }
}

static uint32_t band_count(const settings_t *s) {
    return s->dsp.eq.band_count <= DSP_MAX_BANDS ? s->dsp.eq.band_count : DSP_MAX_BANDS;
}

static bool band_is_placeholder(const peq_band_t *b) {
    return b->type == k_band_placeholder.type && b->freq_hz == k_band_placeholder.freq_hz &&
           b->gain_db == k_band_placeholder.gain_db && b->q == k_band_placeholder.q && !b->enabled;
}

static int set_value(settings_t *s, const key_desc_t *kd, const char *value) {
    void *p = field_ptr(s, kd);
    switch (kd->kind) {
    case K_BOOL: {
        bool b;
        if (!parse_bool(value, &b)) return CORE_EINVAL;
        *(bool *)p = b;
        return CORE_OK;
    }
    case K_INT: {
        int64_t x;
        if (!parse_int(value, &x)) return CORE_EINVAL;
        if (x < (int64_t)kd->min) x = (int64_t)kd->min;
        if (x > (int64_t)kd->max) x = (int64_t)kd->max;
        write_uint(p, kd->size, (uint32_t)x);
        return CORE_OK;
    }
    case K_FLOAT: {
        float x;
        if (!parse_float(value, &x)) return CORE_EINVAL;
        x = CORE_CLAMP(x, kd->min, kd->max);
        memcpy(p, &x, sizeof x);
        return CORE_OK;
    }
    case K_OUTBITS: {
        int64_t x;
        if (!parse_int(value, &x) || (x != 16 && x != 24 && x != 32)) return CORE_EINVAL;
        *(uint8_t *)p = (uint8_t)x;
        return CORE_OK;
    }
    case K_ENUM: {
        char buf[24];
        if (!trimmed_copy(value, buf, sizeof buf)) return CORE_EINVAL;
        for (uint32_t i = 0; i < kd->name_count; i++) {
            if (eq_ci(buf, kd->names[i])) {
                write_uint(p, kd->size, i);
                return CORE_OK;
            }
        }
        int64_t x;  // numeric form, as a fallback for hand-edited files
        if (parse_int(buf, &x) && x >= 0 && x < kd->name_count) {
            write_uint(p, kd->size, (uint32_t)x);
            return CORE_OK;
        }
        return CORE_EINVAL;
    }
    case K_STR: {
        const size_t n = strlen(value);
        if (n >= kd->size) return CORE_EINVAL;
        for (size_t i = 0; i < n; i++) {
            const unsigned char c = (unsigned char)value[i];
            if (c < 0x20 || c == 0x7F) return CORE_EINVAL;  // the file is line based
        }
        if (kd->check == V_MAC) {
            char mac[18];
            if (!normalize_mac(value, mac, sizeof mac)) return CORE_EINVAL;
            core_strlcpy((char *)p, mac, kd->size);
            return CORE_OK;
        }
        if (kd->check == V_HOSTNAME && !valid_hostname(value)) return CORE_EINVAL;
        memcpy(p, value, n + 1);
        return CORE_OK;
    }
    case K_BAND: {
        eq_preset_t *eq = &s->dsp.eq;
        if (eq->band_count > DSP_MAX_BANDS) eq->band_count = DSP_MAX_BANDS;
        const uint32_t idx = kd->band;
        const char *v = value;
        while (is_blank(*v)) v++;
        if (*v == 0) {  // empty value removes the band
            if (idx < eq->band_count) {
                eq->bands[idx] = k_band_placeholder;
                while (eq->band_count && band_is_placeholder(&eq->bands[eq->band_count - 1])) eq->band_count--;
            }
            return CORE_OK;
        }
        peq_band_t b;
        if (peq_band_parse(v, &b) != CORE_OK) return CORE_EINVAL;
        for (uint32_t i = eq->band_count; i < idx; i++) eq->bands[i] = k_band_placeholder;
        if (idx >= eq->band_count) eq->band_count = (uint8_t)(idx + 1);
        eq->bands[idx] = b;
        return CORE_OK;
    }
    default: return CORE_EINVAL;
    }
}

static int format_value(const settings_t *s, const key_desc_t *kd, char *out, size_t size) {
    const void *p = field_cptr(s, kd);
    int n;
    switch (kd->kind) {
    case K_BOOL: n = snprintf(out, size, "%s", *(const bool *)p ? "on" : "off"); break;
    case K_INT: n = snprintf(out, size, "%lu", (unsigned long)read_uint(p, kd->size)); break;
    case K_OUTBITS: n = snprintf(out, size, "%u", (unsigned)*(const uint8_t *)p); break;
    case K_FLOAT: {
        float x;
        memcpy(&x, p, sizeof x);
        return dsp_text_format_float(out, size, x, 1, 2) < 0 ? CORE_EINVAL : CORE_OK;
    }
    case K_ENUM: {
        const uint32_t v = read_uint(p, kd->size);
        if (v < kd->name_count) {
            n = snprintf(out, size, "%s", kd->names[v]);
        } else {
            n = snprintf(out, size, "%lu", (unsigned long)v);
        }
        break;
    }
    case K_STR: {
        const char *str = (const char *)p;
        const size_t len = strnlen(str, kd->size);
        if (len >= size) {
            if (size) out[0] = 0;
            return CORE_EINVAL;
        }
        memcpy(out, str, len);
        out[len] = 0;
        return CORE_OK;
    }
    case K_BAND:
        if (kd->band >= band_count(s)) {
            n = snprintf(out, size, "%s", "");
            break;
        }
        return peq_band_format(&s->dsp.eq.bands[kd->band], out, size) < 0 ? CORE_EINVAL : CORE_OK;
    default: return CORE_EINVAL;
    }
    if (n < 0 || (size_t)n >= size) {
        if (size) out[0] = 0;
        return CORE_EINVAL;
    }
    return CORE_OK;
}

static const key_desc_t *find_key(const char *key) {
    for (size_t i = 0; i < CORE_ARRAY_SIZE(k_keys); i++) {
        if (strcmp(k_keys[i].key, key) == 0) return &k_keys[i];
    }
    return NULL;
}

// ------------------------------------------------------------------ public ----
int settings_get_string(const settings_t *s, const char *key, char *out, size_t out_size) {
    if (!s || !key || !out || out_size == 0) return CORE_EINVAL;
    out[0] = 0;
    const key_desc_t *kd = find_key(key);
    if (!kd) return CORE_ENOTFOUND;
    return format_value(s, kd, out, out_size);
}

int settings_set_string(settings_t *s, const char *key, const char *value) {
    if (!s || !key || !value) return CORE_EINVAL;
    const key_desc_t *kd = find_key(key);
    if (!kd) return CORE_ENOTFOUND;
    return set_value(s, kd, value);
}

const char *settings_key_at(uint32_t index) { return index < CORE_ARRAY_SIZE(k_keys) ? k_keys[index].key : NULL; }

// -------------------------------------------------------------------- file ----
// Read one line (without the terminator) into buf. Returns false at end of file.
// *bad is set for lines longer than the buffer or containing NUL bytes.
static bool read_line(FILE *f, char *buf, size_t cap, bool *bad) {
    size_t n = 0;
    bool any = false;
    int c;
    *bad = false;
    while ((c = fgetc(f)) != EOF) {
        any = true;
        if (c == '\n' || c == '\r') break;  // "\r\n" yields an empty extra line, which is skipped
        if (c == 0) {
            *bad = true;
        } else if (n + 1 < cap) {
            buf[n++] = (char)c;
        } else {
            *bad = true;
        }
    }
    buf[n] = 0;
    return any;
}

// Split "key = value" in place. Returns false for lines that carry no key.
static bool split_line(char *line, char **key, char **value) {
    char *p = trim(line);
    if (!*p || *p == '#' || *p == ';' || *p == '[') return false;
    char *eq = strchr(p, '=');
    if (!eq) return false;
    *eq = 0;
    *key = trim(p);
    *value = trim(eq + 1);
    return true;
}

static bool is_comment_or_blank(const char *line) {
    while (is_blank(*line)) line++;
    return !*line || *line == '#' || *line == ';' || *line == '[';
}

static void unquote(char *v) {
    const size_t n = strlen(v);
    if (n >= 2 && v[0] == '"' && v[n - 1] == '"') {
        memmove(v, v + 1, n - 2);
        v[n - 2] = 0;
    }
}

static bool needs_quotes(const char *v) {
    const size_t n = strlen(v);
    return n > 0 && (is_blank(v[0]) || is_blank(v[n - 1]) || v[0] == '"');
}

// Opens path, else its .tmp (an interrupted save). *missing: neither exists (ENOENT); any
// other failure (EIO, ENFILE, ENOMEM) means the file is there but unreadable right now.
static FILE *open_existing(const char *path, const char *tmp, bool *from_tmp, bool *missing) {
    *from_tmp = false;
    errno = 0;
    FILE *f = fopen(path, "rb");
    bool gone = !f && errno == ENOENT;
    if (!f && tmp) {
        errno = 0;
        f = fopen(tmp, "rb");
        *from_tmp = f != NULL;
        gone = gone && !f && errno == ENOENT;
    }
    *missing = !f && gone;
    return f;
}

static bool tmp_path(const char *path, char *out, size_t size) {
    const int n = snprintf(out, size, "%s.tmp", path);
    return n > 0 && (size_t)n < size;
}

int settings_load(settings_t *s, const char *path) {
    if (!s) return CORE_EINVAL;
    settings_defaults(s);
    if (!path || !*path) return CORE_EINVAL;
    char tmp[CORE_PATH_MAX + 8];
    bool from_tmp, missing;
    FILE *f = open_existing(path, tmp_path(path, tmp, sizeof tmp) ? tmp : NULL, &from_tmp, &missing);
    if (!f) {
        // Only a missing file means "first boot": a card error must not let the caller
        // replace the user's settings with defaults.
        if (!missing) CORE_LOGE(TAG, "%s: exists but cannot be read now", path);
        return missing ? CORE_ENOTFOUND : CORE_EIO;
    }
    if (from_tmp) CORE_LOGW(TAG, "%s missing, reading %s (interrupted save)", path, tmp);

    char line[LINE_MAX_LEN];
    bool bad;
    unsigned lineno = 0, garbage = 0, bad_values = 0;
    while (read_line(f, line, sizeof line, &bad)) {
        lineno++;
        char *p = line;
        if (lineno == 1 && (unsigned char)p[0] == 0xEF && (unsigned char)p[1] == 0xBB && (unsigned char)p[2] == 0xBF) {
            p += 3;  // UTF-8 byte order mark
        }
        if (bad) {
            garbage++;
            continue;
        }
        if (is_comment_or_blank(p)) continue;
        char *key, *value;
        if (!split_line(p, &key, &value) || !valid_key(key)) {
            garbage++;
            continue;
        }
        const key_desc_t *kd = find_key(key);
        if (!kd) continue;  // unknown key: settings_save copies it over
        if (kd->kind == K_STR) unquote(value);
        if (set_value(s, kd, value) != CORE_OK) {
            bad_values++;
            CORE_LOGD(TAG, "line %u: invalid value for %s, default kept", lineno, key);
        }
    }
    const int rc = ferror(f) ? CORE_EIO : CORE_OK;
    fclose(f);
    if (garbage) CORE_LOGW(TAG, "%s: %u unreadable line(s) skipped", path, garbage);
    if (bad_values) CORE_LOGW(TAG, "%s: %u invalid value(s) replaced by defaults", path, bad_values);
    if (rc != CORE_OK) CORE_LOGE(TAG, "%s: read error", path);
    return rc;
}

static bool write_known(FILE *f, const settings_t *s) {
    if (fputs("# esp32-music-player settings: one \"key = value\" per line.\n", f) < 0) return false;
    for (size_t i = 0; i < CORE_ARRAY_SIZE(k_keys); i++) {
        const key_desc_t *kd = &k_keys[i];
        if (kd->kind == K_BAND && kd->band >= band_count(s)) continue;
        if (kd->section && fprintf(f, "\n# %s\n", kd->section) < 0) return false;
        char val[VALUE_MAX];
        if (strcmp(kd->key, "version") == 0) {
            snprintf(val, sizeof val, "%lu", (unsigned long)SETTINGS_VERSION);  // the format this code writes
        } else if (format_value(s, kd, val, sizeof val) != CORE_OK) {
            CORE_LOGW(TAG, "cannot format %s, skipped", kd->key);
            continue;
        }
        const bool quote = kd->kind == K_STR && needs_quotes(val);
        const char *fmt = quote ? "%s = \"%s\"\n" : (val[0] ? "%s = %s\n" : "%s =%s\n");
        if (fprintf(f, fmt, kd->key, val) < 0) return false;
    }
    return true;
}

// Copy lines with keys unknown to this firmware from the previous file.
static bool write_unknown(FILE *out, const char *path) {
    bool from_tmp, missing;
    FILE *old = open_existing(path, NULL, &from_tmp, &missing);
    if (!old) return missing;  // unreadable: fail the save rather than drop the unknown keys
    char line[LINE_MAX_LEN], copy[LINE_MAX_LEN];
    bool bad, header = false, ok = true;
    while (ok && read_line(old, line, sizeof line, &bad)) {
        if (bad || is_comment_or_blank(line)) continue;
        memcpy(copy, line, sizeof line);
        char *key, *value;
        if (!split_line(copy, &key, &value) || !valid_key(key) || find_key(key)) continue;
        if (!header) {
            ok = fputs("\n# Kept from the previous file (keys unknown to this firmware)\n", out) >= 0;
            header = true;
        }
        if (ok) ok = fprintf(out, "%s = %s\n", key, value) >= 0;
    }
    if (ferror(old)) ok = false;
    fclose(old);
    return ok;
}

int settings_save(const settings_t *s, const char *path) {
    if (!s || !path || !*path) return CORE_EINVAL;
    char tmp[CORE_PATH_MAX + 8];
    if (!tmp_path(path, tmp, sizeof tmp)) return CORE_EINVAL;
    // An earlier save lost power between remove and rename: the .tmp is the newest
    // complete file. Put it in place first so its unknown keys are carried over.
    {
        FILE *probe = fopen(path, "rb");
        if (probe) {
            fclose(probe);
        } else {
            rename(tmp, path);
        }
    }
    FILE *f = fopen(tmp, "wb");
    if (!f) {
        CORE_LOGE(TAG, "cannot create %s", tmp);
        return CORE_EIO;
    }
    bool ok = write_known(f, s) && write_unknown(f, path);
    if (ferror(f)) ok = false;
    if (fclose(f) != 0) ok = false;
    if (!ok) {
        CORE_LOGE(TAG, "write failed: %s", tmp);
        remove(tmp);
        return CORE_EIO;
    }
    remove(path);  // FAT cannot rename over an existing file
    if (rename(tmp, path) != 0) {
        CORE_LOGE(TAG, "cannot rename %s", tmp);
        return CORE_EIO;
    }
    return CORE_OK;
}
