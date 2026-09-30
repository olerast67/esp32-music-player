// SPDX-License-Identifier: Apache-2.0
// Battery status: MAX17048 fuel gauge over I2C, or a voltage divider on ADC1 as fallback.
//
// MAX17048 (ModelGauge): VCELL 78.125 uV/LSB, SOC 1/256 %, CRATE 0.208 %/h (signed, > 0 while
// charging). The "hours left" figure is SOC divided by the smoothed discharge rate: a rough
// guide without accuracy guarantee (docs/RESEARCH.md 7.3).
// ADC: multisampled, calibrated (line fitting on ESP32, curve fitting where available),
// smoothed, mapped through a LiPo curve with direction hysteresis. It moves with load and
// temperature by several percent; it only exists for boards without a gauge.
//
// The cache is refreshed every 5 s by the input task (battery_service); EV_BATTERY is posted
// when the percent changes by at least 1 point or the charging state flips.
#include <stdlib.h>
#include <string.h>

#include "battery_logic.h"
#include "core/events.h"
#include "driver/gpio.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "hmi_priv.h"
#include "hmi_util.h"

static const char *TAG = "hmi.battery";

#define BAT_REFRESH_MS 5000
#define BAT_FAILS_TO_ABSENT 3           // consecutive read failures before present = false
#define BAT_REPROBE_MS 30000            // retry a missing gauge this often
#define GAUGE_I2C_HZ 400000
#define GAUGE_SOC_BAND 0.6f             // percent dead band for the gauge SOC
#define GAUGE_RATE_ALPHA 0.2f           // CRATE smoothing per 5 s sample
#define GAUGE_CHARGE_RATE 0.5f          // %/h above which the gauge says "charging"
#define ADC_SAMPLES 16
#define ADC_EMA_ALPHA 0.3f
#define ADC_MIN_VALID_MV 2500           // outside: no cell or broken divider
#define ADC_MAX_VALID_MV 4600

typedef enum { BAT_SRC_NONE = 0, BAT_SRC_GAUGE, BAT_SRC_ADC } bat_src_t;

static struct {
    bool inited;
    const board_config_t *board;
    SemaphoreHandle_t lock;
    bat_src_t src;
    // MAX17048
    i2c_master_dev_handle_t gauge;
    uint8_t gauge_addr;
    uint32_t next_reprobe_ms;
    float rate;  // smoothed CRATE, %/h
    bool have_rate;
    // ADC
    adc_oneshot_unit_handle_t adc;
    adc_channel_t adc_chan;
    adc_cali_handle_t cali;
    float divider;
    float mv;
    bool have_mv;
    pct_hysteresis_t hyst;
    pct_rate_t adc_rate;
    // shown values
    bool have_pct;
    uint32_t fails;
    uint32_t last_refresh_ms;
    battery_status_t status;
    // last event
    bool posted;
    uint8_t posted_pct;
    bool posted_charging;
} s_bat;

static uint32_t now_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

static bool time_reached(uint32_t now, uint32_t t) { return (int32_t)(now - t) >= 0; }

