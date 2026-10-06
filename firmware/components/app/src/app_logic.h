// SPDX-License-Identifier: Apache-2.0
// Portable decisions of the app component, kept free of ESP-IDF so they are tested on the
// PC (test_host/): firmware version tags and image header checks, the DSP configuration
// built from the settings, the settings file policy (load errors, retries), power policies
// (low battery, auto power-off, CPU boost), scan pacing, path checks for files the UI asks
// to read.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/dsp.h"
#include "core/platform_types.h"
#include "core/settings.h"

#ifdef __cplusplus
extern "C" {
#endif

// ---------------------------------------------------------------- versions ----
// Firmware versions are "<semver>+<board>" or "<semver>+<build>.<board>" (firmware/CMakeLists.txt).
// The board tag is the last dot-separated identifier of the build metadata. Returns false
// (and out = "") when the version has no tag or the tag is not [a-z0-9-]{1,15}.
bool app_version_board_tag(const char *version, char *out, size_t out_size);
// True when version carries exactly board_tag.
bool app_version_tag_matches(const char *version, const char *board_tag);

// What to do at boot with the running image. Its version tag must name the board table it
// was compiled with (board_get()->fw_tag); a mismatch means a build directory configured for
// the other board, whose image other boards' update checks accept.
typedef enum {
    APP_BOOT_RUN = 0,          // an image that is already confirmed (or flashed over serial)
    APP_BOOT_WRONG_TAG,        // confirmed or flashed, but the tag is wrong: log it loudly
    APP_BOOT_CONFIRM_LATER,    // new update, tag right: confirm after the self-test
    APP_BOOT_ROLL_BACK,        // new update with the wrong tag: never confirm it, go back
} app_boot_action_t;

app_boot_action_t app_boot_action(bool pending_verify, const char *version, const char *board_tag);

// ------------------------------------------------------------ image header ----
// First bytes of an ESP32 application image: esp_image_header_t (24 bytes), the first
// esp_image_segment_header_t (8 bytes) and esp_app_desc_t (256 bytes). The offsets are
// checked against the IDF structures at compile time in update.c.
#define APP_IMG_HEADER_LEN 24u
#define APP_IMG_SEGMENT_LEN 8u
#define APP_IMG_DESC_OFFSET (APP_IMG_HEADER_LEN + APP_IMG_SEGMENT_LEN)
#define APP_IMG_DESC_LEN 256u
#define APP_IMG_HEAD_LEN (APP_IMG_DESC_OFFSET + APP_IMG_DESC_LEN)
#define APP_IMG_MAGIC 0xE9u
#define APP_IMG_CHIP_ID_OFFSET 12u
#define APP_DESC_MAGIC 0xABCD5432u
#define APP_DESC_VERSION_OFFSET 16u
#define APP_DESC_PROJECT_OFFSET 48u
#define APP_DESC_TEXT_LEN 32u

typedef struct {
    uint16_t chip_id;           // CONFIG_IDF_FIRMWARE_CHIP_ID (0 for the ESP32)
    const char *project_name;   // must match exactly
    const char *board_tag;      // "lite", "pro"
} app_image_expect_t;

typedef enum {
    APP_IMG_OK = 0,
    APP_IMG_TOO_SHORT,
    APP_IMG_BAD_MAGIC,
    APP_IMG_WRONG_CHIP,
    APP_IMG_NOT_APP,
    APP_IMG_WRONG_PROJECT,
    APP_IMG_WRONG_BOARD,
} app_img_result_t;

// Check the head of an image. version_out (optional) receives the image version.
app_img_result_t app_image_check(const uint8_t *head, size_t len, const app_image_expect_t *expect,
                                 char *version_out, size_t version_size);
const char *app_image_result_text(app_img_result_t r);  // English, for the log and the toast

// ---------------------------------------------------------------------- DSP ----
// DSP configuration for the player: the user part from the settings, the runtime part from
// the sink. The wired DACs take 32-bit words and the Bluetooth sink dithers to 16 bits
// itself, so out_bits is 32 (no DSP dither) for every sink.
void app_dsp_config(const settings_t *s, bool sink_hw_volume, float volume_db, dsp_config_t *out);

// ------------------------------------------------------------ settings file ----
// Where the settings in RAM come from. settings_load() runs at every mount and, while the
// file exists but cannot be read (CORE_EIO: card error, no free file handle), again every
// few seconds. Until one load succeeded the file is never saved over: it may hold settings
// RAM does not know.
typedef enum {
    APP_SET_DEFAULTS = 0,   // no card read yet in this power cycle (boot defaults)
    APP_SET_SYNCED,         // read from the card or written there: saves may replace the file
    APP_SET_UNREAD,         // the file exists but could not be read: never save over it
} app_set_source_t;

typedef enum {
    APP_SET_TAKE_FILE = 0,  // CORE_OK: use the file, plus the edits made while it was unread
    APP_SET_WRITE_RAM,      // CORE_ENOTFOUND (first boot of this card): write what RAM holds
    APP_SET_TAKE_PARTIAL,   // read error, RAM holds only defaults: use what was read, retry later
    APP_SET_KEEP_RAM,       // read error: keep RAM as it is, retry later
} app_set_action_t;

app_set_action_t app_settings_load_action(app_set_source_t src, int load_rc);
app_set_source_t app_settings_source_after(app_set_action_t action);
bool app_settings_may_save(app_set_source_t src);
// Delay before load retry number `attempt` (0, 1, ...) while the file is unreadable: 2 s,
// doubling, at most APP_SETTINGS_RETRY_MAX_MS.
#define APP_SETTINGS_RETRY_MAX_MS 60000u
uint32_t app_settings_retry_delay_ms(uint32_t attempt);
// The file became readable after edits were made to RAM: copy into `file` every key whose
// value differs between `base` (RAM when the file turned out unreadable) and `now` (RAM since).
// Returns the number of keys copied.
uint32_t app_settings_merge_edits(settings_t *file, const settings_t *base, const settings_t *now);

// ------------------------------------------------------------------- power ----
#define APP_BATT_OFF_PERCENT 3u
#define APP_BATT_OFF_VOLTS 3.40f
#define APP_BATT_OFF_SAMPLES 3u   // consecutive low readings (the gauge refreshes every 5 s)

typedef struct {
    uint8_t low_samples;
    uint32_t last_sample_ms;
} app_batt_policy_t;

// Feed a battery reading (at most one sample per 4 s counts). Returns true when the player
// must save its state and power off: not charging and below APP_BATT_OFF_PERCENT or
// APP_BATT_OFF_VOLTS for APP_BATT_OFF_SAMPLES readings in a row.
bool app_battery_should_power_off(app_batt_policy_t *p, const battery_status_t *b, uint32_t now_ms);

typedef struct {
    uint32_t last_active_ms;
} app_autooff_t;

void app_autooff_activity(app_autooff_t *a, uint32_t now_ms);
// Due when nothing played and no key was pressed for `minutes` (0 = never).
bool app_autooff_due(const app_autooff_t *a, uint32_t now_ms, uint16_t minutes);

// What else keeps the player on (the auto power-off timer restarts while it holds): the card
// is with the USB card reader, or Wi-Fi mode is in use. Station mode has no client count, so
// the web interface counts by its requests: one is running, or the last ended less than
// APP_WEB_IDLE_HOLD_MS ago (an open page polls the status every second; a long upload or
// OTA is a single request that runs for minutes).
#define APP_WEB_IDLE_HOLD_MS 120000u

typedef struct {
    bool usb_reader;        // the card is with the USB card reader (Pro)
    bool wifi_mode;         // the output mode is Wi-Fi
    bool wifi_starting;     // the radio is still coming up
    uint32_t wifi_clients;  // stations on our access point (0 in station mode)
    uint32_t web_idle_ms;   // net_idle_ms(): 0 while a request runs, UINT32_MAX = none yet
} app_autooff_hold_t;

bool app_autooff_hold(const app_autooff_hold_t *h);

// CPU boost while the output buffer runs low. The capacity is learnt from the highest level
// seen since the last reset (wired FIFO + DMA ~10700 frames at 44.1 kHz, Bluetooth FIFO
// ~13000 frames).
typedef struct {
    uint32_t peak;
    bool on;
    uint32_t healthy_since_ms;
    uint32_t on_since_ms;
} app_boost_t;

void app_boost_reset(app_boost_t *b);
// Returns +1 to acquire the boost, -1 to release it, 0 for no change.
int app_boost_update(app_boost_t *b, bool playing, uint32_t buffered_frames, uint32_t now_ms);

// ------------------------------------------------------------------- scan ----
// The library scan waits while music plays and the readahead buffer is below half full.
bool app_scan_should_wait(bool playing, uint32_t readahead_permille);

#define APP_SCAN_WAIT_SLICE_MS 50u    // sleep while the audio buffer is low
#define APP_SCAN_WAIT_MAX_MS 30000u   // a stalled card never blocks the scan for ever
#define APP_SCAN_YIELD_MS 5u          // longest stretch without a sleep

typedef struct {
    uint32_t last_sleep_ms;  // set by the caller after every sleep (and when a scan starts)
} app_scan_pace_t;

// One step of the scan throttle: how long to sleep now (0 = go on). APP_SCAN_WAIT_SLICE_MS
// while music plays and the buffer is low (not after cancel, at most APP_SCAN_WAIT_MAX_MS
// per call: waited_ms counts what this call slept already); otherwise 1 ms when this call
// has not slept yet and the last sleep is APP_SCAN_YIELD_MS or more ago, so a CPU-bound
// stretch (the index sort) lets the idle task run.
uint32_t app_scan_pace_step(const app_scan_pace_t *p, bool playing, uint32_t readahead_permille, bool cancel,
                            uint32_t waited_ms, uint32_t now_ms);

// ------------------------------------------------------------------ paths ----
// True when path is absolute below root ("/sdcard/..."), without "." or ".." components
// and without empty components.
bool app_path_below(const char *root, const char *path);
// "Name.txt" -> "Name" (ASCII case-insensitive ".txt", no hidden files, fits out_size).
bool app_eq_preset_name(const char *file_name, char *out, size_t out_size);

// Length of s[0..len) without a UTF-8 sequence cut off at the end (text read with a limit).
size_t app_utf8_complete_len(const char *s, size_t len);

// ---------------------------------------------------------------- readahead ----
// Bytes for the next card read at file offset pos: at most chunk and space, at most the
// remaining file bytes (remaining < 0: unknown), and ending on a chunk boundary so later
// reads stay sector and cluster aligned.
size_t app_ra_next_read(int64_t pos, size_t chunk, size_t space, int64_t remaining);

#ifdef __cplusplus
}
#endif
