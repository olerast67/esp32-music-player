// SPDX-License-Identifier: Apache-2.0
#include "battery_logic.h"

#include <stddef.h>

// ---------------------------------------------------------------------------
// MAX17048
// ---------------------------------------------------------------------------
uint32_t max17048_vcell_mv(uint16_t raw) {
    // 78.125 uV = 625 / 8000 mV; 65535 * 625 fits in 32 bits.
    return ((uint32_t)raw * 625u + 4000u) / 8000u;
}

float max17048_soc_percent(uint16_t raw) { return (float)raw / 256.0f; }

float max17048_crate_pct_per_hour(uint16_t raw) { return (float)(int16_t)raw * 0.208f; }

bool max17048_version_valid(uint16_t raw) { return (raw & 0xFFF0u) == 0x0010u; }

// ---------------------------------------------------------------------------
// LiPo curve
// ---------------------------------------------------------------------------
typedef struct {
    int16_t mv;
    uint8_t pct;
} lipo_point_t;

// Typical single-cell LiPo discharge at ~0.1 C, 25 C (common hobby/industry curve).
static const lipo_point_t k_lipo[] = {
    {3270, 0},  {3610, 5},  {3690, 10}, {3710, 15}, {3730, 20}, {3750, 25}, {3770, 30},
    {3790, 35}, {3800, 40}, {3820, 45}, {3840, 50}, {3850, 55}, {3870, 60}, {3910, 65},
    {3950, 70}, {3980, 75}, {4020, 80}, {4080, 85}, {4110, 90}, {4150, 95}, {4200, 100},
};

uint8_t lipo_percent_from_mv(int32_t mv) {
    const size_t n = sizeof k_lipo / sizeof k_lipo[0];
    if (mv <= k_lipo[0].mv) return 0;
    if (mv >= k_lipo[n - 1].mv) return 100;
    for (size_t i = 1; i < n; i++) {
        if (mv <= k_lipo[i].mv) {
            int32_t v0 = k_lipo[i - 1].mv, v1 = k_lipo[i].mv;
            int32_t p0 = k_lipo[i - 1].pct, p1 = k_lipo[i].pct;
            // rounded linear interpolation
            int32_t num = (mv - v0) * (p1 - p0);
            int32_t den = v1 - v0;
            return (uint8_t)(p0 + (num + den / 2) / den);
        }
    }
    return 100;
}

uint8_t pct_hysteresis_update(pct_hysteresis_t *h, uint8_t measured, bool charging) {
    if (measured > 100) measured = 100;
    if (!h->valid || h->charging != charging) {
        // First value, or the charger state flipped: the voltage jumps (IR drop reverses),
        // so the old direction rule does not apply. Restart from the measurement.
        h->valid = true;
        h->charging = charging;
        h->shown = measured;
        return h->shown;
    }
    if (charging) {
        if (measured > h->shown || measured + PCT_HYST_REVERSE <= h->shown) h->shown = measured;
    } else {
        if (measured < h->shown || measured >= h->shown + PCT_HYST_REVERSE) h->shown = measured;
    }
    return h->shown;
}

uint8_t pct_round_hysteresis(uint8_t shown, bool have_shown, float value, float band) {
    if (!(value >= 0.0f)) value = 0.0f;  // also catches NaN
    if (value > 100.0f) value = 100.0f;
    if (have_shown) {
        float d = value - (float)shown;
        if (d < 0.0f) d = -d;
        if (d < band) return shown;
    }
    return (uint8_t)(value + 0.5f);
}

float ema_update(float prev, float sample, float alpha, bool first) {
    if (first) return sample;
    return prev + alpha * (sample - prev);
}

// ---------------------------------------------------------------------------
// Hours left
// ---------------------------------------------------------------------------
uint16_t battery_hours_left(float percent, float discharge_pct_per_hour) {
    if (!(discharge_pct_per_hour > 0.1f) || !(percent > 0.0f)) return 0;
    float h = percent / discharge_pct_per_hour;
    if (h < 1.0f) return 1;
    if (h > 999.0f) return 999;
    return (uint16_t)(h + 0.5f);
}

void pct_rate_reset(pct_rate_t *r) {
    r->have_ref = false;
    r->ref_exact = false;
    r->ref_percent = 0;
    r->ref_ms = 0;
    r->rate = 0.0f;
}

void pct_rate_update(pct_rate_t *r, uint8_t percent, bool charging, uint32_t now_ms) {
    if (charging) {
        pct_rate_reset(r);
        return;
    }
    if (!r->have_ref || percent > r->ref_percent) {
        // Start (or restart after a rise, e.g. a fresh battery): reference not exact.
        r->have_ref = true;
        r->ref_exact = false;
        r->ref_percent = percent;
        r->ref_ms = now_ms;
        return;
    }
    if (percent == r->ref_percent) return;

    uint32_t dt_ms = now_ms - r->ref_ms;
    if (r->ref_exact && dt_ms > 0) {
        float hours = (float)dt_ms / 3600000.0f;
        float sample = (float)(r->ref_percent - percent) / hours;
        r->rate = ema_update(r->rate, sample, 0.3f, r->rate <= 0.0f);
    }
    r->ref_exact = true;
    r->ref_percent = percent;
    r->ref_ms = now_ms;
}
