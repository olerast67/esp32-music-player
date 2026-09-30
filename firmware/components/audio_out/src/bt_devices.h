// SPDX-License-Identifier: Apache-2.0
// Per-headphone memory for the Bluetooth output, kept as a small text file on the SD card
// (<state_dir>/bt_devices.txt) so it survives reflashing and never writes the internal flash
// during playback. One line per device:
//
//   aa:bb:cc:dd:ee:ff<TAB>xq=ok<TAB>fails=0<TAB>noxq=0<TAB>seen=12<TAB>name=Sony WH-1000XM4
//
//   xq     unknown | ok | fail   result of SBC-XQ (Dual Channel 38) on this device
//   fails  XQ failures in a row (link loss right after starting XQ); 2 marks xq=fail
//   noxq   1 = never try XQ (user choice or built-in blacklist hit)
//   seen   use counter for least-recently-used eviction
//   name   last known device name (rest of the line, control characters removed)
//
// Pure C with stdio: covered by audio_out/test_host.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define BT_DEVICES_MAX 16
#define BT_DEVICES_FILE "bt_devices.txt"
#define BT_NAME_MAX 64
#define BT_XQ_FAILS_TO_DISABLE 2

typedef enum { BT_XQ_UNKNOWN = 0, BT_XQ_OK, BT_XQ_FAIL } bt_xq_state_t;

typedef struct {
    uint8_t addr[6];
    char name[BT_NAME_MAX];
    uint8_t xq;          // bt_xq_state_t
    uint8_t xq_fails;
    bool no_xq;
    uint32_t seen;
} bt_device_rec_t;

typedef struct {
    bt_device_rec_t rec[BT_DEVICES_MAX];
    uint32_t count;
    uint32_t clock;  // highest `seen` value, incremented by bt_devices_touch
    bool dirty;
} bt_devices_t;

void bt_devices_init(bt_devices_t *d);
// Parse file text. Unknown keys and malformed lines are skipped. Returns records loaded.
int bt_devices_parse(bt_devices_t *d, const char *text, size_t len);
// Serialize. Returns bytes written (without the terminator) or CORE_EINVAL when out is too small.
int bt_devices_format(const bt_devices_t *d, char *out, size_t out_size);
// Load <dir>/bt_devices.txt (a missing file is not an error: empty store). Returns records or <0.
int bt_devices_load(bt_devices_t *d, const char *dir);
// Save when dirty (write to .tmp, then replace). Returns CORE_OK or <0.
int bt_devices_save(bt_devices_t *d, const char *dir);

bt_device_rec_t *bt_devices_find(bt_devices_t *d, const uint8_t addr[6]);
// Find or create (evicting the least recently seen record when full).
bt_device_rec_t *bt_devices_get(bt_devices_t *d, const uint8_t addr[6]);
void bt_devices_remove(bt_devices_t *d, const uint8_t addr[6]);
void bt_devices_touch(bt_devices_t *d, bt_device_rec_t *rec);
void bt_devices_set_name(bt_devices_t *d, bt_device_rec_t *rec, const char *name);
// Record the outcome of an XQ attempt: ok resets the failure counter, a failure increments
// it and after BT_XQ_FAILS_TO_DISABLE marks the device xq=fail.
void bt_devices_xq_result(bt_devices_t *d, bt_device_rec_t *rec, bool ok);
// True when XQ may be tried with this device (no failure verdict, not blacklisted).
bool bt_devices_xq_allowed(const bt_device_rec_t *rec, const char *name);

// Built-in blacklist: sinks known to break with Dual Channel SBC (PipeWire quirks list,
// Tangara issue #397). Case-insensitive substring match on the device name.
bool bt_name_xq_blacklisted(const char *name);

// "aa:bb:cc:dd:ee:ff" <-> bytes. Accepts upper/lower case and '-' separators.
bool bt_addr_parse(const char *str, uint8_t out[6]);
void bt_addr_format(const uint8_t addr[6], char out[18]);

#ifdef __cplusplus
}
#endif
