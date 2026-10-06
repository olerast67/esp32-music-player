// SPDX-License-Identifier: Apache-2.0
// User settings. Stored as a readable "key = value" text file on the SD card
// (<state_dir>/settings.ini): nothing is written to the internal flash during
// playback (PSRAM is unavailable while flash is written). Unknown keys are kept
// when saving, so newer firmware settings survive a downgrade.
#pragma once

#include "core/dsp.h"
#include "core/player.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum { OUTPUT_MODE_WIRED = 0, OUTPUT_MODE_BLUETOOTH, OUTPUT_MODE_WIFI } output_mode_t;
typedef enum { THEME_DARK = 0, THEME_LIGHT, THEME_CONTRAST } ui_theme_t;
typedef enum { LANG_RU = 0, LANG_EN } ui_lang_t;
typedef enum { WHEEL_ROLE_VOLUME = 0, WHEEL_ROLE_SEEK } wheel_now_playing_role_t;

#define SETTINGS_EQ_NAME_MAX DSP_PRESET_NAME_MAX

typedef struct {
    uint32_t version;

    // output
    output_mode_t mode;
    float volume_db;               // last volume, restored on boot
    float volume_max_db;           // hearing limit, default -6 dB
    float volume_start_max_db;     // volume at start never exceeds this (default -20 dB)
    bool gapless;
    bool resume_on_start;
    bool shuffle;
    repeat_mode_t repeat;

    // sound
    dsp_config_t dsp;
    char eq_preset_file[CORE_PATH_MAX];  // AutoEQ file on the card, "" = built-in/custom

    // bluetooth
    char bt_last_device[18];       // "aa:bb:cc:dd:ee:ff"
    char bt_last_name[64];
    bool bt_sbc_xq;                // allow SBC-XQ (dual channel, high bitpool)
    bool bt_auto_reconnect;

    // wi-fi
    char wifi_ssid[33];
    char wifi_pass[65];
    bool wifi_ap_mode;             // true: own access point, false: join wifi_ssid
    char device_name[32];          // mDNS name, default "player"

    // display & controls
    uint8_t brightness;            // 1..100
    bool auto_brightness;
    uint16_t screen_timeout_s;     // 0 = never
    ui_theme_t theme;
    ui_lang_t lang;
    bool wheel_reverse;
    wheel_now_playing_role_t wheel_role;
    bool hold_allows_volume;
    bool headset_buttons;
    uint16_t sleep_timer_default_min;

    // system
    uint16_t auto_off_min;         // power off after pause/stop, 0 = never
    bool scrobble_log;
    bool library_ignore_articles;
    bool first_boot_done;
} settings_t;

void settings_defaults(settings_t *s);
// Load from file; missing keys get defaults. Returns CORE_OK; CORE_ENOTFOUND only when
// neither the file nor its .tmp exists (s holds defaults: a first boot); CORE_EIO when it
// exists but could not be read completely (card error, no free file handle). After
// CORE_EIO s holds the defaults plus what was read: retry later, never save s over the file.
int settings_load(settings_t *s, const char *path);
// Save atomically (write tmp + rename). Preserves unknown keys of the file it replaces;
// fails (CORE_EIO, file untouched) when that file exists but cannot be read.
int settings_save(const settings_t *s, const char *path);

// Generic key access for the web interface: "dsp.eq_enabled", "brightness", ...
// Values use the same text form as the file. Return CORE_OK or CORE_ENOTFOUND/EINVAL.
int settings_get_string(const settings_t *s, const char *key, char *out, size_t out_size);
int settings_set_string(settings_t *s, const char *key, const char *value);
// Iterate keys for export (index 0..n-1). Returns NULL past the end.
const char *settings_key_at(uint32_t index);

#ifdef __cplusplus
}
#endif
