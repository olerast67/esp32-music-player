// SPDX-License-Identifier: Apache-2.0
// CS43131 / CS43198 driver. NOT YET TESTED ON HARDWARE: written from the Cirrus Logic
// datasheets DS1155F2 (CS43131) and DS1156F2 (CS43198); every sequence below cites the
// section or example it follows. The Linux cs43130.c driver (GPL-2.0-only) was not used.
#include "cs4313x.h"

#include <string.h>

#include "core/base.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

static const char *TAG = "cs4313x";

// ---------------------------------------------------------------- registers ----
// 24-bit register addresses, DS1155F2 section 6 (identical in DS1156F2 section 6).
#define REG_DEVID_AB 0x010000u
#define REG_REVID 0x010004u
#define REG_SYS_CLK 0x010006u  // 7.1.6 System Clocking Control
#define REG_SP_SRATE 0x01000Bu  // 7.1.7 Serial Port Sample Rate
#define REG_SP_BITSIZE 0x01000Cu  // 7.1.8 Serial Port Sample Bit Size
#define REG_POPGUARD_A 0x010010u  // Example 5-5 step 1 (pop-free power-up setting, undocumented)
#define REG_PWDN 0x020000u  // 7.1.10 Power Down Control
#define REG_ASP_N_LSB 0x040010u  // 7.3.2..7.3.9 ASP N, M, LRCK high time and period
#define REG_ASP_N_MSB 0x040011u
#define REG_ASP_M_LSB 0x040012u
#define REG_ASP_M_MSB 0x040013u
#define REG_ASP_LCHI_LSB 0x040014u
#define REG_ASP_LCHI_MSB 0x040015u
#define REG_ASP_LCPR_LSB 0x040016u
#define REG_ASP_LCPR_MSB 0x040017u
#define REG_ASP_CLK_CFG 0x040018u  // 7.3.10 ASP Clock Configuration
#define REG_ASP_FRAME_CFG 0x040019u  // 7.3.11 ASP Frame Configuration
#define REG_ASP_CH1_LOC 0x050000u  // 7.3.22
#define REG_ASP_CH2_LOC 0x050001u
#define REG_ASP_CH1_SZ_EN 0x05000Au  // 7.3.23
#define REG_ASP_CH2_SZ_EN 0x05000Bu  // 7.3.24
#define REG_HP_OUT_CTL1 0x080000u  // 7.5.1 HP Output Control 1 (CS43198: Analog Output Control 1)
#define REG_POPGUARD_B 0x080032u  // Example 5-5 step 1 (pop-free power-up setting, undocumented)
#define REG_PCM_FILTER 0x090000u  // 7.5.2
#define REG_PCM_VOL_B 0x090001u  // 7.5.3
#define REG_PCM_VOL_A 0x090002u  // 7.5.4
#define REG_PCM_PATH1 0x090003u  // 7.5.5 PCM Path Signal Control 1
#define REG_PCM_PATH2 0x090004u  // 7.5.6 PCM Path Signal Control 2
#define REG_CLASS_H 0x0B0000u  // 7.5.10 Class H Control
#define REG_HP_DETECT 0x0D0000u  // 7.5.11
#define REG_HP_STATUS 0x0D0001u  // 7.5.12
#define REG_INT_STATUS1 0x0F0000u  // 7.6.1..7.6.5 (read to clear)
#define REG_INT_MASK1 0x0F0010u  // 7.6.6

// System Clocking Control fields (7.1.6).
#define SYS_CLK_MCLK_INT_22M 0x04u  // MCLK_INT = 22.5792 MHz (0 = 24.576 MHz)
#define SYS_CLK_SRC_DIRECT 0x00u    // MCLK_SRC_SEL: direct MCLK / crystal
#define SYS_CLK_SRC_RCO 0x02u       // MCLK_SRC_SEL: internal RC oscillator

// Power Down Control bits (7.1.10).
#define PWDN_XSP 0x80u
#define PWDN_ASP 0x40u
#define PWDN_DSDIF 0x20u
#define PWDN_HP 0x10u
#define PWDN_XTAL 0x08u
#define PWDN_PLL 0x04u
#define PWDN_CLKOUT 0x02u

