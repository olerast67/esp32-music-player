// SPDX-License-Identifier: Apache-2.0
// Shared I2C master bus (new driver/i2c_master.h API) and the button I/O expander.
//
// PCF8574: 8-bit quasi-bidirectional port without registers. Writing 1 to a pin enables
// its weak pull-up so it can be read as an input; writing 0 drives it low. Max 100 kHz.
// TCA9535: 16-bit port; registers 0/1 input, 2/3 output, 4/5 polarity, 6/7 configuration
// (1 = input). Reading the input port also clears its INT output. Max 400 kHz.
#include <string.h>

#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "hmi_priv.h"

static const char *TAG = "hmi.i2c";

#define PCF8574_MAX_HZ 100000
#define TCA9535_MAX_HZ 400000

#define TCA9535_REG_INPUT0 0x00
#define TCA9535_REG_OUTPUT0 0x02
#define TCA9535_REG_POLARITY0 0x04
#define TCA9535_REG_CONFIG0 0x06

static struct {
    bool inited;
    i2c_master_bus_handle_t bus;
    SemaphoreHandle_t lock;  // expander shadow registers + read-modify-write sequences
    board_expander_t exp_type;
    i2c_master_dev_handle_t exp_dev;
    bool exp_present;
    uint16_t out_mask;   // pins driven as outputs
    uint16_t out_level;  // their levels
} s_i2c;

i2c_master_bus_handle_t hmi_i2c_bus(void) { return s_i2c.bus; }

bool hmi_expander_present(void) { return s_i2c.exp_present; }

uint16_t hmi_expander_output_mask(void) { return s_i2c.out_mask; }

static uint8_t expander_width(void) { return s_i2c.exp_type == BOARD_EXPANDER_TCA9535 ? 16 : 8; }

// ---- raw register access (caller holds the lock) --------------------------------
static esp_err_t tca_write16(uint8_t reg, uint16_t value) {
    uint8_t buf[3] = {reg, (uint8_t)(value & 0xFF), (uint8_t)(value >> 8)};
    return i2c_master_transmit(s_i2c.exp_dev, buf, sizeof buf, HMI_I2C_TIMEOUT_MS);
}

static esp_err_t tca_read16(uint8_t reg, uint16_t *value) {
    uint8_t buf[2] = {0};
    esp_err_t err = i2c_master_transmit_receive(s_i2c.exp_dev, &reg, 1, buf, sizeof buf, HMI_I2C_TIMEOUT_MS);
    if (err == ESP_OK) *value = (uint16_t)(buf[0] | (buf[1] << 8));
    return err;
}

// PCF8574 latch: inputs must stay at 1 (weak pull-up), outputs carry their level.
static uint8_t pcf_latch(void) {
    uint8_t in_bits = (uint8_t)(~s_i2c.out_mask & 0xFF);
    uint8_t out_bits = (uint8_t)(s_i2c.out_mask & s_i2c.out_level & 0xFF);
    return (uint8_t)(in_bits | out_bits);
}

static esp_err_t pcf_write_latch(void) {
    uint8_t v = pcf_latch();
    return i2c_master_transmit(s_i2c.exp_dev, &v, 1, HMI_I2C_TIMEOUT_MS);
}

static esp_err_t expander_read_locked(uint16_t *levels) {
    if (s_i2c.exp_type == BOARD_EXPANDER_PCF8574) {
        uint8_t v = 0xFF;
        esp_err_t err = i2c_master_receive(s_i2c.exp_dev, &v, 1, HMI_I2C_TIMEOUT_MS);
        if (err == ESP_OK) *levels = (uint16_t)(0xFF00u | v);
        return err;
    }
    return tca_read16(TCA9535_REG_INPUT0, levels);
}

// ---- expander setup --------------------------------------------------------------
static esp_err_t expander_configure(void) {
    if (s_i2c.exp_type == BOARD_EXPANDER_PCF8574) {
        // All pins high: every pin becomes a readable input.
        ESP_RETURN_ON_ERROR(pcf_write_latch(), TAG, "PCF8574 write");
        uint16_t levels;
        return expander_read_locked(&levels);
    }
    // TCA9535: deterministic state after an ESP32 reset that did not power-cycle it.
    uint16_t cfg = 0;
    ESP_RETURN_ON_ERROR(tca_read16(TCA9535_REG_CONFIG0, &cfg), TAG, "TCA9535 read config");
    ESP_LOGD(TAG, "TCA9535 config was 0x%04X", cfg);
    ESP_RETURN_ON_ERROR(tca_write16(TCA9535_REG_POLARITY0, 0x0000), TAG, "TCA9535 polarity");
    ESP_RETURN_ON_ERROR(tca_write16(TCA9535_REG_OUTPUT0, s_i2c.out_level), TAG, "TCA9535 output");
    ESP_RETURN_ON_ERROR(tca_write16(TCA9535_REG_CONFIG0, (uint16_t)~s_i2c.out_mask), TAG, "TCA9535 config");
    uint16_t levels;
    return tca_read16(TCA9535_REG_INPUT0, &levels);  // clears a pending INT
}

