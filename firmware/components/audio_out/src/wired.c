// SPDX-License-Identifier: Apache-2.0
// Wired output: ESP32 I2S0 as master (Philips, 32-bit slots, APLL clock, DMA 4 x 480 frames)
// into a PCM5102A (Lite) or a CS43131/CS43198 (Pro audio boards).
//
// The DAC follows the source rate (no resampling): open() switches clocks between tracks with
// a pop-free sequence, pause() lets the DMA play out and then mutes, flush() drops what is
// queued. Q31 samples go to the 32-bit slots unchanged, so 16/24/32-bit sources reach the DAC
// bit-exact when the DSP is bypassed.
#include <string.h>

#include "audio_out.h"
#include "core/base.h"
#include "cs4313x.h"
#include "driver/gpio.h"
#include "driver/i2s_std.h"
#include "esp_clock_output.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "wired_plan.h"

static const char *TAG = "wired";

// How MCLK reaches the CS4313x (see wired_plan.h). The default routes the I2S0 MCLK itself
// to CLK_OUT1/GPIO0, which keeps 176.4/192 kHz possible. Build with
// -DAUDIO_OUT_MCLK_VIA_APLL=1 to let the IDF 6.1 driver route the APLL to the pin instead.
// Which of the two gives the exact 22.5792/24.576 MHz on the pin must be confirmed with a
// frequency counter on the first Pro board (see the log line printed at the first open).
#ifndef AUDIO_OUT_MCLK_VIA_APLL
#define AUDIO_OUT_MCLK_VIA_APLL 0
#endif

#define I2S_PORT I2S_NUM_0  // CLK_OUT1 can only carry the I2S0 clock
#define DMA_DESC_NUM 4
#define DMA_FRAME_NUM 480
#define DMA_TOTAL_FRAMES (DMA_DESC_NUM * DMA_FRAME_NUM)
#define MUTE_SETTLE_MS 20   // PCM5102A soft-mute ramp / CS4313x zero-cross mute before cutting audio
#define XSMT_RELOCK_MS 5    // PCM5102A: zeros play this long after a clock change before XSMT goes high
#define PAUSED_WRITE_SLEEP_MS 10

typedef struct {
    audio_sink_t sink;
    const board_config_t *board;
    board_dac_t dac;
    wired_mclk_route_t route;
    cs4313x_t *cs;
    i2s_chan_handle_t tx;
    esp_clock_output_mapping_handle_t mclk_out;
    bool enabled;      // I2S channel running
    bool paused;
    bool muted;
    bool gpio_ready;
    audio_format_t fmt;
    wired_clock_plan_t plan;
    uint8_t vol_code;
    // Playback level estimate: frames queued in DMA ahead of the DAC. The DMA drains at
    // exactly the sample rate, so a leaky bucket (level at time t) is accurate enough for
    // buffered_frames() and for waiting until the tail of a track has been played.
    int64_t lvl_us;
    uint32_t lvl_frames;
} wired_t;

static const uint8_t k_zeros[512];

// ------------------------------------------------------------------ helpers ----

static void sleep_ms(uint32_t ms) { vTaskDelay(pdMS_TO_TICKS(ms) + 1); }

static uint32_t level_now(wired_t *w) {
    if (!w->enabled || !w->plan.sample_rate) return 0;
    int64_t dt = esp_timer_get_time() - w->lvl_us;
    if (dt < 0) dt = 0;
    uint64_t played = (uint64_t)dt * w->plan.sample_rate / 1000000u;
    return played >= w->lvl_frames ? 0 : w->lvl_frames - (uint32_t)played;
}

static void level_set(wired_t *w, uint32_t frames) {
    w->lvl_frames = frames > DMA_TOTAL_FRAMES ? DMA_TOTAL_FRAMES : frames;
    w->lvl_us = esp_timer_get_time();
}

// Wait until everything written so far has left the DMA (bounded: 1920 frames).
static void drain(wired_t *w) {
    uint32_t lvl = level_now(w);
    if (!lvl || !w->plan.sample_rate) return;
    sleep_ms((uint32_t)((uint64_t)lvl * 1000u / w->plan.sample_rate) + 2);
}

static void gpio_out(int8_t pin, int level) {
    if (pin >= 0) gpio_set_level((gpio_num_t)pin, level);
}