// Interrupt Status 1 / Mask 1 bits (7.6.1, 7.6.6).
#define INT1_HP_PLUG 0x40u
#define INT1_HP_UNPLUG 0x20u
#define INT1_PDN_DONE 0x01u

// PCM Path Signal Control 1 (7.5.5).
#define PATH1_RAMP_DOWN 0x80u
#define PATH1_VOL_BEQA 0x40u
#define PATH1_SZC_MASK 0x30u
#define PATH1_SZC_ZERO_CROSS 0x10u
#define PATH1_SZC_SOFT_RAMP 0x20u
#define PATH1_AMUTE 0x08u
#define PATH1_AMUTE_BEQA 0x04u
#define PATH1_MUTE_A 0x02u
#define PATH1_MUTE_B 0x01u

// HP Detect (7.5.11) and HP Status (7.5.12).
#define HPDET_CTRL_ENABLED 0xC0u
#define HPDET_FALL_DBC_500MS 0x04u
#define HPSTAT_PLUG_DBC 0x40u
#define HPSTAT_UNPLUG_DBC 0x20u

#define CHIP_ID_CS43131 0x43131u
#define CHIP_ID_CS43198 0x43198u
#define I2C_ADDR_BASE 0x30u  // 0b01100 AD1 AD0 (section 4.13.1, Table 4-12)
#define I2C_TIMEOUT_MS 50
#define RESET_PULSE_MS 2      // RESET low >= 1 ms (Table 3-22)
#define POWER_UP_DELAY_MS 2   // tPUD = 1.5 ms before I2C (Table 3-22, Example 5-7 step 2)
#define MCLK_SWITCH_WAIT_US 200  // >= 150 us after changing MCLK_SRC_SEL (Example 5-16 steps 4, 9)
#define HP_POWER_UP_MS 12     // Example 5-5 step 4
#define PDN_DONE_TIMEOUT_MS 250
#define PROBE_RETRY_MS 3000     // after a failed probe (no audio board fitted), do not hammer I2C/RESET

struct cs4313x {
    cs4313x_config_t cfg;
    SemaphoreHandle_t lock;
    i2c_master_dev_handle_t dev;
    cs4313x_reset_fn_t reset_fn;
    void *reset_user;
    uint32_t chip_id;
    uint8_t addr;
    uint8_t rev;
    uint8_t vol_code;
    uint8_t path1;       // cached PCM Path Signal Control 1
    uint8_t mclk_22m;    // SYS_CLK_MCLK_INT_22M or 0
    bool present;
    bool running;
    bool reset_gpio_ready;
    bool hp_plugged;
    int64_t probe_failed_us;  // time of the last failed probe, 0 = none
    int probe_rc;
};

// ---------------------------------------------------------------- I2C access ----
// Write: chip address, 3 bytes MAP (register address, MSB first), control byte
// (SIZE = 00 8-bit, INCR bit 0), data (section 4.13.1, Fig. 4-32 and Table 4-13).
// Read: the same preamble without data, stop, then a read transfer (Fig. 4-34).

static int reg_write(cs4313x_t *d, uint32_t reg, uint8_t val) {
    uint8_t tx[5] = {(uint8_t)(reg >> 16), (uint8_t)(reg >> 8), (uint8_t)reg, 0x00, val};
    esp_err_t err = i2c_master_transmit(d->dev, tx, sizeof tx, I2C_TIMEOUT_MS);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "write 0x%06lx failed: %s", (unsigned long)reg, esp_err_to_name(err));
        return CORE_EIO;
    }
    return CORE_OK;
}

static int reg_read_n(cs4313x_t *d, uint32_t reg, uint8_t *out, size_t n) {
    uint8_t tx[4] = {(uint8_t)(reg >> 16), (uint8_t)(reg >> 8), (uint8_t)reg, n > 1 ? 0x01 : 0x00};
    esp_err_t err = i2c_master_transmit(d->dev, tx, sizeof tx, I2C_TIMEOUT_MS);
    if (err == ESP_OK) err = i2c_master_receive(d->dev, out, n, I2C_TIMEOUT_MS);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "read 0x%06lx failed: %s", (unsigned long)reg, esp_err_to_name(err));
        return CORE_EIO;
    }
    return CORE_OK;
}

