// SPDX-License-Identifier: Apache-2.0
// Host tests for the portable parts of audio_out: wired clock planning and negotiation,
// CS4313x volume codes, SBC arithmetic and the XQ decision, the PCM FIFO, and the Bluetooth
// device memory file.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bt_devices.h"
#include "core/base.h"
#include "core/dsp.h"
#include "pcm_fifo.h"
#include "sbc_info.h"
#include "test.h"
#include "wired_plan.h"

// Test double for the core DSP routine (the real one lives in core_dsp): truncation, which
// makes the FIFO contents predictable. The state is advanced so misuse would be visible.
void pcm_q31_to_s16_dither(const int32_t *in, int16_t *out, size_t samples, uint32_t *state) {
    for (size_t i = 0; i < samples; i++) out[i] = (int16_t)(in[i] >> 16);
    *state += (uint32_t)samples;
}

// ================================================================ wired plan ====

TEST(pcm5102_plans) {
    for (uint32_t i = 0; i < wired_rate_count; i++) {
        wired_clock_plan_t p;
        CHECK_EQ_INT(wired_clock_plan(BOARD_DAC_PCM5102A, WIRED_MCLK_ROUTE_NONE, wired_rates[i], &p), CORE_OK);
        CHECK_EQ_INT(p.i2s_mclk_multiple, 256);
        CHECK_EQ_INT(p.i2s_bclk_div, 4);
        CHECK_EQ_INT(p.dac_mclk_hz, 0);
        CHECK_EQ_INT(p.i2s_mclk_hz, wired_rates[i] * 256u);
    }
    wired_clock_plan_t p;
    CHECK_EQ_INT(wired_clock_plan(BOARD_DAC_PCM5102A, WIRED_MCLK_ROUTE_NONE, 22050, &p), CORE_EUNSUPPORTED);
    CHECK_EQ_INT(wired_clock_plan(BOARD_DAC_PCM5102A, WIRED_MCLK_ROUTE_NONE, 384000, &p), CORE_EUNSUPPORTED);
    CHECK_EQ_INT(wired_clock_plan(BOARD_DAC_PCM5102A, WIRED_MCLK_ROUTE_NONE, 44100, NULL), CORE_EINVAL);
    CHECK_EQ_INT(wired_max_rate(BOARD_DAC_PCM5102A, 192000, WIRED_MCLK_ROUTE_NONE), 192000);
    CHECK_EQ_INT(wired_max_rate(BOARD_DAC_PCM5102A, 96000, WIRED_MCLK_ROUTE_NONE), 96000);
    CHECK(!wired_rate_supported(BOARD_DAC_PCM5102A, 96000, WIRED_MCLK_ROUTE_NONE, 176400));
    CHECK(wired_rate_supported(BOARD_DAC_PCM5102A, 0, WIRED_MCLK_ROUTE_NONE, 192000));
}

TEST(cs43131_plans_i2s0_route) {
    wired_clock_plan_t p;
    CHECK_EQ_INT(wired_clock_plan(BOARD_DAC_CS43131, WIRED_MCLK_ROUTE_I2S0, 44100, &p), CORE_OK);
    CHECK_EQ_INT(p.i2s_mclk_multiple, 512);
    CHECK_EQ_INT(p.i2s_mclk_hz, WIRED_MCLK_22M);
    CHECK_EQ_INT(p.dac_mclk_hz, WIRED_MCLK_22M);
    CHECK_EQ_INT(p.i2s_bclk_div, 8);
    CHECK(p.cs_mclk_22m);
    CHECK_EQ_INT(p.cs_sprate, 0x1);
    CHECK_EQ_INT(p.cs_asp_n, 1);
    CHECK_EQ_INT(p.cs_asp_m, 8);

    CHECK_EQ_INT(wired_clock_plan(BOARD_DAC_CS43131, WIRED_MCLK_ROUTE_I2S0, 176400, &p), CORE_OK);
    CHECK_EQ_INT(p.i2s_mclk_multiple, 128);
    CHECK_EQ_INT(p.i2s_bclk_div, 2);
    CHECK_EQ_INT(p.cs_sprate, 0x5);
    CHECK_EQ_INT(p.cs_asp_m, 2);

    CHECK_EQ_INT(wired_clock_plan(BOARD_DAC_CS43131, WIRED_MCLK_ROUTE_I2S0, 192000, &p), CORE_OK);
    CHECK_EQ_INT(p.dac_mclk_hz, WIRED_MCLK_24M);
    CHECK(!p.cs_mclk_22m);
    CHECK_EQ_INT(p.cs_sprate, 0x6);

    CHECK_EQ_INT(wired_clock_plan(BOARD_DAC_CS43198, WIRED_MCLK_ROUTE_I2S0, 32000, &p), CORE_OK);
    CHECK_EQ_INT(p.i2s_mclk_multiple, 768);
    CHECK_EQ_INT(p.dac_mclk_hz, WIRED_MCLK_24M);
    CHECK_EQ_INT(p.cs_sprate, 0x0);
    CHECK_EQ_INT(p.cs_asp_m, 12);

    CHECK_EQ_INT(wired_clock_plan(BOARD_DAC_CS43131, WIRED_MCLK_ROUTE_I2S0, 48000, &p), CORE_OK);
    CHECK_EQ_INT(p.cs_sprate, 0x2);
    CHECK_EQ_INT(p.cs_asp_m, 8);
    CHECK_EQ_INT(wired_clock_plan(BOARD_DAC_CS43131, WIRED_MCLK_ROUTE_I2S0, 96000, &p), CORE_OK);
    CHECK_EQ_INT(p.cs_sprate, 0x4);
    CHECK_EQ_INT(wired_clock_plan(BOARD_DAC_CS43131, WIRED_MCLK_ROUTE_I2S0, 88200, &p), CORE_OK);
    CHECK_EQ_INT(p.cs_sprate, 0x3);

    // Every rate: MCLK / fs is the I2S multiple and N/M gives 64 SCLK per frame.
    for (uint32_t i = 0; i < wired_rate_count; i++) {
        CHECK_EQ_INT(wired_clock_plan(BOARD_DAC_CS43131, WIRED_MCLK_ROUTE_I2S0, wired_rates[i], &p), CORE_OK);
        CHECK_EQ_INT((uint64_t)p.dac_mclk_hz * p.cs_asp_n / p.cs_asp_m, (uint64_t)wired_rates[i] * 64u);
        CHECK_EQ_INT(p.i2s_mclk_hz, (uint64_t)wired_rates[i] * p.i2s_mclk_multiple);
    }
    CHECK_EQ_INT(wired_clock_plan(BOARD_DAC_CS43131, WIRED_MCLK_ROUTE_NONE, 44100, &p), CORE_EINVAL);
}