static void expander_init(const board_config_t *board) {
    s_i2c.exp_type = board->expander.type;
    if (s_i2c.exp_type == BOARD_EXPANDER_NONE) return;
    if (s_i2c.exp_type != BOARD_EXPANDER_PCF8574 && s_i2c.exp_type != BOARD_EXPANDER_TCA9535) {
        ESP_LOGE(TAG, "unknown expander type %d", (int)s_i2c.exp_type);
        s_i2c.exp_type = BOARD_EXPANDER_NONE;
        return;
    }
    const char *name = s_i2c.exp_type == BOARD_EXPANDER_PCF8574 ? "PCF8574" : "TCA9535";
    uint8_t addr = board->expander.addr;

    esp_err_t err = i2c_master_probe(s_i2c.bus, addr, HMI_I2C_TIMEOUT_MS);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "%s not found at 0x%02X (%s): buttons on it are disabled", name, addr, esp_err_to_name(err));
        return;
    }

    uint32_t max_hz = s_i2c.exp_type == BOARD_EXPANDER_PCF8574 ? PCF8574_MAX_HZ : TCA9535_MAX_HZ;
    uint32_t hz = board->i2c.freq_hz ? board->i2c.freq_hz : 100000;
    if (hz > max_hz) hz = max_hz;
    i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = addr,
        .scl_speed_hz = hz,
    };
    err = i2c_master_bus_add_device(s_i2c.bus, &dev_cfg, &s_i2c.exp_dev);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "add %s: %s", name, esp_err_to_name(err));
        return;
    }

    s_i2c.out_mask = 0;
    s_i2c.out_level = 0xFFFF;
    xSemaphoreTake(s_i2c.lock, portMAX_DELAY);
    err = expander_configure();
    xSemaphoreGive(s_i2c.lock);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "%s at 0x%02X does not respond to setup (%s)", name, addr, esp_err_to_name(err));
        i2c_master_bus_rm_device(s_i2c.exp_dev);
        s_i2c.exp_dev = NULL;
        return;
    }
    s_i2c.exp_present = true;
    ESP_LOGI(TAG, "%s at 0x%02X, %u kHz", name, addr, (unsigned)(hz / 1000));
}

// ---- public -----------------------------------------------------------------------
esp_err_t hmi_init(const board_config_t *board) {
    if (s_i2c.inited) return ESP_OK;
    ESP_RETURN_ON_FALSE(board, ESP_ERR_INVALID_ARG, TAG, "no board");

    s_i2c.lock = xSemaphoreCreateMutex();
    ESP_RETURN_ON_FALSE(s_i2c.lock, ESP_ERR_NO_MEM, TAG, "no mem for lock");

    if (board->i2c.sda < 0 || board->i2c.scl < 0) {
        ESP_LOGI(TAG, "board has no I2C bus");
        s_i2c.inited = true;
        return ESP_OK;
    }

    i2c_master_bus_config_t cfg = {
        .i2c_port = -1,
        .sda_io_num = (gpio_num_t)board->i2c.sda,
        .scl_io_num = (gpio_num_t)board->i2c.scl,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .trans_queue_depth = 0,  // synchronous transfers; the driver serializes devices
        .flags.enable_internal_pullup = true,  // backup only: modules carry 4.7-10k pull-ups
    };
    esp_err_t err = i2c_new_master_bus(&cfg, &s_i2c.bus);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "I2C bus on SDA %d SCL %d: %s", board->i2c.sda, board->i2c.scl, esp_err_to_name(err));
        vSemaphoreDelete(s_i2c.lock);
        s_i2c.lock = NULL;
        return err;
    }
    expander_init(board);
    s_i2c.inited = true;
    return ESP_OK;
}

esp_err_t hmi_expander_read(uint16_t *levels) {
    if (!levels) return ESP_ERR_INVALID_ARG;
    if (!s_i2c.exp_present) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(s_i2c.lock, portMAX_DELAY);
    esp_err_t err = expander_read_locked(levels);
    xSemaphoreGive(s_i2c.lock);
    return err;
}

esp_err_t hmi_expander_set_output(uint8_t bit, bool level) {
    if (!s_i2c.exp_present) return ESP_ERR_INVALID_STATE;
    if (bit >= expander_width()) return ESP_ERR_INVALID_ARG;
    uint16_t m = (uint16_t)(1u << bit);

    xSemaphoreTake(s_i2c.lock, portMAX_DELAY);
    uint16_t old_mask = s_i2c.out_mask, old_level = s_i2c.out_level;
    s_i2c.out_mask |= m;
    s_i2c.out_level = level ? (uint16_t)(s_i2c.out_level | m) : (uint16_t)(s_i2c.out_level & ~m);
    esp_err_t err;
    if (s_i2c.exp_type == BOARD_EXPANDER_PCF8574) {
        err = pcf_write_latch();
    } else {
        // Output value first, then switch the pin to output: no glitch to the old level.
        err = tca_write16(TCA9535_REG_OUTPUT0, s_i2c.out_level);
        if (err == ESP_OK && !(old_mask & m)) err = tca_write16(TCA9535_REG_CONFIG0, (uint16_t)~s_i2c.out_mask);
    }
    if (err != ESP_OK) {
        s_i2c.out_mask = old_mask;
        s_i2c.out_level = old_level;
    }
    xSemaphoreGive(s_i2c.lock);
    if (err != ESP_OK) ESP_LOGW(TAG, "expander output %u: %s", bit, esp_err_to_name(err));
    return err;
}

void hmi_i2c_recover(void) {
    // No i2c_master_bus_reset() here: it is not serialized with transfers of other devices
    // (the DAC on Pro). The driver itself resets its FSM and clocks a stuck SDA free before
    // the next transfer after a timeout or a busy bus, under its bus lock.
    if (!s_i2c.bus || !s_i2c.exp_present) return;
    xSemaphoreTake(s_i2c.lock, portMAX_DELAY);
    // An expander that browned out has lost its latch/configuration: restore it.
    esp_err_t err = expander_configure();
    xSemaphoreGive(s_i2c.lock);
    if (err != ESP_OK) ESP_LOGD(TAG, "expander restore: %s", esp_err_to_name(err));
}
