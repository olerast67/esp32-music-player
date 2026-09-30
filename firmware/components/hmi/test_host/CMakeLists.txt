# SPDX-License-Identifier: Apache-2.0
# Host tests for the portable parts of the hmi component: button and HOLD debouncing,
# long press and repeat, wheel counting and acceleration, battery math, backlight gamma,
# board pin checks. Standalone so it does not depend on the ESP-IDF build:
#
#   cmake -S firmware/components/hmi/test_host -B host/build-hmi -G Ninja \
#         -DCMAKE_TOOLCHAIN_FILE=host/cmake/zig-toolchain.cmake     # Windows without a compiler
#   cmake --build host/build-hmi
#   ctest --test-dir host/build-hmi --output-on-failure
cmake_minimum_required(VERSION 3.20)
project(hmi_host_tests C)

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)

set(HMI_DIR ${CMAKE_CURRENT_LIST_DIR}/..)
set(COMPONENTS_DIR ${HMI_DIR}/..)
set(REPO_ROOT ${COMPONENTS_DIR}/../..)

add_executable(test_hmi
    test_hmi.c
    ${HMI_DIR}/src/input_logic.c
    ${HMI_DIR}/src/battery_logic.c
    ${HMI_DIR}/src/hmi_util.c
    ${COMPONENTS_DIR}/board/src/board_lite.c)
target_include_directories(test_hmi PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/stub    # lvgl.h and sdkconfig.h stand-ins
    ${HMI_DIR}/src
    ${COMPONENTS_DIR}/board/include
    ${COMPONENTS_DIR}/ui/include
    ${COMPONENTS_DIR}/core/include
    ${REPO_ROOT}/host/tests)
target_compile_options(test_hmi PRIVATE -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers)
if(NOT WIN32)
    target_link_libraries(test_hmi PRIVATE m)
endif()

enable_testing()
add_test(NAME test_hmi COMMAND test_hmi)