TEST(cs43131_plans_apll_route) {
    wired_clock_plan_t p;
    CHECK_EQ_INT(wired_clock_plan(BOARD_DAC_CS43131, WIRED_MCLK_ROUTE_APLL, 44100, &p), CORE_OK);
    CHECK_EQ_INT(p.i2s_mclk_multiple, 256);
    CHECK_EQ_INT(p.i2s_mclk_hz, WIRED_MCLK_22M / 2);
    CHECK_EQ_INT(p.dac_mclk_hz, WIRED_MCLK_22M);
    CHECK_EQ_INT(wired_clock_plan(BOARD_DAC_CS43131, WIRED_MCLK_ROUTE_APLL, 32000, &p), CORE_OK);
    CHECK_EQ_INT(p.i2s_mclk_multiple, 384);
    // BCK would equal the I2S MCLK: impossible on the ESP32.
    CHECK_EQ_INT(wired_clock_plan(BOARD_DAC_CS43131, WIRED_MCLK_ROUTE_APLL, 176400, &p), CORE_EUNSUPPORTED);
    CHECK_EQ_INT(wired_clock_plan(BOARD_DAC_CS43131, WIRED_MCLK_ROUTE_APLL, 192000, &p), CORE_EUNSUPPORTED);
    CHECK_EQ_INT(wired_max_rate(BOARD_DAC_CS43131, 192000, WIRED_MCLK_ROUTE_APLL), 96000);
}

TEST(mclk_family_change) {
    wired_clock_plan_t a, b, c;
    wired_clock_plan(BOARD_DAC_CS43131, WIRED_MCLK_ROUTE_I2S0, 44100, &a);
    wired_clock_plan(BOARD_DAC_CS43131, WIRED_MCLK_ROUTE_I2S0, 176400, &b);
    wired_clock_plan(BOARD_DAC_CS43131, WIRED_MCLK_ROUTE_I2S0, 48000, &c);
    CHECK(!wired_plan_mclk_changes(&a, &b));
    CHECK(wired_plan_mclk_changes(&a, &c));
    CHECK(wired_plan_mclk_changes(&a, NULL));
}

static audio_format_t fmt(uint32_t rate, uint8_t ch, uint8_t bits) {
    audio_format_t f = {rate, ch, bits, false};
    return f;
}

static uint32_t neg_rate(board_dac_t dac, uint32_t max, wired_mclk_route_t route, uint32_t rate) {
    audio_format_t src = fmt(rate, 2, 16), out;
    memset(&out, 0, sizeof out);
    int rc = wired_negotiate(dac, max, route, &src, &out);
    return rc == CORE_OK ? out.sample_rate : 0;
}

TEST(negotiate_rates) {
    const board_dac_t P = BOARD_DAC_PCM5102A;
    const wired_mclk_route_t N = WIRED_MCLK_ROUTE_NONE;
    CHECK_EQ_INT(neg_rate(P, 192000, N, 44100), 44100);
    CHECK_EQ_INT(neg_rate(P, 192000, N, 96000), 96000);
    CHECK_EQ_INT(neg_rate(P, 192000, N, 192000), 192000);
    CHECK_EQ_INT(neg_rate(P, 192000, N, 352800), 176400);  // hi-res above the limit: same family
    CHECK_EQ_INT(neg_rate(P, 192000, N, 384000), 192000);
    CHECK_EQ_INT(neg_rate(P, 96000, N, 192000), 96000);
    CHECK_EQ_INT(neg_rate(P, 96000, N, 176400), 88200);
    CHECK_EQ_INT(neg_rate(P, 192000, N, 22050), 44100);  // low rates: upsample within the family
    CHECK_EQ_INT(neg_rate(P, 192000, N, 11025), 44100);
    CHECK_EQ_INT(neg_rate(P, 192000, N, 8000), 32000);
    CHECK_EQ_INT(neg_rate(P, 192000, N, 16000), 32000);
    CHECK_EQ_INT(neg_rate(P, 192000, N, 24000), 32000);
    CHECK_EQ_INT(neg_rate(P, 192000, N, 64000), 96000);
    CHECK_EQ_INT(neg_rate(P, 192000, N, 37800), 44100);  // other family: nearest above
    CHECK_EQ_INT(neg_rate(P, 192000, N, 500000), 192000);
    CHECK_EQ_INT(neg_rate(BOARD_DAC_CS43131, 192000, WIRED_MCLK_ROUTE_APLL, 192000), 96000);
    CHECK_EQ_INT(neg_rate(BOARD_DAC_CS43131, 192000, WIRED_MCLK_ROUTE_APLL, 176400), 88200);
    CHECK_EQ_INT(neg_rate(BOARD_DAC_CS43131, 192000, WIRED_MCLK_ROUTE_I2S0, 176400), 176400);
}

