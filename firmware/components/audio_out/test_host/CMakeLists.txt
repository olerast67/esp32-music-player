# SPDX-License-Identifier: Apache-2.0
# Host tests for the portable parts of the audio_out component (clock planning, SBC math,
# PCM FIFOs, Bluetooth device memory). Standalone so it does not depend on the ESP-IDF build:
#
#   cmake -S firmware/components/audio_out/test_host -B host/build-audio -G Ninja \
#         -DCMAKE_TOOLCHAIN_FILE=host/cmake/zig-toolchain.cmake     # Windows without a compiler
#   cmake --build host/build-audio
#   ctest --test-dir host/build-audio --output-on-failure
cmake_minimum_required(VERSION 3.20)
project(audio_out_host_tests C)

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)

set(AO_DIR ${CMAKE_CURRENT_LIST_DIR}/..)
set(COMPONENTS_DIR ${AO_DIR}/..)
set(REPO_ROOT ${COMPONENTS_DIR}/../..)

add_executable(test_audio_out
    test_audio_out.c
    ${AO_DIR}/src/wired_plan.c
    ${AO_DIR}/src/sbc_info.c
    ${AO_DIR}/src/pcm_fifo.c
    ${AO_DIR}/src/wired_fifo.c
    ${AO_DIR}/src/bt_devices.c
    ${AO_DIR}/src/bt_volume.c
    ${COMPONENTS_DIR}/core/src/util/base.c
    ${COMPONENTS_DIR}/core/src/util/audio.c)
target_include_directories(test_audio_out PRIVATE
    ${AO_DIR}/src
    ${COMPONENTS_DIR}/core/include
    ${COMPONENTS_DIR}/board/include
    ${REPO_ROOT}/host/tests)
target_compile_options(test_audio_out PRIVATE -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers)
target_compile_definitions(test_audio_out PRIVATE TEST_TMP_DIR="${CMAKE_CURRENT_BINARY_DIR}")
if(NOT WIN32)
    target_link_libraries(test_audio_out PRIVATE m)
endif()

enable_testing()
add_test(NAME test_audio_out COMMAND test_audio_out WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