static void gpio_setup(wired_t *w) {
    if (w->gpio_ready) return;
    uint64_t mask = 0;
    if (w->dac == BOARD_DAC_PCM5102A && w->board->audio.dac_mute >= 0) mask |= 1ULL << w->board->audio.dac_mute;
    if (w->board->audio.amp_enable >= 0) mask |= 1ULL << w->board->audio.amp_enable;
    if (mask) {
        gpio_config_t io = {
            .pin_bit_mask = mask,
            .mode = GPIO_MODE_OUTPUT,
            .pull_up_en = GPIO_PULLUP_DISABLE,
            .pull_down_en = GPIO_PULLDOWN_DISABLE,
            .intr_type = GPIO_INTR_DISABLE,
        };
        if (gpio_config(&io) != ESP_OK) ESP_LOGW(TAG, "GPIO setup failed");
    }
    if (w->dac == BOARD_DAC_PCM5102A) gpio_out(w->board->audio.dac_mute, 0);  // XSMT low = muted
    gpio_out(w->board->audio.amp_enable, 0);
    w->gpio_ready = true;
}

static void dac_mute(wired_t *w, bool mute, bool settle) {
    if (w->muted == mute) return;
    if (w->dac == BOARD_DAC_PCM5102A) {
        gpio_out(w->board->audio.dac_mute, mute ? 0 : 1);  // XSMT: soft mute ramp inside the DAC
    } else if (w->cs && cs4313x_running(w->cs)) {
        cs4313x_mute(w->cs, mute);
    }
    w->muted = mute;
    if (mute && settle) sleep_ms(MUTE_SETTLE_MS);
}

static i2s_std_clk_config_t clk_config(const wired_clock_plan_t *p) {
    i2s_std_clk_config_t c = I2S_STD_CLK_DEFAULT_CONFIG(p->sample_rate);
    // APLL: exact 44.1/48 kHz families and a MCLK usable by the CS4313x. It must stay owned
    // by this channel alone, otherwise the driver cannot retune it (esp_clk_tree_apll_freq_set).
    c.clk_src = I2S_CLK_SRC_APLL;
    c.mclk_multiple = (i2s_mclk_multiple_t)p->i2s_mclk_multiple;
    return c;
}

// Fill every DMA buffer with silence (the channel must be disabled). After enable the DAC
// first hears these zeros, then the new audio: no stale samples, no click.
static void preload_zeros(wired_t *w) {
    size_t total = (size_t)DMA_TOTAL_FRAMES * WIRED_FRAME_BYTES, done = 0;
    while (done < total) {
        size_t chunk = total - done < sizeof k_zeros ? total - done : sizeof k_zeros;
        size_t got = 0;
        if (i2s_channel_preload_data(w->tx, k_zeros, chunk, &got) != ESP_OK || got == 0) break;
        done += got;
    }
}

static int channel_enable(wired_t *w) {
    preload_zeros(w);
    esp_err_t err = i2s_channel_enable(w->tx);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "I2S enable: %s", esp_err_to_name(err));
        return CORE_EIO;
    }
    w->enabled = true;
    level_set(w, DMA_TOTAL_FRAMES);
    return CORE_OK;
}

static void log_clocks(wired_t *w) {
    i2s_chan_info_t info;
    if (i2s_channel_get_info(w->tx, &info) != ESP_OK) return;
    ESP_LOGI(TAG, "%u Hz: APLL %lu Hz, I2S MCLK %lu Hz, BCK %lu Hz, DAC MCLK pin %s (expected %lu Hz)",
             (unsigned)w->plan.sample_rate, (unsigned long)info.sclk_hz, (unsigned long)info.mclk_hz,
             (unsigned long)info.bclk_hz,
             w->route == WIRED_MCLK_ROUTE_I2S0   ? "= I2S0 clock"
             : w->route == WIRED_MCLK_ROUTE_APLL ? "= APLL"
                                                 : "unused",
             (unsigned long)w->plan.dac_mclk_hz);
}