TEST(negotiate_format_fields) {
    audio_format_t out, src = fmt(48000, 1, 24);
    CHECK_EQ_INT(wired_negotiate(BOARD_DAC_PCM5102A, 192000, WIRED_MCLK_ROUTE_NONE, &src, &out), CORE_OK);
    CHECK_EQ_INT(out.channels, 2);  // mono is upmixed by the player
    CHECK_EQ_INT(out.bits, 24);
    CHECK(!out.dop);
    src = fmt(44100, 2, 8);
    wired_negotiate(BOARD_DAC_PCM5102A, 192000, WIRED_MCLK_ROUTE_NONE, &src, &out);
    CHECK_EQ_INT(out.bits, 16);
    src = fmt(44100, 2, 32);
    wired_negotiate(BOARD_DAC_PCM5102A, 192000, WIRED_MCLK_ROUTE_NONE, &src, &out);
    CHECK_EQ_INT(out.bits, 32);
    src.dop = true;
    CHECK_EQ_INT(wired_negotiate(BOARD_DAC_CS43131, 192000, WIRED_MCLK_ROUTE_I2S0, &src, &out), CORE_EUNSUPPORTED);
    src = fmt(0, 2, 16);
    CHECK_EQ_INT(wired_negotiate(BOARD_DAC_PCM5102A, 192000, WIRED_MCLK_ROUTE_NONE, &src, &out), CORE_EINVAL);
    src = fmt(44100, 3, 16);
    CHECK_EQ_INT(wired_negotiate(BOARD_DAC_PCM5102A, 192000, WIRED_MCLK_ROUTE_NONE, &src, &out), CORE_EINVAL);
    CHECK_EQ_INT(wired_negotiate(BOARD_DAC_PCM5102A, 192000, WIRED_MCLK_ROUTE_NONE, NULL, &out), CORE_EINVAL);
}

TEST(describe_strings) {
    char buf[40];
    audio_format_t f = fmt(96000, 2, 24);
    wired_describe("PCM5102A", &f, buf, sizeof buf);
    CHECK_STR(buf, "PCM5102A 24/96");
    f = fmt(44100, 2, 16);
    wired_describe("CS43131", &f, buf, sizeof buf);
    CHECK_STR(buf, "CS43131 16/44.1");
    wired_describe("CS43131", NULL, buf, sizeof buf);
    CHECK_STR(buf, "CS43131");
    wired_format_khz(22050, buf, sizeof buf);
    CHECK_STR(buf, "22.05");
    wired_format_khz(11025, buf, sizeof buf);
    CHECK_STR(buf, "11.025");
    wired_format_khz(176400, buf, sizeof buf);
    CHECK_STR(buf, "176.4");
    wired_format_khz(8000, buf, sizeof buf);
    CHECK_STR(buf, "8");
    char tiny[6];
    wired_describe("PCM5102A", &f, tiny, sizeof tiny);  // truncates, stays terminated
    CHECK_EQ_INT(strlen(tiny), 5);
    CHECK_STR(wired_dac_name(BOARD_DAC_CS43198), "CS43198");
}

TEST(cs_volume_codes) {
    CHECK_EQ_INT(cs4313x_volume_code(0.0f), 0);
    CHECK_EQ_INT(cs4313x_volume_code(6.0f), 0);
    CHECK_EQ_INT(cs4313x_volume_code(-0.5f), 1);
    CHECK_EQ_INT(cs4313x_volume_code(-0.24f), 0);
    CHECK_EQ_INT(cs4313x_volume_code(-0.26f), 1);
    CHECK_EQ_INT(cs4313x_volume_code(-60.0f), 0x78);
    CHECK_EQ_INT(cs4313x_volume_code(-126.9f), 0xFE);
    CHECK_EQ_INT(cs4313x_volume_code(-127.0f), 0xFE);
    CHECK_EQ_INT(cs4313x_volume_code(-300.0f), 0xFE);
    CHECK_EQ_INT(cs4313x_volume_code(-INFINITY), CS4313X_VOLUME_MUTE);
    CHECK_EQ_INT(cs4313x_volume_code(NAN), CS4313X_VOLUME_MUTE);
    CHECK_NEAR(cs4313x_volume_db(0x78), -60.0, 1e-6);
    CHECK_NEAR(cs4313x_volume_db(1), -0.5, 1e-6);
    CHECK(isinf(cs4313x_volume_db(CS4313X_VOLUME_MUTE)));
    for (int code = 0; code < 0xFF; code++) {
        CHECK_EQ_INT(cs4313x_volume_code(cs4313x_volume_db((uint8_t)code)), code);  // round trip
    }
}

// ===================================================================== SBC ====

