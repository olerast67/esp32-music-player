# SPDX-License-Identifier: Apache-2.0
# LVGL user interface (portable: also built by host/CMakeLists.txt for the simulator).
if(ESP_PLATFORM)
    idf_component_register(SRC_DIRS src fonts
                           INCLUDE_DIRS include
                           PRIV_INCLUDE_DIRS src fonts
                           REQUIRES core lvgl)
    target_compile_options(${COMPONENT_LIB} PRIVATE -O2 -Wno-unused-parameter -Wno-missing-field-initializers)
endif()
