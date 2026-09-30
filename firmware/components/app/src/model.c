// SPDX-License-Identifier: Apache-2.0
// The ui_model_t the UI talks to (ui/ui_model.h) and the net_config_t of the web interface
// (net.h), backed by the player session, the output modes and the hmi/storage services.
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "app_logic.h"
#include "app_priv.h"
#include "audio_out.h"
#include "core/collate.h"
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_idf_version.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "hmi.h"
#include "net.h"

static const char *TAG = "model";

#define LICENSES_NAME "LICENSES.txt"
#define TEXT_DEFAULT_MAX (64u * 1024u)
#define TEXT_HARD_MAX (512u * 1024u)

// Generated at build time from NOTICE and LICENSES/*.txt (components/app/CMakeLists.txt).
extern const char k_licenses_start[] asm("_binary_licenses_txt_start");
extern const char k_licenses_end[] asm("_binary_licenses_txt_end");

static volatile bool s_efuse_pending;

bool app_efuse_pending(void) { return s_efuse_pending; }
void app_efuse_set_pending(bool pending) { s_efuse_pending = pending; }

// ------------------------------------------------------------------ helpers ----

static char *text_alloc(size_t n) {
    char *p = heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!p) p = malloc(n);
    return p;  // the UI releases it with free()
}

static char *licenses_text(size_t max_len) {
    size_t len = (size_t)(k_licenses_end - k_licenses_start);
    len = strnlen(k_licenses_start, len);
    if (len > max_len) len = max_len;
    char *t = text_alloc(len + 1);
    if (!t) return NULL;
    memcpy(t, k_licenses_start, len);
    t[app_utf8_complete_len(t, len)] = '\0';
    return t;
}

// ------------------------------------------------------------------ player / library ----

static player_t *m_player(void) { return app_player(); }
static library_t *m_library(void) { return app_library(); }
static void m_library_rescan(bool full) { app_rescan(full); }
static settings_t *m_settings(void) { return app_settings(); }
static void m_settings_changed(void) { app_settings_changed(); }

static void m_set_mode(output_mode_t mode) {
    settings_t *s = app_settings();
    if (mode > OUTPUT_MODE_WIFI) return;
    if (s->mode != mode) {
        s->mode = mode;
        app_settings_changed();  // also requests the switch
    } else {
        mode_request(mode);
    }
}

// ------------------------------------------------------------------ bluetooth ----

static void m_bt_status(bt_status_t *out) {
    if (!out) return;
    memset(out, 0, sizeof *out);
    out->state = BT_STATE_OFF;
    if (!mode_bt_try_lock()) {
        if (mode_busy() && app_settings()->mode == OUTPUT_MODE_BLUETOOTH) out->state = BT_STATE_CONNECTING;
        return;
    }
    bt_audio_status(out);
    mode_bt_unlock();
}

static void m_bt_scan(bool start) {
    if (!mode_bt_try_lock()) return;
    bt_audio_scan(start);
    mode_bt_unlock();
}

static uint32_t m_bt_devices(bt_device_t *out, uint32_t max) {
    if (!mode_bt_try_lock()) return 0;
    uint32_t n = bt_audio_devices(out, max);
    mode_bt_unlock();
    return n;
}

static void m_bt_connect(const char *addr) {
    if (!mode_bt_try_lock()) return;
    bt_audio_connect(addr);
    mode_bt_unlock();
}

static void m_bt_disconnect(void) {
    if (!mode_bt_try_lock()) return;
    bt_audio_disconnect();
    mode_bt_unlock();
}

static void m_bt_forget(const char *addr) {
    if (!addr) return;
    if (mode_bt_try_lock()) {
        bt_audio_forget(addr);
        mode_bt_unlock();
    }
    settings_t *s = app_settings();
    if (strcmp(s->bt_last_device, addr) == 0) {
        s->bt_last_device[0] = '\0';
        s->bt_last_name[0] = '\0';
        app_settings_changed();
    }
}

// ------------------------------------------------------------------ system ----

static void m_wifi_status(wifi_status_t *out) {
    if (!out) return;
    net_status(out);
}

static void m_battery(battery_status_t *out) {
    if (out) battery_get(out);
}

static void m_storage(storage_status_t *out) { storage_status(out); }