static sbc_params_t sbc(uint32_t rate, sbc_mode_t mode, uint8_t bp) {
    sbc_params_t p = {rate, mode, 16, 8, bp};
    return p;
}

TEST(sbc_frame_and_bitrate) {
    sbc_params_t p = sbc(44100, SBC_MODE_JOINT, 53);
    CHECK_EQ_INT(sbc_frame_length(&p), 119);
    CHECK_EQ_INT(sbc_bitrate_bps(&p), 327993);
    p = sbc(44100, SBC_MODE_DUAL, 38);
    CHECK_EQ_INT(sbc_frame_length(&p), 164);
    CHECK_EQ_INT(sbc_bitrate_bps(&p), 452025);
    p = sbc(48000, SBC_MODE_DUAL, 38);
    CHECK_EQ_INT(sbc_bitrate_bps(&p), 492000);
    p = sbc(44100, SBC_MODE_DUAL, 47);
    CHECK_EQ_INT(sbc_bitrate_bps(&p) / 1000, 551);  // SBC-XQ+ from docs/RESEARCH.md 4.5
    p = sbc(44100, SBC_MODE_MONO, 31);
    CHECK_EQ_INT(sbc_frame_length(&p), 70);
    p = sbc(44100, SBC_MODE_STEREO, 53);
    CHECK_EQ_INT(sbc_frame_length(&p), 118);
    p = sbc(44100, SBC_MODE_JOINT, 0);
    CHECK_EQ_INT(sbc_frame_length(&p), 0);
    p = sbc(22050, SBC_MODE_JOINT, 53);
    CHECK_EQ_INT(sbc_bitrate_bps(&p), 0);
    p = sbc(44100, SBC_MODE_JOINT, 53);
    p.blocks = 5;
    CHECK_EQ_INT(sbc_frame_length(&p), 0);
    CHECK_EQ_INT(sbc_frame_length(NULL), 0);
    CHECK_STR(sbc_mode_name(SBC_MODE_DUAL), "Dual Channel");
    CHECK_STR(sbc_mode_name(SBC_MODE_JOINT), "Joint Stereo");
}

TEST(sbc_cie_decode) {
    sbc_cie_t c;
    sbc_xq_config(&c);
    sbc_params_t p;
    CHECK(sbc_params_from_cie(&c, &p));
    CHECK_EQ_INT(p.sample_rate, 44100);
    CHECK_EQ_INT(p.mode, SBC_MODE_DUAL);
    CHECK_EQ_INT(p.blocks, 16);
    CHECK_EQ_INT(p.subbands, 8);
    CHECK_EQ_INT(c.min_bitpool, 38);
    CHECK_EQ_INT(c.max_bitpool, 38);
    sbc_joint_config(&c);
    CHECK(sbc_params_from_cie(&c, &p));
    CHECK_EQ_INT(p.mode, SBC_MODE_JOINT);
    CHECK_EQ_INT(c.max_bitpool, 53);
    c.ch_mode = SBC_CIE_CH_JOINT | SBC_CIE_CH_DUAL;  // capabilities, not a configuration
    CHECK(!sbc_params_from_cie(&c, &p));
    c.ch_mode = 0;
    CHECK(!sbc_params_from_cie(&c, &p));
    CHECK(!sbc_params_from_cie(NULL, &p));
}

TEST(sbc_bluedroid_bitpool_search) {
    sbc_params_t joint = sbc(44100, SBC_MODE_JOINT, 0), dual = sbc(44100, SBC_MODE_DUAL, 0);
    CHECK_EQ_INT(sbc_bluedroid_bitpool(&joint, 2, 53), 53);   // default: 328 kbps
    CHECK_EQ_INT(sbc_bluedroid_bitpool(&dual, 2, 53), 26);    // Dual at 328 kbps is worse than Joint 53
    CHECK_EQ_INT(sbc_bluedroid_bitpool(&dual, 38, 38), 38);   // XQ: the pinned range forces 38
    CHECK_EQ_INT(sbc_bluedroid_bitpool(&joint, 2, 35), 35);   // sink with a small max bitpool
    CHECK_EQ_INT(sbc_bluedroid_bitpool(&dual, 47, 47), 47);
    uint8_t bp = sbc_bluedroid_bitpool(&joint, 2, 2);
    CHECK(bp <= 2);
    CHECK_EQ_INT(sbc_bluedroid_bitpool(&joint, 10, 5), 0);    // invalid range
    sbc_params_t bad = sbc(12345, SBC_MODE_JOINT, 0);
    CHECK_EQ_INT(sbc_bluedroid_bitpool(&bad, 2, 53), 0);
}

TEST(sbc_xq_caps) {
    sbc_cie_t caps = {0x3, 0xF, 0xF, 0x3, 0x3, 2, 53};  // a typical sink
    CHECK(sbc_caps_allow_xq(&caps));
    caps.max_bitpool = 37;  // Samsung Gear IconX
    CHECK(!sbc_caps_allow_xq(&caps));
    caps.max_bitpool = 39;  // Bluedio T
    CHECK(sbc_caps_allow_xq(&caps));
    caps.ch_mode = SBC_CIE_CH_JOINT | SBC_CIE_CH_STEREO;
    CHECK(!sbc_caps_allow_xq(&caps));
    caps.ch_mode = 0xF;
    caps.samp_freq = SBC_CIE_SF_48K;
    CHECK(!sbc_caps_allow_xq(&caps));
    caps.samp_freq = 0x3;
    caps.min_bitpool = 40;
    caps.max_bitpool = 60;
    CHECK(!sbc_caps_allow_xq(&caps));
    CHECK(!sbc_caps_allow_xq(NULL));
}

