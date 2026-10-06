// SPDX-License-Identifier: Apache-2.0
// Private interface between bt.c (Bluetooth stack, GAP, A2DP/AVRCP state machine) and
// bt_sink.c (the audio_sink_t fed by the player and the A2DP PCM data callback).
#pragma once

#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>

#include "audio_out.h"
#include "pcm_fifo.h"

#ifdef __cplusplus
extern "C" {
#endif

// The Bluedroid internal SBC encoder is fed 16-bit stereo PCM at 44.1 kHz
// (btc_a2dp_source.c: the only rate its source endpoint advertises in IDF 6.1).
#define BT_SAMPLE_RATE 44100u
// PCM FIFO in PSRAM: 16384 frames (64 KiB) of storage, filled up to ~300 ms.
#define BT_FIFO_CAPACITY_FRAMES 16384u
#define BT_FIFO_LIMIT_FRAMES 13230u      // 300 ms
#define BT_FIFO_PREBUFFER_FRAMES 4410u   // 100 ms before (re)starting after an underrun
// No write for this long = the player stopped (end of queue): drain instead of counting
// underruns.
#define BT_PRODUCER_IDLE_MS 150u

// Sink side (bt_sink.c).
int bt_sink_init(void);     // allocate the FIFO and the writer wake-up semaphore
void bt_sink_deinit(void);  // free them (the A2DP callback must no longer run)
bool bt_sink_is_open(void);
bool bt_sink_is_paused(void);
// A2DP source data callback (esp_a2d_source_register_data_callback): fills `len` bytes of
// s16 stereo, silence when nothing is queued. Runs in the Bluedroid A2DP source task.
int32_t bt_sink_data_cb(uint8_t *buf, int32_t len);
void bt_sink_get_stats(bt_audio_stats_t *out);  // FIFO part of the statistics
// The sink's own attenuation in the 16-bit conversion (0 dB while the headphones apply the
// volume). Any task; takes effect with the next write.
void bt_sink_set_gain_db(float db);
// Drop what is queued at the next A2DP read (the audio was made for other headphones, at
// another gain). Any task.
void bt_sink_discard(void);

// State machine side (bt.c), called by the sink from the audio task.
void bt_core_sink_open(bool open);
void bt_core_sink_paused(bool paused);
// The player volume (dB): sent to headphones with absolute volume, else applied by the sink.
void bt_core_volume(float db);
// Codec line for describe(): "SBC-XQ 452 kbps", "SBC 328 kbps", "" when not connected.
void bt_core_describe(char *out, size_t out_size);

#ifdef __cplusplus
}
#endif