// ---------------------------------------------------------------------------
// Charger and USB pins
// ---------------------------------------------------------------------------
static void input_pin_init(int gpio, bool pull_up) {
    if (gpio < 0) return;
    gpio_config_t io = {
        .pin_bit_mask = 1ULL << gpio,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = (pull_up && hmi_gpio_has_pulls(gpio)) ? GPIO_PULLUP_ENABLE : GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    esp_err_t err = gpio_config(&io);
    if (err != ESP_OK) ESP_LOGW(TAG, "GPIO%d: %s", gpio, esp_err_to_name(err));
}

// Charger STAT outputs (BQ25188, TP4056 CHRG, ...) are usually open-drain, low while charging;
// the board table says which level means "charging" (battery.charge_status_active_low).
static bool charge_pin_active(void) {
    int g = s_bat.board->battery.charge_status_gpio;
    if (g < 0) return false;
    int active = s_bat.board->battery.charge_status_active_low ? 0 : 1;
    return gpio_get_level((gpio_num_t)g) == active;
}

// VBUS sense level while USB power is present: board usb_detect_active_high.
static bool usb_pin_present(void) {
    int g = s_bat.board->usb_detect;
    if (g < 0) return false;
    int active = s_bat.board->usb_detect_active_high ? 1 : 0;
    return gpio_get_level((gpio_num_t)g) == active;
}

// ---------------------------------------------------------------------------
// MAX17048
// ---------------------------------------------------------------------------
static esp_err_t gauge_read(uint8_t reg, uint16_t *value) {
    uint8_t buf[2] = {0};
    esp_err_t err = i2c_master_transmit_receive(s_bat.gauge, &reg, 1, buf, sizeof buf, HMI_I2C_TIMEOUT_MS);
    if (err == ESP_OK) *value = (uint16_t)((buf[0] << 8) | buf[1]);  // registers are MSB first
    return err;
}

// quiet: periodic re-probe of a missing gauge, log at debug level only.
static bool gauge_init(bool quiet) {
    i2c_master_bus_handle_t bus = hmi_i2c_bus();
    if (!bus) {
        if (!quiet) ESP_LOGW(TAG, "no I2C bus for the MAX17048 (call hmi_init first)");
        return false;
    }
    esp_err_t err = i2c_master_probe(bus, s_bat.gauge_addr, HMI_I2C_TIMEOUT_MS);
    if (err != ESP_OK) {
        if (quiet) ESP_LOGD(TAG, "MAX17048 still missing (%s)", esp_err_to_name(err));
        else ESP_LOGW(TAG, "MAX17048 not found at 0x%02X (%s)", s_bat.gauge_addr, esp_err_to_name(err));
        return false;
    }
    if (!s_bat.gauge) {
        i2c_device_config_t cfg = {
            .dev_addr_length = I2C_ADDR_BIT_LEN_7,
            .device_address = s_bat.gauge_addr,
            .scl_speed_hz = GAUGE_I2C_HZ,
        };
        uint32_t bus_hz = s_bat.board->i2c.freq_hz;
        if (bus_hz && bus_hz < cfg.scl_speed_hz) cfg.scl_speed_hz = bus_hz;
        err = i2c_master_bus_add_device(bus, &cfg, &s_bat.gauge);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "add MAX17048: %s", esp_err_to_name(err));
            s_bat.gauge = NULL;
            return false;
        }
    }
    uint16_t version = 0;
    err = gauge_read(MAX17048_REG_VERSION, &version);
    if (err != ESP_OK || !max17048_version_valid(version)) {
        ESP_LOGW(TAG, "device at 0x%02X is not a MAX17048 (version 0x%04X, %s)", s_bat.gauge_addr, version,
                 esp_err_to_name(err));
        i2c_master_bus_rm_device(s_bat.gauge);
        s_bat.gauge = NULL;
        return false;
    }
    ESP_LOGI(TAG, "MAX17048 at 0x%02X, version 0x%04X", s_bat.gauge_addr, version);
    return true;
}

static bool gauge_refresh(battery_status_t *st) {
    uint16_t vcell = 0, soc = 0, crate = 0;
    esp_err_t err = gauge_read(MAX17048_REG_VCELL, &vcell);
    if (err == ESP_OK) err = gauge_read(MAX17048_REG_SOC, &soc);
    if (err == ESP_OK) err = gauge_read(MAX17048_REG_CRATE, &crate);
    if (err != ESP_OK) {
        if (s_bat.fails == 0) ESP_LOGW(TAG, "MAX17048 read: %s", esp_err_to_name(err));
        return false;
    }
    float soc_pct = max17048_soc_percent(soc);
    float rate = max17048_crate_pct_per_hour(crate);
    s_bat.rate = ema_update(s_bat.rate, rate, GAUGE_RATE_ALPHA, !s_bat.have_rate);
    s_bat.have_rate = true;

    st->volts = (float)max17048_vcell_mv(vcell) / 1000.0f;
    st->percent = pct_round_hysteresis(st->percent, s_bat.have_pct, soc_pct, GAUGE_SOC_BAND);
    s_bat.have_pct = true;
    if (s_bat.board->battery.charge_status_gpio >= 0) {
        st->charging = charge_pin_active();
    } else {
        st->charging = s_bat.rate > GAUGE_CHARGE_RATE;
    }
    st->usb_power = s_bat.board->usb_detect >= 0 ? usb_pin_present() : st->charging;
    st->hours_left_estimate = st->charging ? 0 : battery_hours_left(soc_pct, -s_bat.rate);
    return true;
}