static int channel_create(wired_t *w, const wired_clock_plan_t *plan) {
    const board_config_t *b = w->board;
    i2s_chan_config_t cc = I2S_CHANNEL_DEFAULT_CONFIG(I2S_PORT, I2S_ROLE_MASTER);
    cc.dma_desc_num = DMA_DESC_NUM;
    cc.dma_frame_num = DMA_FRAME_NUM;
    cc.auto_clear_after_cb = true;  // silence, not repeated audio, when the writer falls behind
    esp_err_t err = i2s_new_channel(&cc, &w->tx, NULL);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "I2S channel: %s", esp_err_to_name(err));
        w->tx = NULL;
        return CORE_EIO;
    }
    bool apll_pin = w->route == WIRED_MCLK_ROUTE_APLL && b->audio.mclk >= 0;
    i2s_std_config_t sc = {
        .clk_cfg = clk_config(plan),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg =
            {
                .mclk = apll_pin ? (gpio_num_t)b->audio.mclk : I2S_GPIO_UNUSED,
                .bclk = (gpio_num_t)b->audio.bck,
                .ws = (gpio_num_t)b->audio.ws,
                .dout = (gpio_num_t)b->audio.dout,
                .din = I2S_GPIO_UNUSED,
                .invert_flags = {.mclk_inv = false, .bclk_inv = false, .ws_inv = false},
            },
    };
    sc.slot_cfg.slot_bit_width = I2S_SLOT_BIT_WIDTH_32BIT;
    err = i2s_channel_init_std_mode(w->tx, &sc);
    if (err == ESP_OK && w->route == WIRED_MCLK_ROUTE_I2S0 && b->audio.mclk >= 0) {
        // CLK_OUT1 = I2S0 clock: the pin carries the I2S MCLK (fI2S) itself.
        err = esp_clock_output_start(CLKOUT_SIG_I2S0, (gpio_num_t)b->audio.mclk, &w->mclk_out);
        if (err != ESP_OK) ESP_LOGE(TAG, "MCLK output on GPIO%d: %s", b->audio.mclk, esp_err_to_name(err));
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "I2S init: %s", esp_err_to_name(err));
        i2s_del_channel(w->tx);
        w->tx = NULL;
        return CORE_EIO;
    }
    w->plan = *plan;
    log_clocks(w);
    return CORE_OK;
}

static void channel_destroy(wired_t *w) {
    if (!w->tx) return;
    if (w->enabled) i2s_channel_disable(w->tx);
    w->enabled = false;
    if (w->mclk_out) {
        esp_clock_output_stop(w->mclk_out);
        w->mclk_out = NULL;
    }
    i2s_del_channel(w->tx);
    w->tx = NULL;
}

// ------------------------------------------------------------------ sink ops ----

static int wired_negotiate_op(audio_sink_t *s, const audio_format_t *src, audio_format_t *out) {
    wired_t *w = (wired_t *)s->ctx;
    return wired_negotiate(w->dac, w->board->audio.max_sample_rate, w->route, src, out);
}

static int first_start(wired_t *w, const wired_clock_plan_t *plan) {
    gpio_setup(w);
    int rc;
    if (w->cs) {
        // Needs no MCLK: reset, identify, static setup with the output powered down.
        rc = cs4313x_probe(w->cs);
        if (rc) return rc;
    }
    rc = channel_create(w, plan);
    if (rc) return rc;
    rc = channel_enable(w);
    if (rc) goto fail;
    if (w->cs) {
        cs4313x_set_volume(w->cs, w->vol_code);
        rc = cs4313x_start(w->cs, plan);
        if (rc) goto fail;
    } else {
        sleep_ms(XSMT_RELOCK_MS);
    }
    gpio_out(w->board->audio.amp_enable, 1);
    return CORE_OK;
fail:
    channel_destroy(w);
    return rc;
}

static int rate_change(wired_t *w, const wired_clock_plan_t *plan) {
    // Let the tail of the previous track play (auto-clear sends zeros after it), then mute.
    drain(w);
    dac_mute(w, true, true);
    if (w->cs) {
        // Example 5-16: PCM power-down and MCLK_INT to RCO before the ESP32 touches MCLK.
        int rc = cs4313x_stop(w->cs);
        if (rc) ESP_LOGW(TAG, "DAC stop: %s", core_err_name(rc));
    }
    i2s_std_clk_config_t clk = clk_config(plan);
    esp_err_t err = ESP_OK;
    if (w->enabled) err = i2s_channel_disable(w->tx);  // not enabled after an earlier failure
    w->enabled = false;
    if (err == ESP_OK) err = i2s_channel_reconfig_std_clock(w->tx, &clk);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "clock switch to %u Hz: %s", (unsigned)plan->sample_rate, esp_err_to_name(err));
        return CORE_EIO;
    }
    w->plan = *plan;
    int rc = channel_enable(w);
    if (rc) return rc;
    log_clocks(w);
    if (w->cs) {
        // After an I2C failure the driver forgets the chip; probing again resets it.
        rc = cs4313x_probe(w->cs);
        if (!rc) rc = cs4313x_start(w->cs, plan);
        if (rc) return rc;
    } else {
        sleep_ms(XSMT_RELOCK_MS);  // PCM5102A re-locks its PLL on the new BCK while zeros play
    }
    return CORE_OK;
}

