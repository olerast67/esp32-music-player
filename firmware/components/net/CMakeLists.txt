# SPDX-License-Identifier: Apache-2.0
# Wi-Fi mode: access point / station, mDNS, HTTP server with the web UI and the REST API
# (docs/WEB_API.md), OTA. The portable parts (net_json, net_util, net_fs) are also built
# and tested on the PC by test_host/ (standalone CMake project, see its CMakeLists.txt).
# espressif/mdns comes from idf_component.yml.
idf_component_register(SRC_DIRS src
                       INCLUDE_DIRS include
                       PRIV_INCLUDE_DIRS src
                       REQUIRES core
                       PRIV_REQUIRES web esp_wifi esp_netif esp_event esp_http_server app_update
                                     bootloader_support esp_app_format esp_partition esp_hw_support
                                     esp_system nvs_flash esp_timer heap log)
target_compile_options(${COMPONENT_LIB} PRIVATE -O2 -Wno-unused-parameter -Wno-missing-field-initializers)
