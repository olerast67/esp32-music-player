# SPDX-License-Identifier: Apache-2.0
# ESP-IDF project. Build for a board:
#   idf.py -B build-lite -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.lite" build
#   idf.py -B build-pro  -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.pro"  build
cmake_minimum_required(VERSION 3.22)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(esp32_music_player)
