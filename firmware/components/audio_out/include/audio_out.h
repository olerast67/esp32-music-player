// SPDX-License-Identifier: Apache-2.0
// Audio outputs for the player (core/sink.h):
//  - wired: I2S + DAC driver (PCM5102A on Lite; CS43131/CS43198 over I2C on Pro)
//  - bluetooth: A2DP source (SBC, SBC-XQ) + AVRCP, with GAP discovery and pairing
#pragma once

#include "board.h"
#include "core/platform_types.h"
#include "core/sink.h"
#include "driver/i2c_master.h"

#ifdef __cplusplus
extern "C" {
#endif

// ---------------------------------------------------------------- wired ----
// Create the wired sink. i2c may be NULL when the DAC has no control bus (PCM5102A).
// The sink owns the I2S channel while open; close() releases it (Bluetooth mode needs
// the memory). DMA: 4 descriptors x 480 frames, 32-bit slots, APLL clock. write() goes into
// a PSRAM FIFO (CONFIG_PLAYER_WIRED_FIFO_MS at the current rate, allocated here) that a
// feeder task (core 1, priority 21) moves into the DMA; buffered_frames() counts both.
// pause(true) plays the DMA out, mutes and disables the I2S channel (light sleep possible);
// pause(false) restarts the clocks, waits for the DAC to lock and unmutes. destroy() stops
// the feeder and frees the FIFO: call it only after the player released the sink.
audio_sink_t *wired_sink_create(const board_config_t *board, i2c_master_bus_handle_t i2c);
void wired_sink_destroy(audio_sink_t *sink);
// DAC chip name for the "signal path" screen ("PCM5102A", "CS43131").
const char *wired_sink_dac_name(const audio_sink_t *sink);

// Drives the DAC RESET line when it is not a direct GPIO (Pro: RESET sits on the I/O
// expander, board.audio.dac_reset = -1). assert = true pulls RESET low. The CS4313x must be
// reset once after power-up and after every ESP32 reboot (MCLK stops while it may be in use),
// so set this before the first open(). Called from the task that calls open().
typedef void (*wired_dac_reset_fn_t)(bool assert, void *user);
void wired_sink_set_dac_reset(audio_sink_t *sink, wired_dac_reset_fn_t fn, void *user);
// Headphone presence from the DAC's own detector (CS4313x HP_DETECT pin, debounced).
// CORE_EUNSUPPORTED for DACs without one (PCM5102A: the board detect GPIO is read by hmi).
int wired_sink_headphones(audio_sink_t *sink, bool *plugged);

// ------------------------------------------------------------ bluetooth ----
typedef enum {
    BT_REMOTE_PLAY_PAUSE = 0,
    BT_REMOTE_PLAY,
    BT_REMOTE_PAUSE,
    BT_REMOTE_STOP,
    BT_REMOTE_NEXT,
    BT_REMOTE_PREV,
    BT_REMOTE_VOL_UP,
    BT_REMOTE_VOL_DOWN,
    BT_REMOTE_VOLUME_ABS,  // value = 0..127 set on the headphones (their own volume changed)
    BT_REMOTE_LINK_DOWN,   // the sink is open and playing but no headphones are connected and no
                           // reconnect is pending (switched off, out of range): pause the player
} bt_remote_cmd_t;

typedef void (*bt_remote_cb_t)(bt_remote_cmd_t cmd, int value, void *user);

typedef struct {
    const char *device_name;     // our name as seen by headphones, e.g. "Player"
    bool allow_sbc_xq;           // try Dual Channel bitpool 38 (452 kbps) first
    bool auto_reconnect;         // connect to the last device after init
    const char *last_device;     // "aa:bb:..." or NULL
    const char *state_dir;       // per-device results (XQ ok / blacklisted) are saved here
    bt_remote_cb_t remote_cb;    // AVRCP passthrough from the headphones
    void *remote_user;
} bt_audio_config_t;

// Start controller (BR/EDR only), Bluedroid, A2DP source, AVRCP CT/TG.
// Heavy: ~100 KB internal RAM. Only in Bluetooth mode.
int bt_audio_init(const bt_audio_config_t *cfg);
// Disconnect and release everything (controller disabled, memory returned).
void bt_audio_deinit(void);
bool bt_audio_is_initialized(void);

// Sink bound to the A2DP stream: accepts Q31 PCM at 44.1 kHz (the player resamples),
// converts to 16-bit with TPDF dither (SINK_CAP_DITHERS) and feeds the A2DP data callback
// from a PSRAM FIFO. Volume (SINK_CAP_HW_VOLUME): headphones with AVRCP absolute volume get
// the player volume as SetAbsoluteVolume and play at their own gain; for other headphones
// the sink attenuates in its 16-bit conversion. Either way the player applies no software
// volume, so nothing is attenuated twice.
audio_sink_t *bt_audio_sink(void);
// AVRCP absolute volume (0..127) <-> player volume (dB): 127 = 0 dB, 1..127 span 60 dB in
// equal steps, 0 = mute. The same scale the sink uses to send the player volume.
float bt_audio_volume_to_db(int v127);
uint8_t bt_audio_volume_from_db(float db);

void bt_audio_status(bt_status_t *out);
void bt_audio_scan(bool start);                       // inquiry ~10 s; EV_BT_DEVICE_FOUND per device
uint32_t bt_audio_devices(bt_device_t *out, uint32_t max);
int bt_audio_connect(const char *addr);
void bt_audio_disconnect(void);
void bt_audio_forget(const char *addr);               // remove bond and stored results
// Set the output volume on the 0..127 scale, as if the player volume changed to
// bt_audio_volume_to_db(vol). The sink does this itself from the player volume.
void bt_audio_set_volume(uint8_t vol_0_127);

// Diagnostics for the "signal path" screen and the telemetry log.
typedef struct {
    uint32_t underruns;         // times the A2DP encoder found the PCM FIFO empty while playing
    uint32_t underrun_frames;   // silence frames inserted by those underruns
    uint32_t fifo_frames;       // PCM frames queued now (44.1 kHz)
    uint32_t fifo_limit_frames; // FIFO size used (~300 ms)
    bool streaming;             // A2DP media stream started
    bool abs_volume;            // headphones support AVRCP absolute volume
    uint8_t remote_volume;      // last absolute volume reported by the headphones, 0..127
    uint16_t sink_delay_ms;     // delay reported by the headphones (A2DP delay reporting), 0 if none
} bt_audio_stats_t;
void bt_audio_stats(bt_audio_stats_t *out);
// Allow or forbid SBC-XQ for one device (stored in state_dir). Takes effect on the next
// connection. Returns CORE_OK, CORE_EINVAL for a bad address or when not initialized.
int bt_audio_set_xq_allowed(const char *addr, bool allowed);

#ifdef __cplusplus
}
#endif
