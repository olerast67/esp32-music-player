// SPDX-License-Identifier: Apache-2.0
// Settings and EQ-preset logic of the web API, kept free of ESP-IDF so it is tested on
// the PC against the real settings module and AutoEQ parser (test_host/).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/dsp.h"
#include "core/settings.h"

#ifdef __cplusplus
extern "C" {
#endif

#define NET_SETTINGS_REJECTED_POOL 1024
#define NET_EQ_FILE_MAX 65536

typedef struct {
    uint32_t applied;                          // keys that changed the settings copy
    char rejected[NET_SETTINGS_REJECTED_POOL]; // NUL-separated key names
    size_t rejected_len;
    uint32_t rejected_count;
    bool rejected_overflow;                    // more rejected keys than fit the pool
} net_settings_result_t;

// Apply a flat JSON object {"key": "value", ...} to s (normally a copy that the caller
// commits only on CORE_OK). Strings, numbers and booleans (-> "on"/"off") are accepted;
// unknown keys, "version", null/object/array values and values the settings module
// refuses are rejected. wifi_pass: "" means unchanged, otherwise a WPA2 passphrase.
// eq_preset_file: "" unlinks the file, otherwise an API path ("/.player/eq/x.txt") or a
// file-system path below music_root naming a readable AutoEQ file; its bands are loaded
// into s->dsp.eq and the stored value is the file-system path.
// json is decoded in place. Returns CORE_OK or CORE_ECORRUPT (not a flat JSON object).
int net_settings_apply_json(settings_t *s, char *json, size_t len, const char *music_root,
                            net_settings_result_t *res);

// Text of one key for GET /api/settings: wifi_pass is always "", eq_preset_file is shown
// as an API path. Returns the settings_get_string() result.
int net_settings_get_value(const settings_t *s, const char *key, const char *music_root, char *out, size_t size);

// Did anything that needs a Wi-Fi restart change (ssid, password, mode, device name)?
bool net_settings_wifi_changed(const settings_t *before, const settings_t *after);

// Read and parse an AutoEQ file (<= NET_EQ_FILE_MAX bytes); the preset is named after the
// file without ".txt". CORE_ECORRUPT when it holds no filter.
int net_eq_load_file(const char *abs, eq_preset_t *out);

// Preset selected in the settings: the AutoEQ file name without ".txt", or the built-in
// preset name when no file is linked. "" when neither.
void net_eq_active_name(const settings_t *s, char *out, size_t size);

// Where the selected preset comes from (GET /api/eq "source"): "file" (eq_preset_file is
// linked), "builtin" (the preset name is one of eq_builtin_get()) or "custom" (bands set
// through the settings keys, or a linked file that was deleted: its bands stay loaded).
const char *net_eq_source(const settings_t *s);

typedef enum {
    NET_EQ_FROM_ANY = 0,   // the AutoEQ file <eq_dir>/<name>.txt, else the built-in preset
    NET_EQ_FROM_FILE,
    NET_EQ_FROM_BUILTIN,
} net_eq_from_t;

// Select a preset for PUT /api/eq: load its bands into s->dsp.eq and set eq_preset_file to
// the file (or "" for a built-in preset). s->dsp.eq_enabled is not touched. eq_dir is the
// file-system folder of the presets ("/sdcard/.player/eq"). On failure s is unchanged.
// Returns CORE_OK, CORE_EINVAL (bad name), CORE_ENOTFOUND, CORE_ECORRUPT (the file holds
// no filter), NET_ETOOLONG (path does not fit eq_preset_file) or CORE_EIO.
int net_eq_select(settings_t *s, const char *eq_dir, const char *name, net_eq_from_t from);

#ifdef __cplusplus
}
#endif
