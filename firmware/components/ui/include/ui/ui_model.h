// SPDX-License-Identifier: Apache-2.0
// Everything the UI needs from the rest of the firmware, as one table of functions.
// The device implements it in components/platform (player, library, BT, Wi-Fi,
// battery); the host simulator implements it with demo data (host/sim/fake_model.c).
// The UI never includes ESP-IDF headers and never touches hardware directly.
#pragma once

#include "core/events.h"
#include "core/fsbrowse.h"
#include "core/library.h"
#include "core/platform_types.h"
#include "core/player.h"
#include "core/settings.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ui_model {
    // ---- player ----
    player_t *(*player)(void);                 // commands and status go directly to the player
    // ---- library ----
    library_t *(*library)(void);               // NULL while the card is missing
    void (*library_rescan)(bool full);          // async; progress arrives as EV_SCAN_*
    // ---- settings ----
    settings_t *(*settings)(void);             // live settings; call settings_changed() after edits
    void (*settings_changed)(void);            // apply and save (debounced by the platform)
    // ---- output mode ----
    void (*set_mode)(output_mode_t mode);      // async; EV_MODE_CHANGED when done
    // ---- bluetooth ----
    void (*bt_status)(bt_status_t *out);
    void (*bt_scan)(bool start);
    uint32_t (*bt_devices)(bt_device_t *out, uint32_t max);  // known + discovered
    void (*bt_connect)(const char *addr);
    void (*bt_disconnect)(void);
    void (*bt_forget)(const char *addr);
    // ---- wi-fi ----
    void (*wifi_status)(wifi_status_t *out);
    // ---- system ----
    void (*battery)(battery_status_t *out);
    void (*storage)(storage_status_t *out);
    void (*system_info)(system_info_t *out);
    void (*set_backlight)(uint8_t percent);    // 0 = off
    int (*format_card)(void);                  // FAT32, blocking, after user confirmation
    void (*power_off)(void);
    void (*reboot)(void);
    // Read a file (licenses text, AutoEQ presets list). Returns malloc'ed text or NULL.
    char *(*read_text_file)(const char *path, size_t max_len);
    // List AutoEQ presets on the card (<state_dir>/eq/*.txt). Names without extension.
    uint32_t (*eq_presets)(char (*names)[DSP_PRESET_NAME_MAX], uint32_t max);
    // Cover art of a track, scaled to side x side RGB565 (little-endian). Never blocks:
    // returns true and fills out only when the image for exactly (path, offset, size, side)
    // is already decoded. Otherwise it returns false and queues a background decode (only
    // the newest request is kept); when that finishes the platform posts EV_COVER_READY
    // (text = file name of the track, a = 1 decoded, 0 no usable image) and the UI calls
    // load_cover again. The UI shows its placeholder meanwhile.
    bool (*load_cover)(const char *path, uint64_t offset, uint32_t size, uint16_t *out_rgb565, uint16_t side);
    const char *music_root;                    // "/sdcard"
    const char *state_dir;                     // "/sdcard/.player"
} ui_model_t;

#ifdef __cplusplus
}
#endif
