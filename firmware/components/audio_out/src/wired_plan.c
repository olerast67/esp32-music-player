// SPDX-License-Identifier: Apache-2.0
// Wired output planning (see wired_plan.h). Register codes cite the Cirrus Logic datasheets
// DS1155F2 (CS43131) and DS1156F2 (CS43198); both chips share this part of the register map.
#include "wired_plan.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

const uint32_t wired_rates[] = {32000, 44100, 48000, 88200, 96000, 176400, 192000};
const uint32_t wired_rate_count = (uint32_t)(sizeof(wired_rates) / sizeof(wired_rates[0]));

// The ESP32 I2S master needs MCLK / BCK >= 2 (the BCK divider cannot be 1).
#define I2S_MIN_BCLK_DIV 2u
#define BCK_PER_FRAME (2u * WIRED_SLOT_BITS)

const char *wired_dac_name(board_dac_t dac) {
    switch (dac) {
        case BOARD_DAC_PCM5102A: return "PCM5102A";
        case BOARD_DAC_CS43131: return "CS43131";
        case BOARD_DAC_CS43198: return "CS43198";
    }
    return "DAC";
}

bool wired_dac_takes_mclk(board_dac_t dac) { return dac == BOARD_DAC_CS43131 || dac == BOARD_DAC_CS43198; }

static bool is_known_rate(uint32_t rate) {
    for (uint32_t i = 0; i < wired_rate_count; i++) {
        if (wired_rates[i] == rate) return true;
    }
    return false;
}

// CS4313x: ASP_SPRATE codes (DS1155F2 section 7.1.7) and the SCLK fractional divider N/M
// from Table 4-6 (32-bit slots, 2 channels). The 44.1 kHz family runs from MCLK_INT =
// 22.5792 MHz, the 48 kHz family and 32 kHz from 24.576 MHz, so N/M is always 1/x.
typedef struct {
    uint32_t rate;
    uint8_t sprate;
    bool mclk_22m;
    uint16_t n, m;
} cs_rate_entry_t;

static const cs_rate_entry_t k_cs_rates[] = {
    {32000, 0x0, false, 1, 12}, {44100, 0x1, true, 1, 8},  {48000, 0x2, false, 1, 8},  {88200, 0x3, true, 1, 4},
    {96000, 0x4, false, 1, 4},  {176400, 0x5, true, 1, 2}, {192000, 0x6, false, 1, 2},
};

static const cs_rate_entry_t *cs_rate(uint32_t rate) {
    for (size_t i = 0; i < sizeof(k_cs_rates) / sizeof(k_cs_rates[0]); i++) {
        if (k_cs_rates[i].rate == rate) return &k_cs_rates[i];
    }
    return NULL;
}

int wired_clock_plan(board_dac_t dac, wired_mclk_route_t route, uint32_t rate, wired_clock_plan_t *out) {
    if (!out) return CORE_EINVAL;
    memset(out, 0, sizeof(*out));
    if (!is_known_rate(rate)) return CORE_EUNSUPPORTED;
    out->sample_rate = rate;

    if (!wired_dac_takes_mclk(dac)) {
        // PCM5102A with SCK tied low derives its system clock from BCK (64 fs here), so any
        // I2S MCLK works; 256 fs keeps the APLL between 16 and 98 MHz for 32..192 kHz.
        out->i2s_mclk_multiple = 256;
        out->i2s_mclk_hz = rate * 256u;
        out->i2s_bclk_div = 256u / BCK_PER_FRAME;
        out->dac_mclk_hz = 0;
        return CORE_OK;
    }

    const cs_rate_entry_t *e = cs_rate(rate);
    if (!e) return CORE_EUNSUPPORTED;
    uint32_t mclk = e->mclk_22m ? WIRED_MCLK_22M : WIRED_MCLK_24M;
    uint32_t i2s_mclk;
    if (route == WIRED_MCLK_ROUTE_APLL) {
        i2s_mclk = mclk / 2u;  // the pin carries APLL = 2 x I2S MCLK
    } else if (route == WIRED_MCLK_ROUTE_I2S0) {
        i2s_mclk = mclk;
    } else {
        return CORE_EINVAL;  // the CS4313x cannot run without MCLK
    }
    if (i2s_mclk % rate != 0) return CORE_EUNSUPPORTED;
    uint32_t multiple = i2s_mclk / rate;
    if (multiple % BCK_PER_FRAME != 0 || multiple / BCK_PER_FRAME < I2S_MIN_BCLK_DIV) return CORE_EUNSUPPORTED;

    out->i2s_mclk_multiple = multiple;
    out->i2s_mclk_hz = i2s_mclk;
    out->i2s_bclk_div = multiple / BCK_PER_FRAME;
    out->dac_mclk_hz = mclk;
    out->cs_mclk_22m = e->mclk_22m;
    out->cs_sprate = e->sprate;
    out->cs_asp_n = e->n;
    out->cs_asp_m = e->m;
    return CORE_OK;
}

bool wired_plan_mclk_changes(const wired_clock_plan_t *a, const wired_clock_plan_t *b) {
    if (!a || !b) return true;
    return a->dac_mclk_hz != b->dac_mclk_hz;
}