// ---------------------------------------------------------------------------
// ADC fallback
// ---------------------------------------------------------------------------
static bool adc_init(int gpio) {
    adc_unit_t unit;
    adc_channel_t chan;
    esp_err_t err = adc_oneshot_io_to_channel(gpio, &unit, &chan);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "GPIO%d has no ADC channel", gpio);
        return false;
    }
    if (unit != ADC_UNIT_1) {
        ESP_LOGE(TAG, "GPIO%d is on ADC2, which is unusable while Wi-Fi runs; use GPIO32..39", gpio);
        return false;
    }
    adc_oneshot_unit_init_cfg_t ucfg = {.unit_id = ADC_UNIT_1, .ulp_mode = ADC_ULP_MODE_DISABLE};
    err = adc_oneshot_new_unit(&ucfg, &s_bat.adc);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "ADC1 unit: %s", esp_err_to_name(err));
        s_bat.adc = NULL;
        return false;
    }
    adc_oneshot_chan_cfg_t ccfg = {.atten = ADC_ATTEN_DB_12, .bitwidth = ADC_BITWIDTH_12};
    err = adc_oneshot_config_channel(s_bat.adc, chan, &ccfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "ADC channel: %s", esp_err_to_name(err));
        adc_oneshot_del_unit(s_bat.adc);
        s_bat.adc = NULL;
        return false;
    }
    s_bat.adc_chan = chan;

#if ADC_CALI_SCHEME_CURVE_FITTING_SUPPORTED
    adc_cali_curve_fitting_config_t cal = {
        .unit_id = ADC_UNIT_1, .chan = chan, .atten = ADC_ATTEN_DB_12, .bitwidth = ADC_BITWIDTH_12};
    err = adc_cali_create_scheme_curve_fitting(&cal, &s_bat.cali);
#elif ADC_CALI_SCHEME_LINE_FITTING_SUPPORTED
    adc_cali_line_fitting_config_t cal = {
        .unit_id = ADC_UNIT_1,
        .atten = ADC_ATTEN_DB_12,
        .bitwidth = ADC_BITWIDTH_12,
#if CONFIG_IDF_TARGET_ESP32
        .default_vref = 1100,  // used only when the chip has no eFuse Vref / two-point data
#endif
    };
    err = adc_cali_create_scheme_line_fitting(&cal, &s_bat.cali);
#else
    err = ESP_ERR_NOT_SUPPORTED;
#endif
    if (err != ESP_OK) {
        s_bat.cali = NULL;
        ESP_LOGW(TAG, "ADC calibration unavailable (%s): nominal conversion", esp_err_to_name(err));
    }
    float div = s_bat.board->battery.adc_divider;
    s_bat.divider = div > 0.0f ? div : 2.0f;
    ESP_LOGI(TAG, "battery voltage on GPIO%d (ADC1 ch %d), divider %.2f", gpio, (int)chan, (double)s_bat.divider);
    return true;
}

static int cmp_int(const void *a, const void *b) {
    int x = *(const int *)a, y = *(const int *)b;
    return (x > y) - (x < y);
}

static bool adc_read_mv(int32_t *vbat_mv) {
    int raw[ADC_SAMPLES];
    int n = 0;
    for (int i = 0; i < ADC_SAMPLES; i++) {
        if (adc_oneshot_read(s_bat.adc, s_bat.adc_chan, &raw[n]) == ESP_OK) n++;
    }
    if (n < ADC_SAMPLES / 2) return false;
    // Trimmed mean: drop the lowest and highest quarter (radio and SD current spikes).
    qsort(raw, (size_t)n, sizeof raw[0], cmp_int);
    int lo = n / 4, hi = n - n / 4;
    int32_t sum = 0;
    for (int i = lo; i < hi; i++) sum += raw[i];
    int avg = (int)(sum / (hi - lo));
    int mv = 0;
    if (!s_bat.cali || adc_cali_raw_to_voltage(s_bat.cali, avg, &mv) != ESP_OK) {
        mv = avg * 3100 / 4095;  // nominal full scale at 12 dB attenuation
    }
    *vbat_mv = (int32_t)((float)mv * s_bat.divider + 0.5f);
    return true;
}

static bool adc_refresh(battery_status_t *st, uint32_t now) {
    int32_t mv;
    if (!adc_read_mv(&mv)) {
        if (s_bat.fails == 0) ESP_LOGW(TAG, "ADC read failed");
        return false;
    }
    if (mv < ADC_MIN_VALID_MV || mv > ADC_MAX_VALID_MV) {
        if (s_bat.fails == 0) ESP_LOGW(TAG, "battery voltage %d mV out of range (no cell?)", (int)mv);
        return false;
    }
    s_bat.mv = ema_update(s_bat.mv, (float)mv, ADC_EMA_ALPHA, !s_bat.have_mv);
    s_bat.have_mv = true;

    st->charging = charge_pin_active();
    st->usb_power = usb_pin_present() || st->charging;
    st->volts = s_bat.mv / 1000.0f;
    uint8_t measured = lipo_percent_from_mv((int32_t)(s_bat.mv + 0.5f));
    st->percent = pct_hysteresis_update(&s_bat.hyst, measured, st->charging);
    s_bat.have_pct = true;
    pct_rate_update(&s_bat.adc_rate, st->percent, st->charging, now);
    st->hours_left_estimate = st->charging ? 0 : battery_hours_left(st->percent, s_bat.adc_rate.rate);
    return true;
}

