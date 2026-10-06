// SPDX-License-Identifier: Apache-2.0
// Bluetooth audio sink: the player writes Q31 at 44.1 kHz, the sink reduces it to 16 bits
// with TPDF dither into a PSRAM FIFO (~300 ms), and the A2DP data callback of the Bluedroid
// internal SBC encoder pulls from that FIFO, filling silence when it runs dry.
//
// The sink dithers (SINK_CAP_DITHERS: the player's DSP stays at Q31, one dither in total) and
// handles the volume (SINK_CAP_HW_VOLUME): bt.c sends it to headphones with AVRCP absolute
// volume and sets the sink gain to 0 dB, or sets the sink gain to the volume for headphones
// without it. The gain is applied before the dither, in the same pass.
#include <stdatomic.h>
#include <string.h>

#include "bt_internal.h"
#include "bt_volume.h"
#include "core/base.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static const char *TAG = "bt_sink";

static pcm_fifo_t s_fifo;
static bool s_fifo_ready;
static SemaphoreHandle_t s_space;  // given by the consumer after it frees space
static atomic_bool s_open;
static atomic_bool s_paused;
static _Atomic uint32_t s_last_write_ms;
static _Atomic int32_t s_gain_q30 = PCM_FIFO_GAIN_UNITY;
static atomic_bool s_discard;
static uint32_t s_dither = 0x1234567u;  // audio task only
static audio_sink_t s_sink;

static uint32_t now_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

// ------------------------------------------------------------------ lifecycle ----

int bt_sink_init(void) {
    if (s_fifo_ready) return CORE_OK;
    int rc = pcm_fifo_init(&s_fifo, BT_FIFO_CAPACITY_FRAMES, BT_FIFO_LIMIT_FRAMES, BT_FIFO_PREBUFFER_FRAMES);
    if (rc) {
        ESP_LOGE(TAG, "FIFO allocation failed: %s", core_err_name(rc));
        return rc;
    }
    s_space = xSemaphoreCreateBinary();
    if (!s_space) {
        pcm_fifo_free(&s_fifo);
        return CORE_ENOMEM;
    }
    atomic_store(&s_open, false);
    atomic_store(&s_paused, false);
    atomic_store(&s_discard, false);
    atomic_store(&s_gain_q30, PCM_FIFO_GAIN_UNITY);
    s_fifo_ready = true;
    return CORE_OK;
}

void bt_sink_deinit(void) {
    if (!s_fifo_ready) return;
    atomic_store(&s_open, false);
    s_fifo_ready = false;
    pcm_fifo_free(&s_fifo);
    if (s_space) {
        vSemaphoreDelete(s_space);
        s_space = NULL;
    }
}

bool bt_sink_is_open(void) { return atomic_load(&s_open); }

void bt_sink_set_gain_db(float db) { atomic_store(&s_gain_q30, bt_volume_gain_q30(db)); }

void bt_sink_discard(void) { atomic_store(&s_discard, true); }
bool bt_sink_is_paused(void) { return atomic_load(&s_paused); }

void bt_sink_get_stats(bt_audio_stats_t *out) {
    if (!out) return;
    if (!s_fifo_ready) return;
    out->underruns = atomic_load_explicit(&s_fifo.underruns, memory_order_relaxed);
    out->underrun_frames = atomic_load_explicit(&s_fifo.underrun_frames, memory_order_relaxed);
    out->fifo_frames = pcm_fifo_level(&s_fifo);
    out->fifo_limit_frames = s_fifo.limit;
}

// ------------------------------------------------------------ A2DP callback ----

int32_t bt_sink_data_cb(uint8_t *buf, int32_t len) {
    // len < 0 is the stack's "flush" hint when the stream stops or suspends. The FIFO holds
    // the player's audio, which must survive a pause (suspend) untouched, so nothing is
    // dropped here; the player flushes through the sink when it seeks or skips.
    if (!buf || len <= 0) return 0;
    uint32_t frames = (uint32_t)len / 4u;
    if (!s_fifo_ready || !atomic_load(&s_open) || atomic_load(&s_paused)) {
        memset(buf, 0, (size_t)len);
        return len;
    }
    if (atomic_exchange(&s_discard, false)) pcm_fifo_discard(&s_fifo);
    bool idle = (uint32_t)(now_ms() - atomic_load(&s_last_write_ms)) > BT_PRODUCER_IDLE_MS;
    pcm_fifo_read(&s_fifo, (int16_t *)(void *)buf, frames, idle);
    if ((uint32_t)len > frames * 4u) memset(buf + frames * 4u, 0, (size_t)len - frames * 4u);
    xSemaphoreGive(s_space);
    // Always report the full length: a short read makes the encoder log an underflow and
    // keep a partial residue; silence here keeps the SBC frame timing regular.
    return len;
}