// ================================================================= PCM FIFO ====

static void fill_seq(int16_t *buf, uint32_t frames, int16_t start) {
    for (uint32_t i = 0; i < frames; i++) {
        buf[2 * i] = (int16_t)(start + (int16_t)i);
        buf[2 * i + 1] = (int16_t)-(start + (int16_t)i);
    }
}

TEST(fifo_init_and_limits) {
    pcm_fifo_t f;
    CHECK_EQ_INT(pcm_fifo_init(&f, 1000, 0, 100), CORE_OK);
    CHECK_EQ_INT(f.capacity, 1024);
    CHECK_EQ_INT(f.limit, 1024);
    CHECK_EQ_INT(pcm_fifo_free_frames(&f), 1024);
    pcm_fifo_free(&f);
    CHECK_EQ_INT(pcm_fifo_init(&f, 16, 12, 4), CORE_OK);
    int16_t in[40];
    fill_seq(in, 20, 1);
    CHECK_EQ_INT(pcm_fifo_write_s16(&f, in, 20), 12);  // stops at the limit
    CHECK_EQ_INT(pcm_fifo_level(&f), 12);
    CHECK_EQ_INT(pcm_fifo_free_frames(&f), 0);
    CHECK_EQ_INT(pcm_fifo_write_s16(&f, in, 1), 0);
    pcm_fifo_free(&f);
    CHECK_EQ_INT(pcm_fifo_init(&f, 1, 0, 0), CORE_EINVAL);
    CHECK_EQ_INT(pcm_fifo_init(NULL, 16, 0, 0), CORE_EINVAL);
}

TEST(fifo_wraparound) {
    pcm_fifo_t f;
    CHECK_EQ_INT(pcm_fifo_init(&f, 16, 16, 1), CORE_OK);
    int16_t in[64], out[64];
    int16_t next = 1, expect = 1;
    for (int round = 0; round < 20; round++) {
        uint32_t n = 3u + (uint32_t)(round * 7) % 11u;  // 3..13 frames, crosses the end often
        fill_seq(in, n, next);
        CHECK_EQ_INT(pcm_fifo_write_s16(&f, in, n), n);
        next = (int16_t)(next + (int16_t)n);
        CHECK_EQ_INT(pcm_fifo_read(&f, out, n, false), n);
        for (uint32_t i = 0; i < n; i++) {
            CHECK_EQ_INT(out[2 * i], expect);
            CHECK_EQ_INT(out[2 * i + 1], -expect);
            expect++;
        }
    }
    CHECK_EQ_INT(f.underruns, 0);
    pcm_fifo_free(&f);
}

TEST(fifo_prebuffer_and_underrun) {
    pcm_fifo_t f;
    CHECK_EQ_INT(pcm_fifo_init(&f, 64, 64, 8), CORE_OK);
    int16_t in[40], out[40];
    fill_seq(in, 4, 100);
    pcm_fifo_write_s16(&f, in, 4);
    memset(out, 0x55, sizeof out);
    CHECK_EQ_INT(pcm_fifo_read(&f, out, 10, false), 0);  // below the prebuffer level: silence
    CHECK_EQ_INT(out[0], 0);
    CHECK_EQ_INT(out[19], 0);
    CHECK_EQ_INT(f.underruns, 0);  // not playing yet: not an underrun
    fill_seq(in, 4, 104);
    pcm_fifo_write_s16(&f, in, 4);
    CHECK_EQ_INT(pcm_fifo_read(&f, out, 10, false), 8);  // plays, then runs dry
    CHECK_EQ_INT(out[0], 100);
    CHECK_EQ_INT(out[14], 107);
    CHECK_EQ_INT(out[16], 0);
    CHECK_EQ_INT(f.underruns, 1);
    CHECK_EQ_INT(f.underrun_frames, 2);
    CHECK_EQ_INT(f.frames_out, 8);
    // After the underrun it waits for the prebuffer again.
    fill_seq(in, 3, 200);
    pcm_fifo_write_s16(&f, in, 3);
    CHECK_EQ_INT(pcm_fifo_read(&f, out, 2, false), 0);
    CHECK_EQ_INT(f.underruns, 1);
    // End of stream: the producer is idle, the tail drains without counting an underrun.
    CHECK_EQ_INT(pcm_fifo_read(&f, out, 10, true), 3);
    CHECK_EQ_INT(out[0], 200);
    CHECK_EQ_INT(f.underruns, 1);
    pcm_fifo_reset_stats(&f);
    CHECK_EQ_INT(f.underruns, 0);
    pcm_fifo_free(&f);
}

