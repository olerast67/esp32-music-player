// SPDX-License-Identifier: Apache-2.0
// Portable decisions of the app component, kept free of ESP-IDF so they are tested on the
// PC (test_host/): firmware version tags and image header checks, the DSP configuration
// built from the settings, power policies (low battery, auto power-off, CPU boost), scan
// pacing, path checks for files the UI asks to read, Bluetooth volume mapping.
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

// AVRCP absolute volume 0..127 -> player volume in dB (0 = mute, 127 = 0 dB, 60 dB range).
float app_bt_volume_to_db(int v127);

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

// CPU boost while the output buffer runs low. The capacity is learnt from the highest level
// seen since the last reset (wired DMA ~1920 frames, Bluetooth FIFO ~13000 frames).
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
