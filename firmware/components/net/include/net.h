// SPDX-License-Identifier: Apache-2.0
// Wi-Fi mode: access point (default) or station, mDNS "<name>.local", HTTP server with
// the embedded web UI and the REST API described in docs/WEB_API.md, OTA over HTTP.
// Runs only in OUTPUT_MODE_WIFI (Bluetooth audio is off to save internal RAM).
#pragma once

#include "core/events.h"
#include "core/library.h"
#include "core/platform_types.h"
#include "core/player.h"
#include "core/settings.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    // Access to the running firmware (implemented by the app component).
    settings_t *(*settings)(void);
    void (*settings_changed)(void);
    player_t *(*player)(void);
    library_t *(*library)(void);
    void (*library_rescan)(bool full);
    void (*battery)(battery_status_t *out);
    void (*storage)(storage_status_t *out);
    void (*system_info)(system_info_t *out);
    void (*reboot)(void);
    const char *music_root;   // "/sdcard": every API path is relative to it
    const char *state_dir;    // "/sdcard/.player"
} net_config_t;

// Start Wi-Fi (AP "<device_name>-XXXX" with a random 8-digit password stored in settings,
// or STA with settings->wifi_ssid), mDNS and the HTTP server. Non-blocking;
// state changes are posted as EV_WIFI_STATE.
int net_start(const net_config_t *cfg);
// Stop Wi-Fi mode and wait for the teardown (driver, netifs, HTTP server, mDNS). Running
// transfers (upload, download, OTA) are aborted. CORE_OK when everything is down (or was
// not running), CORE_EAGAIN when the teardown is still running: it continues in the
// background (called from the HTTP server task, or it took longer than 20 s), and the caller
// must not bring up Bluetooth before a later call returns CORE_OK.
int net_stop(void);
void net_status(wifi_status_t *out);
// Milliseconds since the last HTTP request ended, 0 while one is running, UINT32_MAX when
// there was none since Wi-Fi mode started (or it is off). The app counts web use as activity
// for the auto power-off.
uint32_t net_idle_ms(void);

// The app forwards core events here (any task, cheap): EV_SCAN_PROGRESS / EV_SCAN_DONE
// feed "library.scanning" and "library.files_seen" of GET /api/status. Other events
// are ignored. Safe to call when Wi-Fi mode is off.
void net_notify_event(const core_event_t *ev);

// Notes for the app:
// - settings_changed and library_rescan run on the HTTP server task (settings_changed
//   after the response was sent) and settings_changed also on the "net" task when a new
//   access point password is stored. There net_stop() only starts the teardown (it
//   finishes in the background) and net_start() returns CORE_EAGAIN. reboot runs on its
//   own task after the answer went out.
// - The settings struct is edited in place (PUT /api/settings commits a full copy in one
//   assignment); the storage and battery callbacks are called for every status poll
//   (about once a second), so they should return cached values.
// - Changes of wifi_ssid / wifi_pass / wifi_ap_mode / device_name made through the web
//   API are applied by net itself (radio restart ~1.5 s after the answer).
// - PUT /api/eq (select an EQ preset, EQ on/off) edits dsp.eq, dsp.eq_enabled and
//   eq_preset_file the same way and then calls settings_changed.
// - POST /api/time sets the system clock with settimeofday() when it is not set yet
//   (before 2024) or more than 5 s off; the web page sends it on load. time() is then
//   valid for scrobble timestamps; no callback is made.
// - OTA leaves the new image pending verification: the app must call
//   esp_ota_mark_app_valid_cancel_rollback() once the new firmware works.

#ifdef __cplusplus
}
#endif
