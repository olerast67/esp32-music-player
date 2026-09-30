// SPDX-License-Identifier: Apache-2.0
// Portable battery math, no ESP-IDF: MAX17048 register conversions, LiPo voltage-to-charge
// curve for the ADC fallback, display hysteresis and a rough "hours left" estimate.
// battery.c does the I/O; the host tests in test_host/ check the math.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// ---- MAX17048 (ModelGauge, single cell) ---------------------------------------
#define MAX17048_REG_VCELL 0x02    // 78.125 uV/LSB
#define MAX17048_REG_SOC 0x04      // 1/256 % per LSB
#define MAX17048_REG_MODE 0x06
#define MAX17048_REG_VERSION 0x08  // 0x001x
#define MAX17048_REG_HIBRT 0x0A
#define MAX17048_REG_CONFIG 0x0C
#define MAX17048_REG_CRATE 0x16    // signed, 0.208 %/h per LSB, > 0 while charging
#define MAX17048_REG_STATUS 0x1A

uint32_t max17048_vcell_mv(uint16_t raw);
float max17048_soc_percent(uint16_t raw);         // may exceed 100 slightly after a full charge
float max17048_crate_pct_per_hour(uint16_t raw);  // signed
bool max17048_version_valid(uint16_t raw);

// ---- LiPo curve (ADC fallback) --------------------------------------------------
// Open-circuit-ish voltage of a single LiPo cell at light load (~0.1 C) to charge, linear
// between table points. Only a rough guide: load, temperature and age move it by 5-10 %.
uint8_t lipo_percent_from_mv(int32_t mv);

// Display hysteresis for the voltage-based estimate: while discharging the shown value
// only goes down (a rise needs PCT_HYST_REVERSE points, e.g. load removed), while
// charging it only goes up. First call returns the measurement.
#define PCT_HYST_REVERSE 3
typedef struct {
    bool valid;
    bool charging;
    uint8_t shown;
} pct_hysteresis_t;
uint8_t pct_hysteresis_update(pct_hysteresis_t *h, uint8_t measured, bool charging);

// Integer percent from a fractional value with a dead band, so 56.49/56.51 does not
// flicker between 56 and 57. Result clamped to 0..100.
uint8_t pct_round_hysteresis(uint8_t shown, bool have_shown, float value, float band);

// Exponential moving average; returns sample when first is true.
float ema_update(float prev, float sample, float alpha, bool first);

// ---- hours left -----------------------------------------------------------------
// percent / discharge rate, rounded, 1..999; 0 = unknown (rate too small or charging).
uint16_t battery_hours_left(float percent, float discharge_pct_per_hour);

// Discharge rate from the percent trend, for gauges without a rate register (ADC).
// A sample is taken each time the shown percent drops; the first drop after a reset only
// sets the reference because the time spent at the first level is unknown.
typedef struct {
    bool have_ref;
    bool ref_exact;      // reference was taken at a percent transition
    uint8_t ref_percent;
    uint32_t ref_ms;
    float rate;          // %/h, 0 = unknown
} pct_rate_t;
void pct_rate_reset(pct_rate_t *r);
void pct_rate_update(pct_rate_t *r, uint8_t percent, bool charging, uint32_t now_ms);

#ifdef __cplusplus
}
#endif