static int wired_open(audio_sink_t *s, const audio_format_t *fmt) {
    wired_t *w = (wired_t *)s->ctx;
    if (!fmt) return CORE_EINVAL;
    if (fmt->dop || fmt->channels != 2) return CORE_EUNSUPPORTED;
    if (!wired_rate_supported(w->dac, w->board->audio.max_sample_rate, w->route, fmt->sample_rate))
        return CORE_EUNSUPPORTED;
    wired_clock_plan_t plan;
    int rc = wired_clock_plan(w->dac, w->route, fmt->sample_rate, &plan);
    if (rc) return rc;

    if (w->tx && w->enabled && w->plan.sample_rate == plan.sample_rate) {
        w->fmt = *fmt;  // same clocks (bit depth may differ, the slot is 32 bits anyway): gapless
    } else {
        rc = w->tx ? rate_change(w, &plan) : first_start(w, &plan);
        if (rc) {
            ESP_LOGE(TAG, "open %u Hz failed: %s", (unsigned)fmt->sample_rate, core_err_name(rc));
            return rc;
        }
        w->fmt = *fmt;
    }
    if (!w->paused) dac_mute(w, false, false);
    return CORE_OK;
}

static int32_t wired_write(audio_sink_t *s, const int32_t *pcm, uint32_t frames, uint32_t timeout_ms) {
    wired_t *w = (wired_t *)s->ctx;
    if (!w->enabled) return CORE_EINVAL;
    if (!frames) return 0;
    if (!pcm) return CORE_EINVAL;
    if (w->paused) {
        sleep_ms(timeout_ms < PAUSED_WRITE_SLEEP_MS ? timeout_ms : PAUSED_WRITE_SLEEP_MS);
        return 0;
    }
    // Q31 left-justified in 32-bit slots is exactly what the DAC takes: no conversion.
    // DMA buffers hold whole frames, so the driver never splits a frame across a timeout.
    size_t written = 0;
    esp_err_t err = i2s_channel_write(w->tx, pcm, (size_t)frames * WIRED_FRAME_BYTES, &written, timeout_ms);
    if (err != ESP_OK && err != ESP_ERR_TIMEOUT) {
        ESP_LOGE(TAG, "I2S write: %s", esp_err_to_name(err));
        return CORE_EIO;
    }
    uint32_t done = (uint32_t)(written / WIRED_FRAME_BYTES);
    if (done) level_set(w, level_now(w) + done);
    return (int32_t)done;
}

static void wired_pause(audio_sink_t *s, bool paused) {
    wired_t *w = (wired_t *)s->ctx;
    if (paused == w->paused) return;
    w->paused = paused;
    if (!w->enabled) return;
    if (paused) {
        // Nothing is dropped: what sits in the DMA plays out, then the output is muted while
        // the channel keeps running (auto-clear sends zeros).
        drain(w);
        dac_mute(w, true, false);
    } else {
        dac_mute(w, false, false);
    }
}

static void wired_flush(audio_sink_t *s) {
    wired_t *w = (wired_t *)s->ctx;
    if (!w->enabled) return;
    bool was_muted = w->muted;
    dac_mute(w, true, true);
    // Disable, overwrite every DMA buffer with zeros, enable: the queued audio is gone.
    // MCLK keeps running while the channel is disabled (i2s_common.h), so the CS4313x is safe.
    if (i2s_channel_disable(w->tx) == ESP_OK) {
        w->enabled = false;
        if (channel_enable(w) != CORE_OK) return;
    }
    if (!was_muted && !w->paused) dac_mute(w, false, false);
}

static int wired_set_volume_db(audio_sink_t *s, float db) {
    wired_t *w = (wired_t *)s->ctx;
    if (!w->cs) return -1;  // PCM5102A: no hardware volume, the player uses software volume
    w->vol_code = cs4313x_volume_code(db);
    return cs4313x_set_volume(w->cs, w->vol_code);
}

