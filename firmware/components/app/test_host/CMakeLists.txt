# SPDX-License-Identifier: Apache-2.0
# Host tests for the portable parts of the app component: firmware version tags and image
# header checks, the DSP configuration from the settings, the settings file policy, power
# policies (low battery, auto power-off, CPU boost), scan pacing, path checks, UTF-8
# truncation, the readahead ring and chunk alignment, and album art: the scaler, the
# vendored TJpgDec with the decode wrapper (pictures in data/covers, made by
# gen_cover_jpegs.py) and the RAM and card caches. Standalone so it does not depend on ESP-IDF:
#
#   cmake -S firmware/components/app/test_host -B C:/builds/emp/app-test -G Ninja \
#         -DCMAKE_TOOLCHAIN_FILE=$PWD/host/cmake/zig-toolchain.cmake   # Windows without a compiler
#   cmake --build C:/builds/emp/app-test
#   ctest --test-dir C:/builds/emp/app-test --output-on-failure
cmake_minimum_required(VERSION 3.20)
project(app_host_tests C)

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)

set(APP_DIR ${CMAKE_CURRENT_LIST_DIR}/..)
set(COMPONENTS_DIR ${APP_DIR}/..)
set(REPO_ROOT ${COMPONENTS_DIR}/../..)
set(CORE_DIR ${COMPONENTS_DIR}/core)

# app_logic.c builds the DSP configuration from the real settings module.
file(GLOB core_dsp_srcs CONFIGURE_DEPENDS ${CORE_DIR}/src/dsp/*.c)
add_executable(test_app
    test_app.c
    ${APP_DIR}/src/app_logic.c
    ${APP_DIR}/src/ra_ring.c
    ${APP_DIR}/src/cover_scale.c
    ${APP_DIR}/src/cover_decode.c
    ${APP_DIR}/src/cover_cache.c
    ${APP_DIR}/third_party/tjpgd/tjpgd.c
    ${CORE_DIR}/src/util/base.c
    ${CORE_DIR}/src/util/audio.c
    ${CORE_DIR}/src/settings/settings.c
    ${core_dsp_srcs}
    ${CORE_DIR}/src/library/collate.c
    ${CORE_DIR}/src/library/text.c
    ${CORE_DIR}/src/library/lib_fs.c)  # collate.c hashes with lib_fnv1a32
target_include_directories(test_app PRIVATE
    ${APP_DIR}/src
    ${APP_DIR}/third_party/tjpgd
    ${CORE_DIR}/include
    ${CORE_DIR}/src
    ${REPO_ROOT}/host/tests)
target_compile_options(test_app PRIVATE -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers)
target_compile_definitions(test_app PRIVATE COVER_DATA_DIR="${CMAKE_CURRENT_LIST_DIR}/data/covers"
                                            TEST_TMP_DIR="${CMAKE_CURRENT_BINARY_DIR}")
if(NOT WIN32)
    target_link_libraries(test_app PRIVATE m)
endif()

enable_testing()
add_test(NAME test_app COMMAND test_app)