// ---------------------------------------------------------------------------
// Service
// ---------------------------------------------------------------------------
// Caller holds the lock. Returns true when an event should be posted.
static bool refresh_locked(bool force_event, core_event_t *ev) {
    uint32_t now = now_ms();
    s_bat.last_refresh_ms = now;
    battery_status_t *st = &s_bat.status;

    if (s_bat.src == BAT_SRC_GAUGE && !s_bat.gauge) {
        // Gauge vanished earlier (loose wire): re-probe now and then.
        if (!time_reached(now, s_bat.next_reprobe_ms)) return false;
        s_bat.next_reprobe_ms = now + BAT_REPROBE_MS;
        if (!gauge_init(true)) return false;
    }

    bool ok = false;
    if (s_bat.src == BAT_SRC_GAUGE) ok = gauge_refresh(st);
    else if (s_bat.src == BAT_SRC_ADC) ok = adc_refresh(st, now);
    if (!ok) {
        if (s_bat.src != BAT_SRC_NONE && ++s_bat.fails >= BAT_FAILS_TO_ABSENT) {
            if (st->present) ESP_LOGW(TAG, "battery reading lost");
            st->present = false;
        }
        return false;
    }
    s_bat.fails = 0;
    st->present = true;

    bool changed = !s_bat.posted || st->charging != s_bat.posted_charging ||
                   abs((int)st->percent - (int)s_bat.posted_pct) >= 1;
    if (!changed && !force_event) return false;
    s_bat.posted = true;
    s_bat.posted_pct = st->percent;
    s_bat.posted_charging = st->charging;
    memset(ev, 0, sizeof *ev);
    ev->type = EV_BATTERY;
    ev->a = st->percent;
    ev->b = st->charging ? 1 : 0;
    ev->f = st->volts;
    return true;
}

void battery_service(bool force_event) {
    if (!s_bat.inited) return;
    core_event_t ev;
    xSemaphoreTake(s_bat.lock, portMAX_DELAY);
    bool post = refresh_locked(force_event, &ev);
    xSemaphoreGive(s_bat.lock);
    if (post) core_event_post(&ev);  // outside the lock: the sink may block on a queue
}

void battery_init(const board_config_t *board) {
    if (s_bat.inited || !board) return;
    s_bat.lock = xSemaphoreCreateMutex();
    if (!s_bat.lock) {
        ESP_LOGE(TAG, "no mem for lock");
        return;
    }
    s_bat.board = board;
    s_bat.gauge_addr = board->battery.addr ? board->battery.addr : 0x36;
    pct_rate_reset(&s_bat.adc_rate);
    // Pull-up only for an active-low open-drain STAT output; VBUS dividers drive their pin.
    input_pin_init(board->battery.charge_status_gpio, board->battery.charge_status_active_low);
    input_pin_init(board->usb_detect, false);

    switch (board->battery.type) {
    case BOARD_FUEL_MAX17048:
        if (gauge_init(false)) {
            s_bat.src = BAT_SRC_GAUGE;
        } else if (board->battery.adc_gpio >= 0 && adc_init(board->battery.adc_gpio)) {
            ESP_LOGW(TAG, "falling back to the ADC divider");
            s_bat.src = BAT_SRC_ADC;
        } else {
            // Keep trying: the gauge may be powered later or have a loose contact.
            s_bat.src = BAT_SRC_GAUGE;
            s_bat.next_reprobe_ms = now_ms() + BAT_REPROBE_MS;
        }
        break;
    case BOARD_FUEL_ADC:
        if (board->battery.adc_gpio >= 0 && adc_init(board->battery.adc_gpio)) s_bat.src = BAT_SRC_ADC;
        break;
    case BOARD_FUEL_NONE:
    default:
        break;
    }
    if (s_bat.src == BAT_SRC_NONE) ESP_LOGI(TAG, "no battery measurement on this board");

    s_bat.inited = true;
    battery_service(false);
}

void battery_get(battery_status_t *out) {
    if (!out) return;
    if (!s_bat.inited) {
        memset(out, 0, sizeof *out);
        return;
    }
    // Without the input task nobody refreshes the cache: do it here when stale.
    if (!input_task_running() && (uint32_t)(now_ms() - s_bat.last_refresh_ms) >= BAT_REFRESH_MS) {
        battery_service(false);
    }
    xSemaphoreTake(s_bat.lock, portMAX_DELAY);
    *out = s_bat.status;
    xSemaphoreGive(s_bat.lock);
}