TEST(fifo_flush) {
    pcm_fifo_t f;
    CHECK_EQ_INT(pcm_fifo_init(&f, 64, 64, 4), CORE_OK);
    int16_t in[80], out[80];
    fill_seq(in, 20, 1);
    pcm_fifo_write_s16(&f, in, 20);
    CHECK_EQ_INT(pcm_fifo_read(&f, out, 5, false), 5);
    pcm_fifo_flush(&f);
    CHECK_EQ_INT(pcm_fifo_level(&f), 0);  // reported before the consumer applied it
    fill_seq(in, 6, 500);
    pcm_fifo_write_s16(&f, in, 6);
    CHECK_EQ_INT(pcm_fifo_level(&f), 6);
    CHECK_EQ_INT(pcm_fifo_read(&f, out, 6, false), 6);  // only the audio written after the flush
    CHECK_EQ_INT(out[0], 500);
    CHECK_EQ_INT(out[10], 505);
    CHECK_EQ_INT(pcm_fifo_level(&f), 0);
    CHECK_EQ_INT(f.underruns, 0);
    // A flush on an empty FIFO and a double flush are harmless.
    pcm_fifo_flush(&f);
    pcm_fifo_flush(&f);
    CHECK_EQ_INT(pcm_fifo_read(&f, out, 4, true), 0);
    pcm_fifo_free(&f);
}

TEST(fifo_q31_conversion) {
    pcm_fifo_t f;
    CHECK_EQ_INT(pcm_fifo_init(&f, 8, 8, 1), CORE_OK);
    int32_t q31[12] = {0x12340000, -0x10000, INT32_MAX, INT32_MIN, 0, 0x7FFF0000,
                       0x00010000, -0x7FFF0000, 1, -1, 0x40000000, -0x40000000};
    uint32_t dither = 0;
    CHECK_EQ_INT(pcm_fifo_write_q31(&f, q31, 6, &dither), 6);
    CHECK_EQ_INT(dither, 12);
    CHECK_EQ_INT(pcm_fifo_write_q31(&f, q31, 6, &dither), 2);  // wraps and stops at the limit
    int16_t out[16];
    CHECK_EQ_INT(pcm_fifo_read(&f, out, 8, false), 8);
    CHECK_EQ_INT(out[0], 0x1234);
    CHECK_EQ_INT(out[1], -1);
    CHECK_EQ_INT(out[2], 32767);
    CHECK_EQ_INT(out[3], -32768);
    CHECK_EQ_INT(out[12], 0x1234);
    CHECK_EQ_INT(pcm_fifo_write_q31(&f, NULL, 2, &dither), 0);
    CHECK_EQ_INT(pcm_fifo_write_q31(&f, q31, 2, NULL), 0);
    pcm_fifo_free(&f);
}

// Pseudo-random interleaving of writes, reads and flushes. Invariant: the consumer only ever
// sees an increasing sequence, and after a flush nothing written before it.
TEST(fifo_interleaving_stress) {
    pcm_fifo_t f;
    CHECK_EQ_INT(pcm_fifo_init(&f, 128, 100, 16), CORE_OK);
    uint32_t seed = 12345;
    int16_t in[2 * 64], out[2 * 64];
    int16_t next = 1, last_seen = 0, flush_floor = 0;
    uint32_t bad = 0;
    for (int step = 0; step < 20000; step++) {
        seed = seed * 1664525u + 1013904223u;
        uint32_t op = seed >> 28, n = 1u + ((seed >> 8) % 60u);
        if (op < 7) {
            fill_seq(in, n, next);
            uint32_t w = pcm_fifo_write_s16(&f, in, n);
            next = (int16_t)(next + (int16_t)w);
            if (next > 30000) {  // keep values in range: restart the sequence after a flush
                pcm_fifo_flush(&f);
                next = 1;
                last_seen = 0;
                flush_floor = 0;
                pcm_fifo_read(&f, out, 1, true);  // consumer applies the flush
                pcm_fifo_read(&f, out, 64, true);
            }
        } else if (op < 15) {
            uint32_t got = pcm_fifo_read(&f, out, n, (seed & 1u) != 0);
            for (uint32_t i = 0; i < got; i++) {
                int16_t v = out[2 * i];
                if (v <= last_seen || v < flush_floor || out[2 * i + 1] != -v) bad++;
                last_seen = v;
            }
            for (uint32_t i = got; i < n; i++) {
                if (out[2 * i] || out[2 * i + 1]) bad++;
            }
        } else {
            pcm_fifo_flush(&f);
            flush_floor = next;
        }
        if (pcm_fifo_level(&f) > f.limit) bad++;
    }
    CHECK_EQ_INT(bad, 0);
    CHECK(f.frames_out > 1000);
    pcm_fifo_free(&f);
}

// ========================================================== device memory ====

TEST(bt_addr_parse_format) {
    uint8_t a[6];
    CHECK(bt_addr_parse("AA:bb:0C:dd:ee:FF", a));
    CHECK_EQ_INT(a[0], 0xAA);
    CHECK_EQ_INT(a[2], 0x0C);
    CHECK_EQ_INT(a[5], 0xFF);
    char s[18];
    bt_addr_format(a, s);
    CHECK_STR(s, "aa:bb:0c:dd:ee:ff");
    CHECK(bt_addr_parse("00-11-22-33-44-55", a));
    CHECK_EQ_INT(a[5], 0x55);
    CHECK(!bt_addr_parse("aa:bb:cc:dd:ee", a));
    CHECK(!bt_addr_parse("aa:bb:cc:dd:ee:fg", a));
    CHECK(!bt_addr_parse("aa:bb:cc:dd:ee:ff0", a));
    CHECK(!bt_addr_parse("aabbccddeeff", a));
    CHECK(!bt_addr_parse("", a));
    CHECK(!bt_addr_parse(NULL, a));
}

static const uint8_t ADDR1[6] = {0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0x01};
static const uint8_t ADDR2[6] = {0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0x02};

