// SPDX-License-Identifier: Apache-2.0
// Internal interfaces between the sources of the app component (not a public contract).
//
// Tasks (docs/ARCHITECTURE.md):
//   audio   core 1, prio 20  player_run_once() loop                      audio_task.c
//   reader  core 0, prio 15  readahead from the card into PSRAM rings     readahead.c
//   ui      core 0, prio 5   LVGL, input, events, screen and power rules  ui_task.c
//   svc     core 0, prio 4   storage, settings/state saves, modes, OTA    app.c
//   cover   core 0, prio 2   album art decoding and its caches            cover.c
//   scan    core 0, prio 1   library scan, paced by the readahead level   scan.c
//
// Session: while a card is mounted there is one library_t and one player_t bound to it
// (the player keeps a pointer to the library). Both are created on mount and destroyed
// after the card went away; app_player() / app_library() return NULL in between.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "board.h"
#include "core/events.h"
#include "core/library.h"
#include "core/player.h"
#include "core/settings.h"
#include "core/sink.h"
#include "core/stream.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "ui/ui_model.h"

#ifdef __cplusplus
extern "C" {
#endif

#define APP_MOUNT "/sdcard"
#define APP_STATE_DIR APP_MOUNT "/.player"
#define APP_DB_DIR APP_STATE_DIR "/db"
#define APP_SETTINGS_PATH APP_STATE_DIR "/settings.ini"
#define APP_COVER_DIR APP_STATE_DIR "/covers"
#define APP_UPDATE_DIR APP_MOUNT "/update"
#define APP_UPDATE_FILE APP_UPDATE_DIR "/firmware.bin"

#define APP_TAG "app"

// Private message types in the UI task's event queue (never passed to ui_on_event).
enum {
    APP_EV_APPLY_UI = 0x1000,   // ui_apply_settings() + brightness (settings changed on another task)
    APP_EV_OPEN_SCREEN,         // text = ui_debug_open() name ("efuse", "low_battery")
    APP_EV_POWER_OFF,           // save and power off (a = 1: low battery, show the screen first)
    APP_EV_REBOOT,
    APP_EV_WAKE,                // nothing: makes the UI task look at its state
    APP_EV_SYNC,                // a = barrier sequence number (ui_task_sync)
};

uint32_t app_now_ms(void);
// Short platform messages (toasts) in the language of the settings.
const char *app_tr(const char *ru, const char *en);

// ---- app.c: shared state -------------------------------------------------------------
const board_config_t *app_board(void);
settings_t *app_settings(void);
void app_settings_changed(void);      // any task: apply side effects now, save after 2 s
void app_settings_save_now(void);     // svc: write if dirty
player_t *app_player(void);           // NULL without a card
library_t *app_library(void);         // NULL without a card
bool app_session_active(void);
void app_request_state_save(void);    // player_save_state() soon (svc)
void app_rescan(bool full);           // model->library_rescan
void app_power_off(bool low_battery); // any task: save and deep sleep (never returns on the UI task)
void app_reboot(void);
// Storage callbacks (svc task; at boot the first mount runs on svc too).
void app_on_storage_attached(void);
void app_on_storage_detach(bool card_present);  // quiesce and drop the session before unmount
// Post an event (core or APP_EV_*) to the UI task. Any task, never blocks.
void app_ui_post(const core_event_t *ev);
void app_ui_post_simple(int type, int32_t a, const char *text);
// Apply the DSP configuration for the current sink (settings or mode changed).
void app_apply_dsp(void);
// Wake the service task (an I/O error, a pending request).
void app_svc_kick(void);

// ---- ui_task.c ---------------------------------------------------------------------
// Starts the UI task: display_init() and ui_init() run in it. Returns after the first frame
// (or a timeout) so the caller can continue with battery_init() and input_init().
bool ui_task_start(const board_config_t *board, const ui_model_t *model, QueueHandle_t events);
void ui_task_set_input(QueueHandle_t q);   // after input_init(); the UI task adds it to its queue set
bool ui_task_is_current(void);
bool ui_task_ui_ready(void);          // ui_init() done
// Barrier for the session teardown (service task): returns once the UI task has come back
// to its event loop, so no UI call still uses a player or library pointer fetched before
// they were unpublished. True at once when called on the UI task, without a UI task, or
// while the UI task is parked. False on timeout.
bool ui_task_sync(uint32_t timeout_ms);
// The UI task blocks on the service task (card format, power off): a barrier must not wait
// for it. Call on the UI task only, and only around code that uses no session pointers.
void ui_task_park(bool parked);

// ---- audio_task.c ------------------------------------------------------------------
bool audio_task_start(void);
// Switch the player the audio loop runs (NULL = none). Waits until the loop no longer
// touches the old one.
void audio_task_set_player(player_t *p);
void audio_task_kick(void);           // a command was queued: run the loop now

// ---- readahead.c -------------------------------------------------------------------
int readahead_init(void);
core_stream_t *readahead_open(const char *path, void *user);  // player_config_t.open_stream
uint32_t readahead_level_permille(void);  // oldest open stream (the current track); 1000 when idle/EOF
uint32_t readahead_open_count(void);
void readahead_abort_all(void);           // card gone: fail pending and future reads
// After readahead_abort_all(): wait until no card read is in flight. False on timeout.
bool readahead_wait_quiet(uint32_t timeout_ms);
void readahead_resume(void);              // card back
typedef struct {
    uint32_t opens, fallbacks;            // streams served by the ring / plain file fallback
    uint32_t reads, read_errors, timeouts;
    uint64_t bytes;
    uint32_t min_level_permille;          // lowest level of the current stream since the last call
} readahead_stats_t;
void readahead_stats(readahead_stats_t *out, bool reset_min);

// ---- storage.c ---------------------------------------------------------------------
typedef enum { STORAGE_ABSENT = 0, STORAGE_MOUNTED, STORAGE_FAILED, STORAGE_USB } storage_state_t;
void storage_init(const board_config_t *board, bool sdmmc_4bit);
void storage_service(uint32_t now_ms);  // svc tick: presence, retries, free space
storage_state_t storage_state(void);
bool storage_available(void);           // mounted and usable right now
void storage_status(storage_status_t *out);  // cached, never blocks on the card
void storage_note_write(void);          // refresh free space soon
void storage_report_io_error(void);     // card read failed: check presence now
int storage_format(void);               // blocking (UI task, after confirmation)
int storage_set_usb(bool usb);          // Pro: hand the card to the USB reader and back
// Power off: stop card reads, unmount and stop the SD host; no mount happens afterwards.
// The session state must be saved before.
void storage_power_down(uint32_t timeout_ms);

// ---- scan.c ------------------------------------------------------------------------
extern volatile bool g_app_playing;     // app.c: the player last reported PLAYING
bool scan_init(void);
void scan_throttle(void *user);         // library_config_t.throttle
void scan_request(bool full);
// Cancel the running scan and wait until it no longer uses the library. False on timeout.
bool scan_cancel_and_wait(uint32_t timeout_ms);
// After scan_cancel_and_wait() timed out: if the scan still works on lib, the scan task takes
// it over and closes it when library_scan() returns (true). False: the scan does not hold
// lib, the caller closes it.
bool scan_adopt_library(library_t *lib);
bool scan_close_pending(void);          // a handed-over library is not closed yet: mount no card
bool scan_running(void);

// ---- mode.c ------------------------------------------------------------------------
void mode_init(const board_config_t *board);
void mode_request(output_mode_t m);     // any task; the svc task does the switch
void mode_service(void);                // svc: run a pending switch
output_mode_t mode_current(void);
bool mode_busy(void);
audio_sink_t *mode_sink(void);          // sink of the current mode (NULL in Wi-Fi mode)
bool mode_sink_hw_volume(void);
const char *mode_dac_name(void);
// Guards short calls into the Bluetooth API from the UI (false while a switch runs).
bool mode_bt_try_lock(void);
void mode_bt_unlock(void);
// Borrow the current sink for a buffered_frames() query without racing a teardown.
uint32_t mode_sink_buffered_frames(void);
void mode_shutdown(void);               // before power off / reboot
// Pro: headphone state from the DAC's detector (-1 unknown, 0 out, 1 in).
int mode_dac_headphones(void);

// ---- update.c ----------------------------------------------------------------------
void update_boot_init(void);
void update_service(uint32_t now_ms);   // mark the image valid after the self-test
void update_note_storage_tried(void);
void update_check_card(void);           // svc, after mount: install /sdcard/update/firmware.bin

// ---- board_io.c --------------------------------------------------------------------
void board_io_init(const board_config_t *board);   // after hmi_init, before input_init
void board_io_dac_reset(bool assert, void *user);  // wired_dac_reset_fn_t
bool board_io_has_card_mux(void);
void board_io_card_to_usb(bool usb);
int board_io_usb_power(void);           // -1 unknown, 0 absent, 1 present
bool board_io_sd_4bit_allowed(void);    // Pro: flash-voltage eFuse burned (or check disabled)
bool board_io_efuse_needed(void);       // Pro: show the eFuse screen
void board_io_efuse_request(void);      // the user confirmed the eFuse screen (any task)
void board_io_efuse_service(void);      // svc: burn when requested, report, reboot
void board_io_service(uint32_t now_ms); // svc tick: USB card reader mode
// Power off, after storage_power_down(): card supply off (its bus pins floating, so nothing
// feeds the unpowered card), DAC held in reset, card mux on the ESP32 side. The expander
// keeps these outputs through deep sleep.
void board_io_prepare_sleep(void);

// ---- model.c -----------------------------------------------------------------------
const ui_model_t *app_ui_model(void);
void app_net_config(void *out_net_config_t);  // fills net_config_t (net.h)
bool app_efuse_pending(void);
void app_efuse_set_pending(bool pending);

// ---- cover.c -----------------------------------------------------------------------
bool cover_init(void);                // starts the cover task (paused until cover_resume)
// ui_model.h load_cover: never blocks. True with out filled when the picture is in the RAM
// cache; else false, and EV_COVER_READY follows (a decode is queued, or a = 0 at once when
// there is nothing to decode).
bool cover_load(const char *path, uint64_t offset, uint32_t size, uint16_t *out_rgb565, uint16_t side);
// Session teardown: drop the queued request, stop the running one and wait until the cover
// task no longer touches the card (false on timeout). Requests wait until cover_resume().
bool cover_cancel_and_wait(uint32_t timeout_ms);
void cover_resume(void);              // a card session is up

#ifdef __cplusplus
}
#endif
