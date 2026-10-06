// SPDX-License-Identifier: Apache-2.0
// Board description: every pin and chip the firmware touches. One instance per board
// (src/board_lite.c, src/board_pro.c), selected by Kconfig (PLAYER_BOARD_*).
// Unused signals are -1 (also the *_exp_bit fields: set them explicitly, 0 is a valid bit).
// The wiring guide in hardware/lite/ is generated from the same table, so keep them in sync.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum { BOARD_DAC_PCM5102A = 0, BOARD_DAC_CS43131, BOARD_DAC_CS43198 } board_dac_t;
typedef enum { BOARD_SD_SPI = 0, BOARD_SD_SDMMC_4BIT } board_sd_mode_t;
typedef enum { BOARD_EXPANDER_NONE = 0, BOARD_EXPANDER_PCF8574, BOARD_EXPANDER_TCA9535 } board_expander_t;
typedef enum { BOARD_FUEL_NONE = 0, BOARD_FUEL_MAX17048, BOARD_FUEL_ADC } board_fuel_t;

// Logical buttons. Each can come from a GPIO or an expander bit.
typedef enum {
    BTN_BACK = 0,
    BTN_PLAY,
    BTN_PREV,
    BTN_NEXT,
    BTN_VOL_UP,
    BTN_VOL_DOWN,
    BTN_HOLD,        // switch, not a button: level = hold on
    BTN_SELECT,      // encoder push / wheel center
    BTN_UP, BTN_DOWN, BTN_LEFT, BTN_RIGHT,  // wheel tilt (Pro)
    BTN_COUNT
} board_button_t;

typedef struct {
    int8_t gpio;          // direct GPIO, -1 if on the expander or absent
    int8_t expander_bit;  // 0..15 on the expander, -1 if not
    bool active_low;
} board_button_pin_t;

typedef struct {
    const char *name;           // "lite-devkitc", "pro-rev-a"
    const char *fw_tag;         // "lite", "pro": build tag in the firmware version ("0.1.0+lite"); OTA and
                                // card updates refuse images whose tag differs (firmware/CMakeLists.txt)
    const char *description;

    struct {
        int8_t host;            // SPI host id (2 = SPI2/HSPI, 3 = SPI3/VSPI)
        int8_t sclk, mosi, cs, dc, rst, backlight;
        uint32_t clock_hz;      // 40 MHz by default
        uint16_t width, height; // native panel size (240x320 for ST7789 2.0")
        bool swap_xy, mirror_x, mirror_y;  // to get 320x240 landscape
        bool invert_colors;
        bool bgr;
        uint16_t x_gap, y_gap;
        bool backlight_active_high;
    } display;

    struct {
        board_sd_mode_t mode;
        int8_t spi_host;        // SPI mode
        int8_t sclk, mosi, miso, cs;
        int8_t d0, d1, d2, d3, clk, cmd;  // SDMMC mode (fixed pins on ESP32 slot 1)
        uint32_t freq_khz;
        int8_t power_en;        // card power switch GPIO, -1 if none (or on the expander, see below)
        int8_t mux_sel;         // USB card reader mux GPIO, -1 if none (or on the expander)
        int8_t power_exp_bit;   // card power switch on the I/O expander (Pro: bit 8), -1 if none
        int8_t mux_exp_bit;     // USB card reader mux on the I/O expander (Pro: bit 9), -1 if none
        bool power_on_level;    // level of power_en / power_exp_bit that powers the card
        bool mux_usb_level;     // level of mux_sel / mux_exp_bit that hands the card to the USB reader
    } sd;

    struct {
        board_dac_t dac;
        int8_t bck, ws, dout, mclk;  // mclk -1 for PCM5102A (internal PLL)
        int8_t dac_mute;        // PCM5102A XSMT (high = play), -1 if none
        int8_t dac_reset;       // CS43131 RESET GPIO, -1 if none (Pro: on the expander, see below)
        int8_t dac_reset_exp_bit;  // DAC RESET on the I/O expander (Pro: bit 10, low = reset), -1 if none
        int8_t amp_enable;      // headphone amp enable, -1 if always on
        bool has_hw_volume;     // DAC has its own volume control
        uint32_t max_sample_rate;
    } audio;

    struct {
        int8_t sda, scl;
        uint32_t freq_hz;
    } i2c;

    struct {
        board_expander_t type;
        uint8_t addr;           // 7-bit I2C address
        int8_t int_gpio;        // INT line (open drain, low after an input changed; needs a pull-up),
                                // -1 = polled only
    } expander;

    struct {
        int8_t a, b;            // quadrature inputs (PCNT)
        uint8_t steps_per_detent;  // 4 for EC11 (full cycle per click), 2 for ALPS RKJXT
        bool reverse;
    } encoder;

    board_button_pin_t buttons[BTN_COUNT];

    struct {
        board_fuel_t type;
        uint8_t addr;           // MAX17048 = 0x36
        int8_t adc_gpio;        // BOARD_FUEL_ADC: battery voltage divider input
        float adc_divider;      // Vbat = Vadc * divider
        int8_t charge_status_gpio;  // charger STAT pin, -1 if unknown
        bool charge_status_active_low;  // STAT level while charging (open-drain BQ25188/TP4056: low)
    } battery;

    int8_t headphone_detect;    // -1 if none
    bool headphone_detect_active_low;
    int8_t usb_detect;          // VBUS sense, -1 if none
    bool usb_detect_active_high;  // level of usb_detect while USB power is present (VBUS divider: high)
    int8_t light_sensor_adc;    // -1 if none (Pro uses I2C LTR-303)
    int8_t wake_gpio;           // RTC GPIO that wakes from deep sleep on low: a key, or the expander INT
    uint8_t flash_mb;           // 8 or 16
} board_config_t;

// The active board (defined in src/board_<name>.c).
const board_config_t *board_get(void);

#ifdef __cplusplus
}
#endif