static int reg_read(cs4313x_t *d, uint32_t reg, uint8_t *out) { return reg_read_n(d, reg, out, 1); }

static int reg_update(cs4313x_t *d, uint32_t reg, uint8_t clear, uint8_t set) {
    uint8_t v;
    int rc = reg_read(d, reg, &v);
    if (rc) return rc;
    uint8_t nv = (uint8_t)((v & (uint8_t)~clear) | set);
    return nv == v ? CORE_OK : reg_write(d, reg, nv);
}

typedef struct {
    uint32_t reg;
    uint8_t val;
} reg_val_t;

static int write_table(cs4313x_t *d, const reg_val_t *t, size_t n) {
    for (size_t i = 0; i < n; i++) {
        int rc = reg_write(d, t[i].reg, t[i].val);
        if (rc) return rc;
    }
    return CORE_OK;
}

static void delay_ms(uint32_t ms) { vTaskDelay(pdMS_TO_TICKS(ms) + 1); }

static int clear_interrupts(cs4313x_t *d) {
    uint8_t st[5];
    return reg_read_n(d, REG_INT_STATUS1, st, sizeof st);  // sticky, read-to-clear (4.12)
}

// ----------------------------------------------------------------- lifecycle ----

int cs4313x_create(const cs4313x_config_t *cfg, cs4313x_t **out) {
    if (!cfg || !out || !cfg->bus) return CORE_EINVAL;
    cs4313x_t *d = (cs4313x_t *)core_calloc(1, sizeof(*d));
    if (!d) return CORE_ENOMEM;
    d->cfg = *cfg;
    if (!d->cfg.scl_hz) d->cfg.scl_hz = 400000;
    d->lock = xSemaphoreCreateMutex();
    if (!d->lock) {
        core_free(d);
        return CORE_ENOMEM;
    }
    d->vol_code = 0x78;  // -60 dB, the reset default (7.5.3), until the player sets a volume
    d->mclk_22m = SYS_CLK_MCLK_INT_22M;
    *out = d;
    return CORE_OK;
}

void cs4313x_destroy(cs4313x_t *d) {
    if (!d) return;
    if (d->running) cs4313x_stop(d);
    if (d->dev) i2c_master_bus_rm_device(d->dev);
    if (d->lock) vSemaphoreDelete(d->lock);
    core_free(d);
}

void cs4313x_set_reset_hook(cs4313x_t *d, cs4313x_reset_fn_t fn, void *user) {
    if (!d) return;
    xSemaphoreTake(d->lock, portMAX_DELAY);
    d->reset_fn = fn;
    d->reset_user = user;
    xSemaphoreGive(d->lock);
}

bool cs4313x_present(const cs4313x_t *d) { return d && d->present; }
bool cs4313x_running(const cs4313x_t *d) { return d && d->running; }
uint32_t cs4313x_chip_id(const cs4313x_t *d) { return d ? d->chip_id : 0; }

// Hardware reset (4.1.8): RESET low for >= 1 ms, then wait tPUD before talking I2C. Returns
// false when the board gives no way to drive RESET.
static bool hw_reset(cs4313x_t *d) {
    if (d->cfg.reset_gpio >= 0) {
        if (!d->reset_gpio_ready) {
            gpio_config_t io = {
                .pin_bit_mask = 1ULL << d->cfg.reset_gpio,
                .mode = GPIO_MODE_OUTPUT,
                .pull_up_en = GPIO_PULLUP_DISABLE,
                .pull_down_en = GPIO_PULLDOWN_DISABLE,
                .intr_type = GPIO_INTR_DISABLE,
            };
            if (gpio_config(&io) != ESP_OK) return false;
            d->reset_gpio_ready = true;
        }
        gpio_set_level((gpio_num_t)d->cfg.reset_gpio, 0);
        delay_ms(RESET_PULSE_MS);
        gpio_set_level((gpio_num_t)d->cfg.reset_gpio, 1);
        delay_ms(POWER_UP_DELAY_MS);
        return true;
    }
    if (d->reset_fn) {
        d->reset_fn(true, d->reset_user);
        delay_ms(RESET_PULSE_MS);
        d->reset_fn(false, d->reset_user);
        delay_ms(POWER_UP_DELAY_MS);
        return true;
    }
    return false;
}