uint32_t wired_max_rate(board_dac_t dac, uint32_t board_max_rate, wired_mclk_route_t route) {
    uint32_t best = 0;
    for (uint32_t i = 0; i < wired_rate_count; i++) {
        uint32_t r = wired_rates[i];
        if (board_max_rate && r > board_max_rate) continue;
        wired_clock_plan_t p;
        if (wired_clock_plan(dac, route, r, &p) == CORE_OK && r > best) best = r;
    }
    return best;
}

bool wired_rate_supported(board_dac_t dac, uint32_t board_max_rate, wired_mclk_route_t route, uint32_t rate) {
    if (!is_known_rate(rate)) return false;
    if (board_max_rate && rate > board_max_rate) return false;
    wired_clock_plan_t p;
    return wired_clock_plan(dac, route, rate, &p) == CORE_OK;
}

int wired_negotiate(board_dac_t dac, uint32_t board_max_rate, wired_mclk_route_t route, const audio_format_t *src,
                    audio_format_t *out) {
    if (!src || !out) return CORE_EINVAL;
    if (src->sample_rate == 0 || src->channels == 0 || src->channels > AUDIO_MAX_CHANNELS) return CORE_EINVAL;
    if (src->dop) return CORE_EUNSUPPORTED;

    uint32_t rate = src->sample_rate;
    if (!wired_rate_supported(dac, board_max_rate, route, rate)) {
        // Same family first: the smallest usable rate at or above the source (integer or
        // simple upsampling), else the highest usable one below it (e.g. 352.8 -> 176.4).
        rate_family_t fam = audio_rate_family(src->sample_rate);
        uint32_t above = 0, below = 0, any_above = 0, any_max = 0;
        for (uint32_t i = 0; i < wired_rate_count; i++) {
            uint32_t r = wired_rates[i];
            if (!wired_rate_supported(dac, board_max_rate, route, r)) continue;
            if (r > any_max) any_max = r;
            if (r >= src->sample_rate && !any_above) any_above = r;
            if (fam != RATE_FAMILY_OTHER && audio_rate_family(r) != fam) continue;
            if (r >= src->sample_rate) {
                if (!above) above = r;
            } else {
                below = r;
            }
        }
        if (fam == RATE_FAMILY_OTHER) {
            rate = any_above ? any_above : any_max;
        } else {
            rate = above ? above : (below ? below : (any_above ? any_above : any_max));
        }
        if (!rate) return CORE_EUNSUPPORTED;
    }

    out->sample_rate = rate;
    out->channels = 2;
    uint8_t bits = src->bits;
    if (bits < 16) bits = 16;
    if (bits > 32) bits = 32;
    out->bits = bits;
    out->dop = false;
    return CORE_OK;
}

void wired_format_khz(uint32_t rate, char *out, size_t out_size) {
    if (!out || !out_size) return;
    uint32_t whole = rate / 1000u, frac = rate % 1000u;
    if (frac == 0) {
        snprintf(out, out_size, "%u", (unsigned)whole);
    } else if (frac % 100u == 0) {
        snprintf(out, out_size, "%u.%u", (unsigned)whole, (unsigned)(frac / 100u));
    } else if (frac % 10u == 0) {
        snprintf(out, out_size, "%u.%02u", (unsigned)whole, (unsigned)(frac / 10u));
    } else {
        snprintf(out, out_size, "%u.%03u", (unsigned)whole, (unsigned)frac);
    }
}

void wired_describe(const char *dac_name, const audio_format_t *fmt, char *out, size_t out_size) {
    if (!out || !out_size) return;
    const char *name = dac_name ? dac_name : "DAC";
    if (!fmt || !fmt->sample_rate) {
        snprintf(out, out_size, "%s", name);
        return;
    }
    char khz[16];
    wired_format_khz(fmt->sample_rate, khz, sizeof khz);
    snprintf(out, out_size, "%s %u/%s", name, (unsigned)fmt->bits, khz);
}

uint8_t cs4313x_volume_code(float db) {
    if (isnan(db)) return CS4313X_VOLUME_MUTE;
    if (db >= 0.0f) return 0;
    if (db <= -127.0f) return isinf(db) ? CS4313X_VOLUME_MUTE : 0xFE;
    float steps = -db * 2.0f + 0.5f;  // round to the nearest 0.5 dB step
    uint32_t code = (uint32_t)steps;
    return code > 0xFEu ? 0xFE : (uint8_t)code;
}

float cs4313x_volume_db(uint8_t code) {
    if (code == CS4313X_VOLUME_MUTE) return -INFINITY;
    return -0.5f * (float)code;
}

void wired_dop_silence(int32_t *frames, uint32_t n, uint32_t *phase) {
    uint32_t ph = phase ? (*phase & 1u) : 0u;
    for (uint32_t i = 0; frames && i < n; i++, ph ^= 1u) {
        uint32_t marker = ph ? WIRED_DOP_MARKER_B : WIRED_DOP_MARKER_A;
        int32_t word = (int32_t)(marker << 24 | WIRED_DSD_IDLE << 16 | WIRED_DSD_IDLE << 8);
        frames[2 * i] = word;
        frames[2 * i + 1] = word;
    }
    if (phase) *phase = ph;
}

uint32_t wired_dop_phase_after(int32_t word) {
    return ((uint32_t)word >> 24) == WIRED_DOP_MARKER_A ? 1u : 0u;
}
