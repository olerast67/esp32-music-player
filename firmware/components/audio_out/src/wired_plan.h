// SPDX-License-Identifier: Apache-2.0
// Wired output planning: which sample rates a DAC takes, how the ESP32 I2S clocks are set
// for each rate, and the CS4313x register codes that go with them. Pure C (no ESP-IDF), so
// the host tests in audio_out/test_host cover it.
#pragma once

#include "board.h"
#include "core/audio.h"

#ifdef __cplusplus
extern "C" {
#endif

// The I2S slot is always 32 bits: Q31 samples go to the DAC unchanged (16/24-bit sources are
// left-justified inside), and 24-bit data never needs an MCLK multiple of 3.
#define WIRED_SLOT_BITS 32u
#define WIRED_FRAME_BYTES 8u       // 2 channels x 32 bits
#define WIRED_MCLK_22M 22579200u   // CS4313x MCLK_INT for the 44.1 kHz family
#define WIRED_MCLK_24M 24576000u   // CS4313x MCLK_INT for the 48 kHz family (and 32 kHz)

// How MCLK reaches the DAC. On the classic ESP32 MCLK can only leave through CLK_OUT1..3
// (GPIO0/1/3), and the pin carries one of two clocks:
//  - WIRED_MCLK_ROUTE_I2S0: CLK_OUT1 = "I2S0 clock", i.e. the I2S MCLK after the fractional
//    divider (what the ESP-IDF 4.x legacy driver used). MCLK pin = sample_rate * multiple.
//  - WIRED_MCLK_ROUTE_APLL: CLK_OUT1 = raw APLL. This is what the ESP-IDF 6.1 I2S driver does
//    when the channel runs from APLL and a MCLK pin is given; the driver sets APLL to
//    2 x I2S MCLK, so the pin carries twice the I2S MCLK. The I2S MCLK therefore has to be
//    half of MCLK_INT, and BCK = I2S MCLK at 176.4/192 kHz is not possible (divider < 2).
typedef enum {
    WIRED_MCLK_ROUTE_NONE = 0,  // the DAC does not take MCLK (PCM5102A, BCK PLL)
    WIRED_MCLK_ROUTE_I2S0,
    WIRED_MCLK_ROUTE_APLL,
} wired_mclk_route_t;

typedef struct {
    uint32_t sample_rate;
    uint32_t i2s_mclk_multiple;  // i2s_std_clk_config_t.mclk_multiple
    uint32_t i2s_mclk_hz;        // sample_rate * i2s_mclk_multiple
    uint32_t i2s_bclk_div;       // I2S MCLK / BCK, >= 2 on the ESP32 in master mode
    uint32_t dac_mclk_hz;        // frequency on the DAC MCLK pin, 0 when the DAC takes none
    // CS4313x only (DS1155F2 / DS1156F2)
    bool cs_mclk_22m;            // MCLK_INT bit (0x10006 bit 2): 1 = 22.5792 MHz, 0 = 24.576 MHz
    uint8_t cs_sprate;           // ASP_SPRATE code, 0x1000B (section 7.1.7)
    uint16_t cs_asp_n;           // ASP_N, 0x40010/11 (Table 4-6, 32-bit slots, 2 channels)
    uint16_t cs_asp_m;           // ASP_M, 0x40012/13
} wired_clock_plan_t;

// Every rate the wired path can run (ascending). The board and the MCLK route may cap it.
extern const uint32_t wired_rates[];
extern const uint32_t wired_rate_count;

const char *wired_dac_name(board_dac_t dac);
bool wired_dac_takes_mclk(board_dac_t dac);
// Highest usable rate for this DAC, board limit and MCLK route.
uint32_t wired_max_rate(board_dac_t dac, uint32_t board_max_rate, wired_mclk_route_t route);
bool wired_rate_supported(board_dac_t dac, uint32_t board_max_rate, wired_mclk_route_t route, uint32_t rate);

// sink.negotiate(): keep the source rate when the DAC takes it, otherwise pick the closest
// rate of the same family (the player resamples). Always 2 channels; bits are passed through
// (clamped to 16..32) because every width travels in a 32-bit slot. DoP is refused
// (CORE_EUNSUPPORTED) until the CS4313x DoP path is written.
int wired_negotiate(board_dac_t dac, uint32_t board_max_rate, wired_mclk_route_t route, const audio_format_t *src,
                    audio_format_t *out);

// Clock settings for one rate. CORE_EUNSUPPORTED when the rate is not reachable.
int wired_clock_plan(board_dac_t dac, wired_mclk_route_t route, uint32_t rate, wired_clock_plan_t *out);

// True when going from plan a to plan b changes the DAC MCLK frequency (44.1 <-> 48 family).
bool wired_plan_mclk_changes(const wired_clock_plan_t *a, const wired_clock_plan_t *b);

// "PCM5102A 24/96", "CS43131 16/44.1". fmt may be NULL (DAC name only).
void wired_describe(const char *dac_name, const audio_format_t *fmt, char *out, size_t out_size);
// "44.1", "96", "22.05": kHz without trailing zeros.
void wired_format_khz(uint32_t rate, char *out, size_t out_size);

// CS4313x PCM volume (0x90001/0x90002, section 7.5.3): 0.5 dB steps, 0x00 = 0 dB,
// 0xFE = -127 dB, 0xFF = digital mute. Positive gains clamp to 0 dB, -inf gives mute.
#define CS4313X_VOLUME_MUTE 0xFFu
uint8_t cs4313x_volume_code(float db);
float cs4313x_volume_db(uint8_t code);

// DoP silence: the DSD idle pattern 0x69 in both payload bytes under the DoP marker, which
// alternates 0x05 / 0xFA from frame to frame. In the Q31 slots of the core's DoP frames
// (core/audio.h, dec_dsd.c): marker << 24 | 0x69 << 16 | 0x69 << 8, the same word in both
// channels. A DoP DAC stays in DSD mode on it; PCM zeros would switch it to PCM and back,
// which clicks.
#define WIRED_DOP_MARKER_A 0x05u
#define WIRED_DOP_MARKER_B 0xFAu
#define WIRED_DSD_IDLE 0x69u
// Stereo frames of DoP silence. *phase is the marker of the next frame (0: 0x05, 1: 0xFA)
// and is advanced past the n frames written.
void wired_dop_silence(int32_t *frames, uint32_t n, uint32_t *phase);
// Phase (as above) of the frame after a DoP frame whose left word is `word`.
uint32_t wired_dop_phase_after(int32_t word);

#ifdef __cplusplus
}
#endif