// Bring a chip of unknown state (no RESET control, e.g. after an ESP32 reboot) to the idle
// state: output down (Example 5-3), MCLK_INT on RCO.
static int power_down_locked(cs4313x_t *d);

static int static_config(cs4313x_t *d) {
    bool is_43131 = d->chip_id == CHIP_ID_CS43131;
    int rc = clear_interrupts(d);
    if (rc) return rc;
    uint8_t hp;
    rc = reg_read(d, REG_HP_STATUS, &hp);  // Example 5-17 step 3
    if (rc) return rc;

    d->path1 = PATH1_RAMP_DOWN | PATH1_VOL_BEQA | PATH1_SZC_SOFT_RAMP | PATH1_AMUTE | PATH1_AMUTE_BEQA |
               PATH1_MUTE_A | PATH1_MUTE_B;
    // These settings are only allowed with PDN_HP = 1 (section 4.1.9), which is the state
    // after reset and after power_down_locked().
    const reg_val_t cfg[] = {
        // MCLK_INT on RCO until MCLK from the ESP32 is running (Table 4-3).
        {REG_SYS_CLK, SYS_CLK_SRC_RCO | SYS_CLK_MCLK_INT_22M},
        // CS43131: HV_EN = 0 (VP_LDO 2.6 V) because HV_EN = 1 is only specified for loads of
        // 600 ohm and more (7.5.10), and OUT_FS = 1.41 Vrms, the highest full scale with
        // HV_EN = 0 (Table 3-5). ADPT_PWR = adapt to signal (Class H).
        // CS43198 (line output into the OPA1622 stage): datasheet defaults, 1.73 Vrms.
        {REG_CLASS_H, is_43131 ? 0x1C : 0x1E},
        {REG_HP_OUT_CTL1, is_43131 ? 0x20 : 0x30},
        // Fast roll-off, low latency, high-pass on, no de-emphasis (Example 5-7 step 20).
        {REG_PCM_FILTER, 0x02},
        {REG_PCM_VOL_A, d->vol_code},
        {REG_PCM_VOL_B, d->vol_code},
        // B follows A, soft ramp, auto-mute on digital silence, start muted.
        {REG_PCM_PATH1, d->path1},
        {REG_PCM_PATH2, 0x00},
        // Headphone detect with 500 ms unplug debounce (Example 5-17 steps 4-5).
        {REG_HP_DETECT, HPDET_FALL_DBC_500MS},
        {REG_HP_DETECT, HPDET_CTRL_ENABLED | HPDET_FALL_DBC_500MS},
        // INT pin: headphone plug/unplug and PDN_DONE unmasked (7.6.6, Example 5-3 step 1).
        {REG_INT_MASK1, (uint8_t)(0xFFu & ~(INT1_HP_PLUG | INT1_HP_UNPLUG | INT1_PDN_DONE))},
    };
    rc = write_table(d, cfg, sizeof cfg / sizeof cfg[0]);
    if (rc) return rc;
    d->mclk_22m = SYS_CLK_MCLK_INT_22M;
    return clear_interrupts(d);
}

