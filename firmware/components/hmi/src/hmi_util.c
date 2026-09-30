// SPDX-License-Identifier: Apache-2.0
#include "hmi_util.h"

#include <math.h>

uint32_t backlight_duty_from_percent(uint8_t percent, uint32_t max_duty) {
    if (percent == 0 || max_duty == 0) return 0;
    if (percent >= 100) return max_duty;
    float x = (float)percent / 100.0f;
    float duty = powf(x, BACKLIGHT_GAMMA) * (float)max_duty;
    uint32_t d = (uint32_t)(duty + 0.5f);
    if (d < 1) d = 1;
    if (d > max_duty) d = max_duty;
    return d;
}

bool board_gpio_in_use(const board_config_t *b, int gpio) {
    if (!b || gpio < 0) return false;
    const int pins[] = {
        b->display.sclk, b->display.mosi, b->display.cs, b->display.dc, b->display.rst, b->display.backlight,
        b->sd.sclk, b->sd.mosi, b->sd.miso, b->sd.cs, b->sd.d0, b->sd.d1, b->sd.d2, b->sd.d3, b->sd.clk, b->sd.cmd,
        b->sd.power_en, b->sd.mux_sel,
        b->audio.bck, b->audio.ws, b->audio.dout, b->audio.mclk, b->audio.dac_mute, b->audio.dac_reset,
        b->audio.amp_enable,
        b->i2c.sda, b->i2c.scl,
        b->expander.int_gpio,
        b->encoder.a, b->encoder.b,
        b->battery.adc_gpio, b->battery.charge_status_gpio,
        b->headphone_detect, b->usb_detect, b->light_sensor_adc,
    };
    for (unsigned i = 0; i < sizeof pins / sizeof pins[0]; i++) {
        if (pins[i] == gpio) return true;
    }
    for (int i = 0; i < BTN_COUNT; i++) {
        if (b->buttons[i].gpio == gpio) return true;
    }
    return false;
}
