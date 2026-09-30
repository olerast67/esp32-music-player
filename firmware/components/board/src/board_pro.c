// SPDX-License-Identifier: Apache-2.0
// Pro rev A (DRAFT): custom main board with ESP32-WROVER-E-N16R8 + swappable audio board
// (IEM: CS43131, Power: CS43198 + OPA1622). The schematic does not exist yet; this pin map
// follows docs/RESEARCH.md section 8.8 and will change with the PCB.
#include "sdkconfig.h"

#if CONFIG_PLAYER_BOARD_PRO

#include "board.h"

#define NO_BTN {-1, -1, true}
#define EXP_BTN(bit) {-1, (bit), true}

static const board_config_t s_board = {
    .name = "pro-rev-a",
    .fw_tag = "pro",
    .description = "Pro rev A (draft): WROVER-E N16R8 + CS43131 audio board",
    .display =
        {
            .host = 3,
            .sclk = 18,
            .mosi = 23,
            .cs = 5,
            .dc = 19,
            .rst = -1,
            .backlight = 21,
            .clock_hz = 40 * 1000 * 1000,
            .width = 240,
            .height = 320,
            .swap_xy = true,
            .mirror_x = true,
            .mirror_y = false,
            .invert_colors = true,
            .bgr = false,
            .backlight_active_high = true,
        },
    .sd =
        {
            .mode = BOARD_SD_SDMMC_4BIT,
            .spi_host = -1,
            .sclk = -1, .mosi = -1, .miso = -1, .cs = -1,
            // ESP32 SDMMC slot 1 uses fixed pins: CLK 14, CMD 15, D0 2, D1 4, D2 12, D3 13.
            .d0 = 2, .d1 = 4, .d2 = 12, .d3 = 13, .clk = 14, .cmd = 15,
            .freq_khz = 40000,
            .power_en = -1,       // on the expander
            .mux_sel = -1,        // on the expander
            .power_exp_bit = 8,   // TCA9535 P10: card power switch, high = on
            .mux_exp_bit = 9,     // TCA9535 P11: card to the USB reader when high
            .power_on_level = true,
            .mux_usb_level = true,
        },
    .audio =
        {
            .dac = BOARD_DAC_CS43131,
            .bck = 26,
            .ws = 25,
            .dout = 22,
            .mclk = 0,  // APLL MCLK out on GPIO0, through a 1.8 V level translator
            .dac_mute = -1,
            .dac_reset = -1,          // on the expander
            .dac_reset_exp_bit = 10,  // TCA9535 P12: CS43131 RESET, low = reset
            .amp_enable = -1,
            .has_hw_volume = true,
            .max_sample_rate = 192000,
        },
    .i2c = {.sda = 32, .scl = 33, .freq_hz = 400000},
    .expander = {.type = BOARD_EXPANDER_TCA9535, .addr = 0x20, .int_gpio = 36},
    .encoder = {.a = 34, .b = 35, .steps_per_detent = 2, .reverse = false},
    .buttons =
        {
            [BTN_BACK] = EXP_BTN(0),  // wheel tilt up
            [BTN_PLAY] = EXP_BTN(1),  // side button
            [BTN_PREV] = EXP_BTN(2),  // wheel tilt left
            [BTN_NEXT] = EXP_BTN(3),  // wheel tilt right
            [BTN_VOL_UP] = EXP_BTN(4),
            [BTN_VOL_DOWN] = EXP_BTN(5),
            [BTN_HOLD] = EXP_BTN(6),
            [BTN_SELECT] = EXP_BTN(7),  // wheel center
            [BTN_UP] = NO_BTN,
            [BTN_DOWN] = EXP_BTN(11),   // wheel tilt down = play/pause
            [BTN_LEFT] = NO_BTN,
            [BTN_RIGHT] = NO_BTN,
        },
    .battery =
        {
            .type = BOARD_FUEL_MAX17048,
            .addr = 0x36,
            .adc_gpio = -1,
            .adc_divider = 0,
            .charge_status_gpio = -1,
            .charge_status_active_low = true,
        },
    .headphone_detect = -1,  // CS43131 has its own HP detect (interrupt via expander)
    .headphone_detect_active_low = true,
    .usb_detect = 39,  // VBUS through a divider: high while USB power is present
    .usb_detect_active_high = true,
    .light_sensor_adc = -1,
    .wake_gpio = 36,
    .flash_mb = 16,
};

const board_config_t *board_get(void) { return &s_board; }

#endif  // CONFIG_PLAYER_BOARD_PRO