TEST(bt_devices_parse_file) {
    const char *text =
        "# esp32-music-player bluetooth devices v1\r\n"
        "aa:bb:cc:dd:ee:01\txq=ok\tfails=0\tnoxq=0\tseen=7\tname=Sony WH-1000XM4\r\n"
        "garbage line without address\n"
        "\n"
        "zz:bb:cc:dd:ee:03\txq=ok\tname=bad address\n"
        "aa:bb:cc:dd:ee:02\txq=fail\tfails=2\tnoxq=1\tseen=9\tfuture=1\tname=Наушники\tс табом\n"
        "aa:bb:cc:dd:ee:04\txq=weird\tfails=999\tseen=abc\n";
    bt_devices_t d;
    bt_devices_init(&d);
    CHECK_EQ_INT(bt_devices_parse(&d, text, strlen(text)), 3);
    CHECK_EQ_INT(d.count, 3);
    bt_device_rec_t *r = bt_devices_find(&d, ADDR1);
    CHECK(r != NULL);
    if (r) {
        CHECK_EQ_INT(r->xq, BT_XQ_OK);
        CHECK_EQ_INT(r->seen, 7);
        CHECK_STR(r->name, "Sony WH-1000XM4");
    }
    r = bt_devices_find(&d, ADDR2);
    CHECK(r != NULL);
    if (r) {
        CHECK_EQ_INT(r->xq, BT_XQ_FAIL);
        CHECK_EQ_INT(r->xq_fails, 2);
        CHECK(r->no_xq);
        CHECK_STR(r->name, "Наушники с табом");  // the name is the rest of the line
    }
    uint8_t a4[6] = {0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0x04};
    r = bt_devices_find(&d, a4);
    CHECK(r != NULL);
    if (r) {
        CHECK_EQ_INT(r->xq, BT_XQ_UNKNOWN);
        CHECK_EQ_INT(r->xq_fails, 255);
        CHECK_EQ_INT(r->seen, 0);
    }
    CHECK_EQ_INT(d.clock, 9);
    CHECK(!d.dirty);
}

TEST(bt_devices_roundtrip_and_names) {
    bt_devices_t d, e;
    bt_devices_init(&d);
    bt_device_rec_t *r = bt_devices_get(&d, ADDR1);
    bt_devices_set_name(&d, r, "Head\tphones\nX");
    CHECK_STR(r->name, "Head phones X");
    bt_devices_touch(&d, r);
    r = bt_devices_get(&d, ADDR2);
    // 70 Cyrillic letters (2 bytes each) do not fit: cut on a character boundary.
    char longname[200] = "";
    for (int i = 0; i < 70; i++) strcat(longname, "Ж");
    bt_devices_set_name(&d, r, longname);
    size_t len = strlen(r->name);
    CHECK(len <= BT_NAME_MAX - 1);
    CHECK_EQ_INT(len % 2, 0);
    r->xq = BT_XQ_OK;
    r->no_xq = true;
    bt_devices_touch(&d, r);
    CHECK(d.dirty);

    char buf[2048];
    int n = bt_devices_format(&d, buf, sizeof buf);
    CHECK(n > 0);
    bt_devices_init(&e);
    CHECK_EQ_INT(bt_devices_parse(&e, buf, (size_t)n), 2);
    CHECK_EQ_INT(e.count, 2);
    CHECK(memcmp(&d.rec[0], &e.rec[0], sizeof d.rec[0]) == 0);
    CHECK(memcmp(&d.rec[1], &e.rec[1], sizeof d.rec[1]) == 0);
    CHECK_EQ_INT(bt_devices_format(&d, buf, 10), CORE_EINVAL);  // too small: error, no overflow
}

TEST(bt_devices_eviction_and_remove) {
    bt_devices_t d;
    bt_devices_init(&d);
    for (int i = 0; i < BT_DEVICES_MAX; i++) {
        uint8_t a[6] = {1, 2, 3, 4, 5, (uint8_t)i};
        bt_device_rec_t *r = bt_devices_get(&d, a);
        bt_devices_touch(&d, r);
    }
    CHECK_EQ_INT(d.count, BT_DEVICES_MAX);
    uint8_t a3[6] = {1, 2, 3, 4, 5, 3};
    bt_devices_touch(&d, bt_devices_find(&d, a3));  // a3 is recent, a0 is now the oldest
    uint8_t anew[6] = {9, 9, 9, 9, 9, 9};
    CHECK(bt_devices_get(&d, anew) != NULL);
    CHECK_EQ_INT(d.count, BT_DEVICES_MAX);
    uint8_t a0[6] = {1, 2, 3, 4, 5, 0};
    CHECK(bt_devices_find(&d, a0) == NULL);
    CHECK(bt_devices_find(&d, a3) != NULL);
    bt_devices_remove(&d, a3);
    CHECK(bt_devices_find(&d, a3) == NULL);
    CHECK_EQ_INT(d.count, BT_DEVICES_MAX - 1);
    bt_devices_remove(&d, a3);  // absent: no-op
    CHECK_EQ_INT(d.count, BT_DEVICES_MAX - 1);
}