int cs4313x_probe(cs4313x_t *d) {
    if (!d) return CORE_EINVAL;
    xSemaphoreTake(d->lock, portMAX_DELAY);
    if (d->present) {
        xSemaphoreGive(d->lock);
        return CORE_OK;
    }
    if (d->probe_failed_us && esp_timer_get_time() - d->probe_failed_us < (int64_t)PROBE_RETRY_MS * 1000) {
        int cached = d->probe_rc;
        xSemaphoreGive(d->lock);
        return cached;
    }
    bool was_reset = hw_reset(d);
    if (!was_reset) ESP_LOGW(TAG, "no RESET control: assuming power-on reset or a known state");

    int rc = CORE_ENOTFOUND;
    uint8_t addr = 0;
    for (uint8_t a = I2C_ADDR_BASE; a <= I2C_ADDR_BASE + 3; a++) {
        if (i2c_master_probe(d->cfg.bus, a, I2C_TIMEOUT_MS) == ESP_OK) {
            addr = a;
            break;
        }
    }
    if (!addr) {
        ESP_LOGE(TAG, "no CS4313x answers on I2C 0x30..0x33");
        goto out;
    }
    if (!d->dev || d->addr != addr) {
        if (d->dev) {
            i2c_master_bus_rm_device(d->dev);
            d->dev = NULL;
        }
        i2c_device_config_t dc = {
            .dev_addr_length = I2C_ADDR_BIT_LEN_7,
            .device_address = addr,
            .scl_speed_hz = d->cfg.scl_hz,
        };
        if (i2c_master_bus_add_device(d->cfg.bus, &dc, &d->dev) != ESP_OK) {
            rc = CORE_EIO;
            goto out;
        }
        d->addr = addr;
    }

    // Device ID: DEVIDA..DEVIDE are the five digits of the part number (7.1.1-7.1.3).
    uint8_t id[3];
    rc = reg_read_n(d, REG_DEVID_AB, id, sizeof id);
    if (rc) goto out;
    d->chip_id = (uint32_t)id[0] << 12 | (uint32_t)id[1] << 4 | (uint32_t)(id[2] >> 4);
    if (d->chip_id != CHIP_ID_CS43131 && d->chip_id != CHIP_ID_CS43198) {
        ESP_LOGE(TAG, "unexpected device id %05lx at 0x%02x", (unsigned long)d->chip_id, addr);
        d->chip_id = 0;
        rc = CORE_ENOTFOUND;
        goto out;
    }
    uint32_t expected = d->cfg.expected == BOARD_DAC_CS43198 ? CHIP_ID_CS43198 : CHIP_ID_CS43131;
    if (d->chip_id != expected) {
        ESP_LOGW(TAG, "board expects CS%05lx, found CS%05lx; using the chip found", (unsigned long)expected,
                 (unsigned long)d->chip_id);
    }
    rc = reg_read(d, REG_REVID, &d->rev);
    if (rc) goto out;

    if (!was_reset) {
        // The chip may still be playing from a previous boot: take the output down first.
        d->running = true;
        power_down_locked(d);
    }
    rc = static_config(d);
    if (rc) goto out;
    d->present = true;
    d->running = false;
    // AREVID (alpha, e.g. 0xA) and MTLREVID (metal) form the revision "A0", "B2" (7.1.4).
    ESP_LOGI(TAG, "CS%05lx rev %X%u at 0x%02x", (unsigned long)d->chip_id, (unsigned)(d->rev >> 4),
             (unsigned)(d->rev & 0x0F), addr);
out:
    if (rc) {
        d->probe_failed_us = esp_timer_get_time();
        d->probe_rc = rc;
    } else {
        d->probe_failed_us = 0;
    }
    xSemaphoreGive(d->lock);
    return rc;
}

// ---------------------------------------------------------------- playback ----

