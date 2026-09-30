# SPDX-License-Identifier: Apache-2.0
# Host tests for the portable parts of the net component: JSON writer/parser, query
# strings and path sandboxing, header values, Wi-Fi helpers and the file operations of
# the web file manager (listing, mkdir -p, recursive delete, uploads through ".part"),
# the settings / EQ-preset logic of GET|PUT /api/settings and PUT /api/eq, and the clock
# helpers of POST /api/time. host/CMakeLists.txt adds this project to the main host build
# (one ctest run for everything); it also builds on its own, without ESP-IDF:
#
#   cmake -S firmware/components/net/test_host -B host/build-net -G Ninja \
#         -DCMAKE_TOOLCHAIN_FILE=$PWD/host/cmake/zig-toolchain.cmake  # Windows without a compiler
#   cmake --build host/build-net
#   ctest --test-dir host/build-net --output-on-failure
cmake_minimum_required(VERSION 3.20)
project(net_host_tests C)

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)

set(NET_DIR ${CMAKE_CURRENT_LIST_DIR}/..)
set(COMPONENTS_DIR ${NET_DIR}/..)
set(REPO_ROOT ${COMPONENTS_DIR}/../..)
set(CORE_DIR ${COMPONENTS_DIR}/core)

# net_settings.c is tested against the real settings module and AutoEQ parser.
file(GLOB core_dsp_srcs CONFIGURE_DEPENDS ${CORE_DIR}/src/dsp/*.c)
add_executable(test_net
    test_net.c
    ${NET_DIR}/src/net_json.c
    ${NET_DIR}/src/net_util.c
    ${NET_DIR}/src/net_fs.c
    ${NET_DIR}/src/net_settings.c
    ${CORE_DIR}/src/util/base.c
    ${CORE_DIR}/src/util/audio.c
    ${CORE_DIR}/src/settings/settings.c
    ${core_dsp_srcs}
    ${CORE_DIR}/src/library/collate.c
    ${CORE_DIR}/src/library/text.c
    ${CORE_DIR}/src/library/lib_fs.c)  # collate.c hashes with lib_fnv1a32
target_include_directories(test_net PRIVATE
    ${NET_DIR}/src
    ${CORE_DIR}/include
    ${CORE_DIR}/src
    ${REPO_ROOT}/host/tests)
target_compile_options(test_net PRIVATE -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers)
target_compile_definitions(test_net PRIVATE TEST_TMP_DIR="${CMAKE_CURRENT_BINARY_DIR}")
if(NOT WIN32)
    target_link_libraries(test_net PRIVATE m)
endif()

enable_testing()
add_test(NAME test_net COMMAND test_net WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
