# SPDX-License-Identifier: Apache-2.0
# Startup, storage, readahead, output modes, the UI model and the audio/UI tasks.
# The portable parts (app_logic, ra_ring, cover_scale) are also built and tested on the PC
# by test_host/ (standalone CMake project, see test_host/CMakeLists.txt).

# License texts shown in Settings -> About -> Licenses: NOTICE plus the texts of every license
# under which code in the firmware image is used, and the TJpgDec notice bundled with LVGL.
# One generated text file, embedded as _binary_licenses_txt_start/_end.
set(_repo "${CMAKE_CURRENT_LIST_DIR}/../../..")
set(_licenses_out "${CMAKE_CURRENT_BINARY_DIR}/licenses.txt")
if(NOT CMAKE_BUILD_EARLY_EXPANSION)
set(_license_parts
    "NOTICE|${_repo}/NOTICE"
    "Apache License 2.0 (firmware, ESP-IDF, espressif/mdns)|${_repo}/LICENSES/Apache-2.0.txt"
    "MIT License (LVGL, stb_vorbis)|${_repo}/LICENSES/MIT.txt"
    "MIT No Attribution (dr_flac)|${_repo}/LICENSES/MIT-0.txt"
    "CC0 1.0 Universal (minimp3)|${_repo}/LICENSES/CC0-1.0.txt"
    "SIL Open Font License 1.1 (Inter, Font Awesome font)|${_repo}/LICENSES/OFL-1.1.txt"
    "Creative Commons Attribution 4.0 (Font Awesome icons)|${_repo}/LICENSES/CC-BY-4.0.txt")
idf_build_get_property(_build_components BUILD_COMPONENTS)
if("lvgl__lvgl" IN_LIST _build_components)
    idf_component_get_property(_lvgl_dir lvgl__lvgl COMPONENT_DIR)
    list(APPEND _license_parts "TJpgDec (JPEG decoder in LVGL)|${_lvgl_dir}/src/libs/tjpgd/LICENSE.txt")
endif()
set(_licenses_text "")
foreach(_part IN LISTS _license_parts)
    string(REPLACE "|" ";" _pair "${_part}")
    list(GET _pair 0 _title)
    list(GET _pair 1 _path)
    if(EXISTS "${_path}")
        file(READ "${_path}" _body)
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_path}")
    else()
        message(WARNING "license text not found: ${_path}")
        set(_body "(missing from this build: ${_path})\n")
    endif()
    string(APPEND _licenses_text "==== ${_title} ====\n\n${_body}\n\n")
endforeach()
file(WRITE "${_licenses_out}.tmp" "${_licenses_text}")
file(COPY_FILE "${_licenses_out}.tmp" "${_licenses_out}" ONLY_IF_DIFFERENT)
endif()

idf_component_register(SRC_DIRS src
                       INCLUDE_DIRS include
                       PRIV_INCLUDE_DIRS src
                       REQUIRES core ui board audio_out hmi net
                       PRIV_REQUIRES esp_driver_sdspi esp_driver_sdmmc esp_driver_spi esp_driver_gpio sdmmc fatfs
                                     vfs nvs_flash esp_timer esp_psram app_update bootloader_support esp_app_format
                                     efuse esp_system spi_flash esp_partition lvgl freertos heap log
                       EMBED_TXTFILES "${_licenses_out}")
target_compile_options(${COMPONENT_LIB} PRIVATE -O2 -Wno-unused-parameter -Wno-missing-field-initializers)