// PCM power-down, Example 5-3 (DS1155F2 section 5.6.1, DS1156F2 5.5.1), then MCLK_INT to
// RCO (Example 5-16 steps 2-4) so the ESP32 may change or stop MCLK.
static int power_down_locked(cs4313x_t *d) {
    if (!d->running) return CORE_OK;
    int rc = clear_interrupts(d);
    // Step 1: unmask PDN_DONE (it is already unmasked by static_config; keep the datasheet order).
    if (!rc) rc = reg_update(d, REG_INT_MASK1, INT1_PDN_DONE, 0);
    // Step 2: PDN_HP = 1. The output soft-ramps to mute (7.1.10).
    if (!rc) rc = reg_update(d, REG_PWDN, 0x01, PWDN_HP);
    // Step 3: wait for PDN_DONE_INT in Interrupt Status 1.
    bool done = false;
    for (uint32_t waited = 0; !rc && waited < PDN_DONE_TIMEOUT_MS; waited += 2) {
        uint8_t st;
        rc = reg_read(d, REG_INT_STATUS1, &st);
        if (!rc && (st & INT1_PDN_DONE)) {
            done = true;
            break;
        }
        delay_ms(2);
    }
    if (!rc && !done) ESP_LOGW(TAG, "PDN_DONE not seen within %d ms", PDN_DONE_TIMEOUT_MS);
    // Step 4: PDN_ASP = 1.
    if (!rc) rc = reg_update(d, REG_PWDN, 0x01, PWDN_ASP);
    // Example 5-16 step 3: MCLK source to RCO, MCLK_INT kept; step 4: wait 150 us.
    int rc2 = reg_write(d, REG_SYS_CLK, SYS_CLK_SRC_RCO | d->mclk_22m);
    esp_rom_delay_us(MCLK_SWITCH_WAIT_US);
    d->running = false;
    return rc ? rc : rc2;
}

int cs4313x_stop(cs4313x_t *d) {
    if (!d) return CORE_EINVAL;
    xSemaphoreTake(d->lock, portMAX_DELAY);
    int rc = d->present ? power_down_locked(d) : CORE_OK;
    xSemaphoreGive(d->lock);
    return rc;
}

int cs4313x_start(cs4313x_t *d, const wired_clock_plan_t *plan) {
    if (!d || !plan || !plan->dac_mclk_hz) return CORE_EINVAL;
    xSemaphoreTake(d->lock, portMAX_DELAY);
    int rc = CORE_OK;
    if (!d->present) {
        rc = CORE_EINVAL;
        goto out;
    }
    if (d->running) {
        rc = power_down_locked(d);
        if (rc) goto out;
    }
    d->mclk_22m = plan->cs_mclk_22m ? SYS_CLK_MCLK_INT_22M : 0;

    // The ASP is a slave, but LRCK/SCLK format and rate must be programmed as in master mode
    // (section 4.9.1). Frame: 64 SCLK per LRCK (ASP_LCPR = 63), 50/50 duty (ASP_LCHI = 31),
    // frame starts on the LRCK falling edge, data one SCLK after it: I2S (Example 5-7
    // steps 9-18). Channel 1 (left) is active while LRCK is low, channel 2 while it is high.
    const reg_val_t cfg[] = {
        // Example 5-16 step 6: select MCLK_INT while still on RCO.
        {REG_SYS_CLK, SYS_CLK_SRC_RCO | d->mclk_22m},
        {REG_SP_SRATE, plan->cs_sprate},
        {REG_SP_BITSIZE, 0x04},  // XSP 24 bits (default, unused), ASP 32 bits
        {REG_ASP_N_LSB, (uint8_t)(plan->cs_asp_n & 0xFF)},
        {REG_ASP_N_MSB, (uint8_t)(plan->cs_asp_n >> 8)},
        {REG_ASP_M_LSB, (uint8_t)(plan->cs_asp_m & 0xFF)},
        {REG_ASP_M_MSB, (uint8_t)(plan->cs_asp_m >> 8)},
        {REG_ASP_LCHI_LSB, 31},
        {REG_ASP_LCHI_MSB, 0},
        {REG_ASP_LCPR_LSB, 63},
        {REG_ASP_LCPR_MSB, 0},
        {REG_ASP_CLK_CFG, 0x0C},    // slave; SCLK polarity as for I2S input (7.3.10 defaults)
        {REG_ASP_FRAME_CFG, 0x0A},  // ASP_STP = 0, ASP_5050 = 1, ASP_FSD = 1.0 SCLK (7.3.11)
        {REG_ASP_CH1_LOC, 0x00},
        {REG_ASP_CH2_LOC, 0x00},
        {REG_ASP_CH1_SZ_EN, 0x07},  // AP = LRCK low, enabled, 32 bits (7.3.23)
        {REG_ASP_CH2_SZ_EN, 0x0F},  // AP = LRCK high, enabled, 32 bits (7.3.24)
        // Example 5-16 step 8: MCLK source = direct MCLK pin.
        {REG_SYS_CLK, SYS_CLK_SRC_DIRECT | d->mclk_22m},
    };
    rc = write_table(d, cfg, sizeof cfg / sizeof cfg[0]);
    if (rc) goto out;
    esp_rom_delay_us(MCLK_SWITCH_WAIT_US);  // Example 5-16 step 9

    // Example 5-5 (PCM power-up with Popguard): pop-free settings, ASP up, HP up, 12 ms,
    // restore the settings. Example 5-16 steps 10-11 end with the same sequence.
    rc = reg_write(d, REG_POPGUARD_A, 0x99);
    if (!rc) rc = reg_write(d, REG_POPGUARD_B, 0x20);
    if (!rc) rc = reg_update(d, REG_PWDN, PWDN_ASP | 0x01, 0);
    if (!rc) rc = reg_update(d, REG_PWDN, PWDN_HP | 0x01, 0);
    if (!rc) {
        d->running = true;
        delay_ms(HP_POWER_UP_MS);
    }
    int rc2 = reg_write(d, REG_POPGUARD_B, 0x00);
    int rc3 = reg_write(d, REG_POPGUARD_A, 0x00);
    if (!rc) rc = rc2 ? rc2 : rc3;
    if (!rc) clear_interrupts(d);  // ASP status bits may be set while the port locked on
out:
    if (rc == CORE_EIO) {
        // The chip stopped answering (possibly hung after an MCLK glitch): forget it so the
        // next cs4313x_probe() resets and reconfigures it.
        d->present = false;
        d->running = false;
    }
    xSemaphoreGive(d->lock);
    if (rc) ESP_LOGE(TAG, "start failed: %s", core_err_name(rc));
    return rc;
}

