# SPDX-License-Identifier: Apache-2.0
# Audio outputs: wired I2S DAC (PCM5102A, CS43131/CS43198) and Bluetooth A2DP source.
# The pure-C parts (wired_plan, sbc_info, pcm_fifo, bt_devices) are also built and tested on
# the PC by test_host/ (standalone CMake project, see test_host/CMakeLists.txt).
idf_component_register(SRC_DIRS src
                       INCLUDE_DIRS include
                       PRIV_INCLUDE_DIRS src
                       REQUIRES core board esp_driver_i2c
                       PRIV_REQUIRES esp_driver_i2s esp_driver_gpio bt esp_timer esp_hw_support)
target_compile_options(${COMPONENT_LIB} PRIVATE -O2 -Wno-unused-parameter -Wno-missing-field-initializers)
