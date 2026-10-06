# SPDX-License-Identifier: Apache-2.0
# Portable core. ESP-IDF builds it as one component; the host build (host/CMakeLists.txt)
# compiles the same sources as separate per-module libraries.
if(ESP_PLATFORM)
    idf_component_register(SRC_DIRS src/util src/dsp src/decoders src/library src/settings src/player
                           INCLUDE_DIRS include
                           PRIV_INCLUDE_DIRS src third_party)
    target_compile_options(${COMPONENT_LIB} PRIVATE -O2 -Wno-unused-parameter -Wno-missing-field-initializers)
    # Vendored decoders expect two's-complement wrap on corrupt input (see host/CMakeLists.txt).
    set_source_files_properties(src/decoders/dec_flac.c src/decoders/dec_mp3.c src/decoders/dec_vorbis.c
                                PROPERTIES COMPILE_OPTIONS -fwrapv)
endif()