// ------------------------------------------------------------------ sink ops ----

static int bts_negotiate(audio_sink_t *s, const audio_format_t *src, audio_format_t *out) {
    (void)s;
    if (!src || !out) return CORE_EINVAL;
    if (!src->sample_rate || !src->channels) return CORE_EINVAL;
    // The player resamples to 44.1 kHz (decimation for hi-res, docs/ARCHITECTURE.md) and
    // upmixes mono. DoP cannot be sent over Bluetooth.
    out->sample_rate = BT_SAMPLE_RATE;
    out->channels = 2;
    out->bits = 16;
    out->dop = false;
    return CORE_OK;
}

static int bts_open(audio_sink_t *s, const audio_format_t *fmt) {
    (void)s;
    if (!fmt) return CORE_EINVAL;
    if (!s_fifo_ready) return CORE_EINVAL;
    if (fmt->sample_rate != BT_SAMPLE_RATE || fmt->channels != 2 || fmt->dop) return CORE_EUNSUPPORTED;
    if (atomic_load(&s_open)) return CORE_OK;  // next track in the same format: gapless
    pcm_fifo_flush(&s_fifo);
    s_dither = 0x1234567u;
    atomic_store(&s_last_write_ms, now_ms());
    atomic_store(&s_open, true);
    bt_core_sink_open(true);
    return CORE_OK;
}

static int32_t bts_write(audio_sink_t *s, const int32_t *pcm, uint32_t frames, uint32_t timeout_ms) {
    (void)s;
    if (!s_fifo_ready || !atomic_load(&s_open)) return CORE_EINVAL;
    if (!frames) return 0;
    if (!pcm) return CORE_EINVAL;
    int64_t deadline = esp_timer_get_time() + (int64_t)timeout_ms * 1000;
    uint32_t done = 0;
    for (;;) {
        done += pcm_fifo_write_q31_gain(&s_fifo, pcm + (size_t)done * 2u, frames - done, &s_dither,
                                        atomic_load(&s_gain_q30));
        if (done >= frames) break;
        int64_t left_us = deadline - esp_timer_get_time();
        if (left_us <= 0) break;
        // FIFO full (normal while streaming, or the stream is not running yet): wait for the
        // consumer to free space, in slices so the deadline is honoured.
        uint32_t wait_ms = (uint32_t)(left_us / 1000);
        if (wait_ms > 20) wait_ms = 20;
        xSemaphoreTake(s_space, pdMS_TO_TICKS(wait_ms) + 1);
    }
    if (done) atomic_store(&s_last_write_ms, now_ms());
    return (int32_t)done;
}

static void bts_pause(audio_sink_t *s, bool paused) {
    (void)s;
    if (atomic_exchange(&s_paused, paused) == paused) return;
    bt_core_sink_paused(paused);
}

static void bts_flush(audio_sink_t *s) {
    (void)s;
    if (s_fifo_ready) pcm_fifo_flush(&s_fifo);
}

static int bts_set_volume_db(audio_sink_t *s, float db) {
    (void)s;
    // Headphones with absolute volume get it over AVRCP, others through the sink gain (bt.c
    // decides; until then the gain keeps its last value).
    bt_core_volume(db);
    return CORE_OK;
}

static uint32_t bts_buffered_frames(audio_sink_t *s) {
    (void)s;
    return s_fifo_ready ? pcm_fifo_level(&s_fifo) : 0;
}

static void bts_describe(audio_sink_t *s, char *out, size_t out_size) {
    (void)s;
    if (!out || !out_size) return;
    bt_core_describe(out, out_size);
    if (!out[0]) core_strlcpy(out, "Bluetooth", out_size);
}

static void bts_close(audio_sink_t *s) {
    (void)s;
    if (!atomic_exchange(&s_open, false)) return;
    atomic_store(&s_paused, false);
    if (s_fifo_ready) pcm_fifo_flush(&s_fifo);
    bt_core_sink_open(false);
}

audio_sink_t *bt_audio_sink(void) {
    if (!bt_audio_is_initialized() || !s_fifo_ready) return NULL;
    s_sink.name = "bluetooth";
    s_sink.caps = SINK_CAP_HW_VOLUME | SINK_CAP_DITHERS;
    s_sink.ctx = NULL;
    s_sink.negotiate = bts_negotiate;
    s_sink.open = bts_open;
    s_sink.write = bts_write;
    s_sink.pause = bts_pause;
    s_sink.flush = bts_flush;
    s_sink.set_volume_db = bts_set_volume_db;
    s_sink.buffered_frames = bts_buffered_frames;
    s_sink.describe = bts_describe;
    s_sink.close = bts_close;
    return &s_sink;
}
