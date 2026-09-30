# SPDX-License-Identifier: Apache-2.0
# Portable core. ESP-IDF builds it as one component; the host build (host/CMakeLists.txt)
# compiles the same sources as separate per-module libraries.
if(ESP_PLATFORM)
    idf_component_register(SRC_DIRS src/util src/dsp src/decoders src/library src/settings src/player
                           INCLUDE_DIRS include
                           PRIV_INCLUDE_DIRS src third_party)
    target_compile_options(${COMPONENT_LIB} PRIVATE -O2 -Wno-unused-parameter -Wno-missing-field-initializers)
endif()