static void m_system_info(system_info_t *out) {
    if (!out) return;
    memset(out, 0, sizeof *out);
    const esp_app_desc_t *d = esp_app_get_description();
    core_strlcpy(out->firmware_version, d ? d->version : "?", sizeof out->firmware_version);
    core_strlcpy(out->board_name, app_board()->name, sizeof out->board_name);
    core_strlcpy(out->dac_name, mode_dac_name(), sizeof out->dac_name);
    core_strlcpy(out->idf_version, esp_get_idf_version(), sizeof out->idf_version);
    out->free_internal = (uint32_t)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    out->min_free_internal = (uint32_t)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    out->free_psram = (uint32_t)heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    out->uptime_s = (uint32_t)(esp_timer_get_time() / 1000000);
}

static void m_set_backlight(uint8_t percent) { display_set_backlight(percent); }

static int m_format_card(void) { return storage_format(); }

static void m_power_off(void) { app_power_off(false); }

static void m_reboot(void) { app_reboot(); }

// Licenses come from the firmware image; everything else from the card, below the mount point.
static char *m_read_text_file(const char *path, size_t max_len) {
    if (!path || !*path) return NULL;
    if (max_len == 0) max_len = TEXT_DEFAULT_MAX;
    if (max_len > TEXT_HARD_MAX) max_len = TEXT_HARD_MAX;
    if (strcmp(path, LICENSES_NAME) == 0) return licenses_text(max_len);
    if (!storage_available() || !app_path_below(APP_MOUNT, path)) return NULL;
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    long size = -1;
    if (fseek(f, 0, SEEK_END) == 0) size = ftell(f);
    if (size < 0 || fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        return NULL;
    }
    size_t want = (size_t)size < max_len ? (size_t)size : max_len;
    char *t = text_alloc(want + 1);
    if (!t) {
        fclose(f);
        return NULL;
    }
    size_t got = fread(t, 1, want, f);
    fclose(f);
    if (got == max_len) got = app_utf8_complete_len(t, got);  // cut inside a character: drop it
    t[got] = '\0';
    return t;
}

static int cmp_names(const void *a, const void *b) { return collate_cmp((const char *)a, (const char *)b, NULL); }

static uint32_t m_eq_presets(char (*names)[DSP_PRESET_NAME_MAX], uint32_t max) {
    if (!names || !max || !storage_available()) return 0;
    DIR *d = opendir(APP_STATE_DIR "/eq");
    if (!d) return 0;
    uint32_t n = 0;
    struct dirent *e;
    while (n < max && (e = readdir(d)) != NULL) {
        if (e->d_type == DT_DIR) continue;
        if (app_eq_preset_name(e->d_name, names[n], DSP_PRESET_NAME_MAX)) n++;
    }
    closedir(d);
    qsort(names, n, DSP_PRESET_NAME_MAX, cmp_names);
    return n;
}

static bool m_load_cover(const char *path, uint64_t offset, uint32_t size, uint16_t *out, uint16_t side) {
    return cover_load(path, offset, size, out, side);
}

static const ui_model_t k_model = {
    .player = m_player,
    .library = m_library,
    .library_rescan = m_library_rescan,
    .settings = m_settings,
    .settings_changed = m_settings_changed,
    .set_mode = m_set_mode,
    .bt_status = m_bt_status,
    .bt_scan = m_bt_scan,
    .bt_devices = m_bt_devices,
    .bt_connect = m_bt_connect,
    .bt_disconnect = m_bt_disconnect,
    .bt_forget = m_bt_forget,
    .wifi_status = m_wifi_status,
    .battery = m_battery,
    .storage = m_storage,
    .system_info = m_system_info,
    .set_backlight = m_set_backlight,
    .format_card = m_format_card,
    .power_off = m_power_off,
    .reboot = m_reboot,
    .read_text_file = m_read_text_file,
    .eq_presets = m_eq_presets,
    .load_cover = m_load_cover,
    .music_root = APP_MOUNT,
    .state_dir = APP_STATE_DIR,
};

const ui_model_t *app_ui_model(void) { return &k_model; }

// ------------------------------------------------------------------ web interface ----

void app_net_config(void *out) {
    net_config_t *nc = out;
    memset(nc, 0, sizeof *nc);
    nc->settings = m_settings;
    nc->settings_changed = m_settings_changed;
    nc->player = m_player;
    nc->library = m_library;
    nc->library_rescan = m_library_rescan;
    nc->battery = m_battery;
    nc->storage = m_storage;
    nc->system_info = m_system_info;
    nc->reboot = m_reboot;
    nc->music_root = APP_MOUNT;
    nc->state_dir = APP_STATE_DIR;
    ESP_LOGD(TAG, "net config ready");
}