static uint32_t wired_buffered_frames(audio_sink_t *s) { return level_now((wired_t *)s->ctx); }

static void wired_describe_op(audio_sink_t *s, char *out, size_t out_size) {
    wired_t *w = (wired_t *)s->ctx;
    wired_describe(wired_dac_name(w->dac), w->enabled ? &w->fmt : NULL, out, out_size);
}

static void wired_close(audio_sink_t *s) {
    wired_t *w = (wired_t *)s->ctx;
    if (w->tx) {
        if (w->enabled) dac_mute(w, true, true);
        if (w->cs) cs4313x_stop(w->cs);  // output down, MCLK_INT on RCO before MCLK stops
        gpio_out(w->board->audio.amp_enable, 0);
        channel_destroy(w);
    }
    w->paused = false;
    memset(&w->fmt, 0, sizeof w->fmt);
    memset(&w->plan, 0, sizeof w->plan);
}

// ------------------------------------------------------------------ public ----

audio_sink_t *wired_sink_create(const board_config_t *board, i2c_master_bus_handle_t i2c) {
    if (!board) return NULL;
    board_dac_t dac = board->audio.dac;
    bool cs = wired_dac_takes_mclk(dac);
    if (cs && (!i2c || board->audio.mclk < 0)) {
        ESP_LOGE(TAG, "%s needs the I2C bus and a MCLK pin", wired_dac_name(dac));
        return NULL;
    }
    wired_t *w = (wired_t *)core_calloc(1, sizeof *w);
    if (!w) return NULL;
    w->board = board;
    w->dac = dac;
    w->route = !cs ? WIRED_MCLK_ROUTE_NONE : AUDIO_OUT_MCLK_VIA_APLL ? WIRED_MCLK_ROUTE_APLL : WIRED_MCLK_ROUTE_I2S0;
    w->muted = true;
    w->vol_code = 0x78;  // -60 dB until the player sets a volume (CS4313x reset default)
    if (cs) {
        cs4313x_config_t cc = {
            .bus = i2c,
            .scl_hz = board->i2c.freq_hz,
            .reset_gpio = board->audio.dac_reset,
            .expected = dac,
        };
        if (cs4313x_create(&cc, &w->cs) != CORE_OK) {
            core_free(w);
            return NULL;
        }
    }
    gpio_setup(w);

    audio_sink_t *s = &w->sink;
    s->name = "wired";
    s->caps = SINK_CAP_BITPERFECT | SINK_CAP_RATE_SWITCH | (cs ? SINK_CAP_HW_VOLUME : 0);
    s->ctx = w;
    s->negotiate = wired_negotiate_op;
    s->open = wired_open;
    s->write = wired_write;
    s->pause = wired_pause;
    s->flush = wired_flush;
    s->set_volume_db = wired_set_volume_db;
    s->buffered_frames = wired_buffered_frames;
    s->describe = wired_describe_op;
    s->close = wired_close;
    ESP_LOGI(TAG, "%s, up to %u Hz", wired_dac_name(dac),
             (unsigned)wired_max_rate(dac, board->audio.max_sample_rate, w->route));
    return s;
}

static wired_t *as_wired(const audio_sink_t *s) {
    return (s && s->negotiate == wired_negotiate_op) ? (wired_t *)s->ctx : NULL;
}

void wired_sink_destroy(audio_sink_t *sink) {
    wired_t *w = as_wired(sink);
    if (!w) return;
    wired_close(sink);
    cs4313x_destroy(w->cs);
    core_free(w);
}

const char *wired_sink_dac_name(const audio_sink_t *sink) {
    wired_t *w = as_wired(sink);
    return w ? wired_dac_name(w->dac) : "";
}

void wired_sink_set_dac_reset(audio_sink_t *sink, wired_dac_reset_fn_t fn, void *user) {
    wired_t *w = as_wired(sink);
    if (w && w->cs) cs4313x_set_reset_hook(w->cs, (cs4313x_reset_fn_t)fn, user);
}

int wired_sink_headphones(audio_sink_t *sink, bool *plugged) {
    wired_t *w = as_wired(sink);
    if (!w || !plugged) return CORE_EINVAL;
    if (!w->cs) return CORE_EUNSUPPORTED;
    int rc = cs4313x_probe(w->cs);  // no-op once the chip is known; works without MCLK
    return rc ? rc : cs4313x_hp_detect(w->cs, plugged);
}
