# SPDX-License-Identifier: Apache-2.0
# ESP-IDF project. Build for a board:
#   idf.py -B build-lite -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.lite" build
#   idf.py -B build-pro  -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.pro"  build
#
# Version: PROJECT_VER = "<PLAYER_VERSION>+<board>" (for example "0.1.0+lite"). The board tag
# lets OTA over Wi-Fi and card updates (/sdcard/update/firmware.bin) refuse an image built for
# another board. Pass -DPLAYER_VERSION=1.2.3 for releases (semver, may carry "-rc.1" or build
# metadata: "0.2.0-dev+abc1234" becomes "0.2.0-dev+abc1234.lite"). The board comes from
# -DPLAYER_BOARD=lite|pro, else from the sdkconfig.defaults.<board> file in SDKCONFIG_DEFAULTS,
# else from an existing sdkconfig, else "lite" (the Kconfig default). The firmware checks at
# boot that the tag matches the board it was compiled for.
cmake_minimum_required(VERSION 3.22)

set(PLAYER_VERSION "0.1.0" CACHE STRING "Firmware version without the board tag (semver)")

if(NOT PLAYER_BOARD)
    set(_defaults "${SDKCONFIG_DEFAULTS}")
    if(NOT _defaults AND DEFINED ENV{SDKCONFIG_DEFAULTS})
        set(_defaults "$ENV{SDKCONFIG_DEFAULTS}")
    endif()
    foreach(_f IN LISTS _defaults)
        if(_f MATCHES "sdkconfig\\.defaults\\.([a-z0-9_-]+)$")
            set(PLAYER_BOARD "${CMAKE_MATCH_1}")
        endif()
    endforeach()
endif()
if(NOT PLAYER_BOARD)
    set(_sdkconfig "${SDKCONFIG}")
    if(NOT _sdkconfig)
        set(_sdkconfig "${CMAKE_CURRENT_LIST_DIR}/sdkconfig")
    endif()
    if(EXISTS "${_sdkconfig}")
        file(STRINGS "${_sdkconfig}" _pro REGEX "^CONFIG_PLAYER_BOARD_PRO=y")
        if(_pro)
            set(PLAYER_BOARD "pro")
        else()
            set(PLAYER_BOARD "lite")
        endif()
    endif()
endif()
if(NOT PLAYER_BOARD)
    set(PLAYER_BOARD "lite")
endif()
if(NOT PLAYER_BOARD MATCHES "^[a-z0-9-]+$")
    message(FATAL_ERROR "PLAYER_BOARD '${PLAYER_BOARD}' must be lowercase letters, digits and '-'")
endif()

if(PLAYER_VERSION MATCHES "\\+")
    set(PROJECT_VER "${PLAYER_VERSION}.${PLAYER_BOARD}")
else()
    set(PROJECT_VER "${PLAYER_VERSION}+${PLAYER_BOARD}")
endif()
string(LENGTH "${PROJECT_VER}" _ver_len)
if(_ver_len GREATER 31)
    message(FATAL_ERROR "PROJECT_VER '${PROJECT_VER}' is longer than esp_app_desc_t.version (31 chars)")
endif()
message(STATUS "esp32-music-player ${PROJECT_VER}")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(esp32_music_player)