int cs4313x_set_volume(cs4313x_t *d, uint8_t code) {
    if (!d) return CORE_EINVAL;
    xSemaphoreTake(d->lock, portMAX_DELAY);
    d->vol_code = code;
    int rc = CORE_OK;
    if (d->present) {
        // PCM_VOL_BEQA = 1, so A controls both channels; B is written too for clarity.
        rc = reg_write(d, REG_PCM_VOL_A, code);
        if (!rc) rc = reg_write(d, REG_PCM_VOL_B, code);
    }
    xSemaphoreGive(d->lock);
    return rc;
}

int cs4313x_mute(cs4313x_t *d, bool mute) {
    if (!d) return CORE_EINVAL;
    xSemaphoreTake(d->lock, portMAX_DELAY);
    int rc = CORE_OK;
    if (d->present) {
        uint8_t v = d->path1 & (uint8_t)~(PATH1_SZC_MASK | PATH1_MUTE_A | PATH1_MUTE_B);
        // Mute at the next zero crossing (quick and click-free); unmute with a soft ramp,
        // which also becomes the mode for the following volume changes (7.5.5).
        v |= mute ? (PATH1_SZC_ZERO_CROSS | PATH1_MUTE_A | PATH1_MUTE_B) : PATH1_SZC_SOFT_RAMP;
        rc = reg_write(d, REG_PCM_PATH1, v);
        if (!rc) d->path1 = v;
    }
    xSemaphoreGive(d->lock);
    return rc;
}

int cs4313x_hp_detect(cs4313x_t *d, bool *plugged) {
    if (!d || !plugged) return CORE_EINVAL;
    xSemaphoreTake(d->lock, portMAX_DELAY);
    int rc = CORE_EINVAL;
    if (d->present) {
        uint8_t st1, hp;
        rc = reg_read(d, REG_INT_STATUS1, &st1);  // releases INT after a plug event (4.12)
        if (!rc) rc = reg_read(d, REG_HP_STATUS, &hp);
        if (!rc) {
            if (hp & HPSTAT_PLUG_DBC) {
                d->hp_plugged = true;
            } else if (hp & HPSTAT_UNPLUG_DBC) {
                d->hp_plugged = false;
            }
            *plugged = d->hp_plugged;
        }
    }
    xSemaphoreGive(d->lock);
    return rc;
}
