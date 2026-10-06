// SPDX-License-Identifier: Apache-2.0
// Lite: Espressif ESP32-DevKitC-VE (ESP32-WROVER-E N8R8) + modules, no SMD soldering.
// Wiring guide: hardware/lite/README.md. Keep this table and the guide in sync.
//
//   ST7789 2.0" 240x320 IPS  SCL 18, SDA(MOSI) 23, CS 5, DC 27, RST -> EN, BLK 32
//   microSD (SPI module)     SCK 14, MOSI 13, MISO 19, CS 15
//   PCM5102A (GY-PCM5102)    BCK 26, LRCK 25, DIN 33, XSMT 4; SCK/FMT/FLT/DEMP -> GND
//   TPA6132 amp module       input from PCM5102A L/R, powered from 3V3
//   EC11 encoder module      CLK 34, DT 35 (module pull-ups), SW -> PCF8574 P7
//   I2C (SDA 21, SCL 22)     MAX17048 fuel gauge 0x36, PCF8574 button expander 0x20
//   PCF8574 P0..P7           BACK, PLAY, PREV, NEXT, VOL+, VOL-, HOLD, SELECT (to GND)
//   PCF8574 INT              GPIO39, external 10k pull-up to 3V3 (open drain, low on a
//                            change); also the deep-sleep wake (ext0, low)
//   BOOT button (GPIO0)      also works as BACK
//   Battery ADC (optional)   GPIO36 via 100k/100k divider when there is no MAX17048
//   GPIO12                   unused: MTDI strapping pin (flash voltage), a pull-up on it
//                            stops the WROVER-E from booting. Nothing may pull it high.
//   Headphone detect         none (GPIO39 is the expander INT)
#include "sdkconfig.h"

#if CONFIG_PLAYER_BOARD_LITE

#include "board.h"

#define NO_BTN {-1, -1, true}
#define EXP_BTN(bit) {-1, (bit), true}

static const board_config_t s_board = {
    .name = "lite-devkitc",
    .fw_tag = "lite",
    .description = "ESP32-DevKitC-VE + PCM5102A + TPA6132 + ST7789 2.0\"",
    .display =
        {
            .host = 3,
            .sclk = 18,
            .mosi = 23,
            .cs = 5,
            .dc = 27,
            .rst = -1,
            .backlight = 32,
            .clock_hz = 40 * 1000 * 1000,
            .width = 240,
            .height = 320,
            .swap_xy = true,
            .mirror_x = true,
            .mirror_y = false,
            .invert_colors = true,
            .bgr = false,
            .x_gap = 0,
            .y_gap = 0,
            .backlight_active_high = true,
        },
    .sd =
        {
            .mode = BOARD_SD_SPI,
            .spi_host = 2,
            .sclk = 14,
            .mosi = 13,
            .miso = 19,
            .cs = 15,
            .d0 = -1, .d1 = -1, .d2 = -1, .d3 = -1, .clk = -1, .cmd = -1,
            .freq_khz = 20000,
            .power_en = -1,
            .mux_sel = -1,
            .power_exp_bit = -1,
            .mux_exp_bit = -1,
            .power_on_level = true,
            .mux_usb_level = true,
        },
    .audio =
        {
            .dac = BOARD_DAC_PCM5102A,
            .bck = 26,
            .ws = 25,
            .dout = 33,
            .mclk = -1,
            .dac_mute = 4,
            .dac_reset = -1,
            .dac_reset_exp_bit = -1,
            .amp_enable = -1,
            .has_hw_volume = false,
            .max_sample_rate = 192000,
        },
    .i2c = {.sda = 21, .scl = 22, .freq_hz = 400000},
    .expander = {.type = BOARD_EXPANDER_PCF8574, .addr = 0x20, .int_gpio = 39},
    .encoder = {.a = 34, .b = 35, .steps_per_detent = 4, .reverse = false},
    .buttons =
        {
            [BTN_BACK] = EXP_BTN(0),
            [BTN_PLAY] = EXP_BTN(1),
            [BTN_PREV] = EXP_BTN(2),
            [BTN_NEXT] = EXP_BTN(3),
            [BTN_VOL_UP] = EXP_BTN(4),
            [BTN_VOL_DOWN] = EXP_BTN(5),
            [BTN_HOLD] = EXP_BTN(6),
            [BTN_SELECT] = EXP_BTN(7),  // encoder push
            [BTN_UP] = NO_BTN,
            [BTN_DOWN] = NO_BTN,
            [BTN_LEFT] = NO_BTN,
            [BTN_RIGHT] = NO_BTN,
        },
    .battery =
        {
            .type = BOARD_FUEL_MAX17048,
            .addr = 0x36,
            .adc_gpio = 36,
            .adc_divider = 2.0f,
            .charge_status_gpio = -1,
            .charge_status_active_low = true,
        },
    .headphone_detect = -1,  // GPIO39 is the expander INT
    .headphone_detect_active_low = true,
    .usb_detect = -1,
    .usb_detect_active_high = true,
    .light_sensor_adc = -1,
    .wake_gpio = 39,  // expander INT: any key wakes the player
    .flash_mb = 8,
};

const board_config_t *board_get(void) { return &s_board; }

#endif  // CONFIG_PLAYER_BOARD_LITE
