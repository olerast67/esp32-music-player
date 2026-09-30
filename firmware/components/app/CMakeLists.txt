# SPDX-License-Identifier: Apache-2.0
# Startup, storage, readahead, output modes, the UI model and the audio/UI tasks.
idf_component_register(SRC_DIRS src
                       INCLUDE_DIRS include
                       REQUIRES core ui board audio_out hmi net
                       PRIV_REQUIRES esp_driver_sdspi esp_driver_sdmmc sdmmc fatfs vfs nvs_flash
                                     esp_timer esp_psram app_update efuse esp_system spi_flash lvgl)
target_compile_options(${COMPONENT_LIB} PRIVATE -O2 -Wno-unused-parameter -Wno-missing-field-initializers)
