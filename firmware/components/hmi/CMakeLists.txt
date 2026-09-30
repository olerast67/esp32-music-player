# SPDX-License-Identifier: Apache-2.0
# HMI hardware: I2C bus + button expander, ST7789 + LVGL port, wheel and buttons, battery,
# power management. The portable parts (input_logic, battery_logic, hmi_util) are also built
# and tested on the PC by test_host/ (standalone CMake project, see test_host/CMakeLists.txt).
idf_component_register(SRC_DIRS src
                       INCLUDE_DIRS include
                       PRIV_INCLUDE_DIRS src
                       REQUIRES core board ui lvgl esp_driver_i2c freertos
                       PRIV_REQUIRES esp_driver_gpio esp_driver_spi esp_driver_ledc esp_driver_pcnt
                                     esp_lcd esp_adc esp_timer esp_pm esp_hw_support)
target_compile_options(${COMPONENT_LIB} PRIVATE -O2 -Wno-unused-parameter -Wno-missing-field-initializers)