TEST(bt_devices_xq_policy) {
    bt_devices_t d;
    bt_devices_init(&d);
    bt_device_rec_t *r = bt_devices_get(&d, ADDR1);
    CHECK(bt_devices_xq_allowed(r, "Sony WH-1000XM4"));
    bt_devices_xq_result(&d, r, false);
    CHECK_EQ_INT(r->xq, BT_XQ_UNKNOWN);
    CHECK(bt_devices_xq_allowed(r, NULL));
    bt_devices_xq_result(&d, r, false);
    CHECK_EQ_INT(r->xq, BT_XQ_FAIL);
    CHECK(!bt_devices_xq_allowed(r, NULL));
    bt_devices_xq_result(&d, r, true);
    CHECK_EQ_INT(r->xq, BT_XQ_OK);
    CHECK_EQ_INT(r->xq_fails, 0);
    r->no_xq = true;
    CHECK(!bt_devices_xq_allowed(r, NULL));
    CHECK(bt_devices_xq_allowed(NULL, "JBL Tune 510BT"));
    CHECK(!bt_devices_xq_allowed(NULL, "Soundcore 2"));
    CHECK(!bt_devices_xq_allowed(NULL, "SOUNDCORE 2"));
    CHECK(bt_devices_xq_allowed(NULL, "Soundcore 20i"));
    CHECK(!bt_devices_xq_allowed(NULL, "CMF Buds 2a"));
    CHECK(!bt_devices_xq_allowed(NULL, "Phonak Audeo"));
    CHECK(!bt_devices_xq_allowed(NULL, "Motorola S305"));
    CHECK(bt_name_xq_blacklisted("PMK-TWS"));
    CHECK(!bt_name_xq_blacklisted(""));
    CHECK(!bt_name_xq_blacklisted(NULL));
}

TEST(bt_devices_file_io) {
    bt_devices_t d, e;
    bt_devices_init(&d);
    bt_device_rec_t *r = bt_devices_get(&d, ADDR1);
    bt_devices_set_name(&d, r, "Test Buds");
    bt_devices_touch(&d, r);
    CHECK_EQ_INT(bt_devices_save(&d, TEST_TMP_DIR), CORE_OK);
    CHECK(!d.dirty);
    CHECK_EQ_INT(bt_devices_save(&d, TEST_TMP_DIR), CORE_OK);  // clean: nothing written
    bt_devices_init(&e);
    CHECK_EQ_INT(bt_devices_load(&e, TEST_TMP_DIR), 1);
    CHECK(bt_devices_find(&e, ADDR1) != NULL);
    // Overwrite an existing file.
    bt_devices_get(&d, ADDR2);
    CHECK_EQ_INT(bt_devices_save(&d, TEST_TMP_DIR), CORE_OK);
    bt_devices_init(&e);
    CHECK_EQ_INT(bt_devices_load(&e, TEST_TMP_DIR), 2);
    // Missing directory / file: empty store, no error.
    bt_devices_init(&e);
    CHECK_EQ_INT(bt_devices_load(&e, TEST_TMP_DIR "/does_not_exist"), 0);
    CHECK_EQ_INT(e.count, 0);
    CHECK(bt_devices_save(&d, "") < 0);
    d.dirty = true;
    CHECK(bt_devices_save(&d, TEST_TMP_DIR "/does_not_exist") < 0);
}

// Random input must never crash the parser or produce unterminated names.
TEST(bt_devices_parse_fuzz) {
    static const char alphabet[] = "aAbBcCfF0123456789:-\t\n\r =xqokfailsnoxqseenname#Ж";
    uint32_t seed = 777;
    char buf[400];
    uint32_t bad = 0;
    for (int iter = 0; iter < 3000; iter++) {
        seed = seed * 1103515245u + 12345u;
        size_t len = (seed >> 16) % sizeof buf;
        for (size_t i = 0; i < len; i++) {
            seed = seed * 1103515245u + 12345u;
            uint32_t r = seed >> 16;
            buf[i] = (r & 7) == 0 ? (char)(r >> 3) : alphabet[(r >> 3) % (sizeof alphabet - 1)];
        }
        // Plant valid-looking addresses now and then.
        if (len > 40 && (iter % 3) == 0) memcpy(buf + 5, "\naa:bb:cc:dd:ee:ff\tname=", 24);
        bt_devices_t d;
        bt_devices_init(&d);
        int n = bt_devices_parse(&d, buf, len);
        if (n < 0 || d.count > BT_DEVICES_MAX) bad++;
        for (uint32_t i = 0; i < d.count; i++) {
            if (memchr(d.rec[i].name, '\0', sizeof d.rec[i].name) == NULL) bad++;
            if (d.rec[i].xq > BT_XQ_FAIL) bad++;
        }
    }
    CHECK_EQ_INT(bad, 0);
}

TEST_MAIN(RUN(pcm5102_plans) RUN(cs43131_plans_i2s0_route) RUN(cs43131_plans_apll_route) RUN(mclk_family_change)
              RUN(negotiate_rates) RUN(negotiate_format_fields) RUN(describe_strings) RUN(cs_volume_codes)
                  RUN(sbc_frame_and_bitrate) RUN(sbc_cie_decode) RUN(sbc_bluedroid_bitpool_search) RUN(sbc_xq_caps)
                      RUN(fifo_init_and_limits) RUN(fifo_wraparound) RUN(fifo_prebuffer_and_underrun)
                          RUN(fifo_flush) RUN(fifo_q31_conversion) RUN(fifo_interleaving_stress)
                              RUN(bt_addr_parse_format) RUN(bt_devices_parse_file)
                                  RUN(bt_devices_roundtrip_and_names) RUN(bt_devices_eviction_and_remove)
                                      RUN(bt_devices_xq_policy) RUN(bt_devices_file_io) RUN(bt_devices_parse_fuzz))
