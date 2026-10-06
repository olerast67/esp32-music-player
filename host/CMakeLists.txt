# SPDX-License-Identifier: Apache-2.0
# Host build: core modules, UI, unit tests, command-line player and UI simulator.
# The same C sources are compiled for the ESP32 by ESP-IDF (firmware/).
cmake_minimum_required(VERSION 3.20)
project(player_host C CXX)

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

option(PLAYER_SANITIZE "Build with AddressSanitizer and UBSan (Linux/macOS)" OFF)
option(PLAYER_BUILD_UI "Build LVGL, the UI and the simulator" ON)

set(REPO_ROOT ${CMAKE_CURRENT_LIST_DIR}/..)
set(CORE_DIR ${REPO_ROOT}/firmware/components/core)
set(UI_DIR ${REPO_ROOT}/firmware/components/ui)

set(WARN_FLAGS -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers)
if(PLAYER_SANITIZE)
    add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
    add_link_options(-fsanitize=address,undefined)
endif()

# ------------------------------------------------------------------ core ----
# One static library per module so a broken module does not break the others.
#   core_base      src/util      errors, memory, log, streams, events
#   core_dsp       src/dsp       EQ, crossfeed, volume, limiter, dither, resampler
#   core_decoders  src/decoders  WAV, AIFF, FLAC, MP3, Vorbis, DSF->DoP
#   core_library   src/library   tags, text encodings, collation, index, folders, playlists
#   core_settings  src/settings  settings file, i18n
#   core_player    src/player    queue, engine, gapless, resume, scrobbling
function(core_module name subdir)
    file(GLOB srcs CONFIGURE_DEPENDS ${CORE_DIR}/src/${subdir}/*.c)
    add_library(${name} STATIC ${srcs})
    target_include_directories(${name} PUBLIC ${CORE_DIR}/include PRIVATE ${CORE_DIR}/src ${CORE_DIR}/third_party)
    target_compile_options(${name} PRIVATE ${WARN_FLAGS})
    target_link_libraries(${name} PUBLIC ${ARGN})
endfunction()

core_module(core_base util)
if(NOT WIN32)
    target_link_libraries(core_base PUBLIC m)
endif()
core_module(core_dsp dsp core_base)
core_module(core_decoders decoders core_base)
# Vendored decoders (dr_flac, minimp3, stb_vorbis) rely on two's-complement wrap on corrupt
# input; -fwrapv makes that defined so the sanitizer fuzz run tests our code, not theirs.
set_source_files_properties(${CORE_DIR}/src/decoders/dec_flac.c ${CORE_DIR}/src/decoders/dec_mp3.c
                            ${CORE_DIR}/src/decoders/dec_vorbis.c PROPERTIES COMPILE_OPTIONS -fwrapv)
core_module(core_library library core_decoders core_base)
core_module(core_settings settings core_dsp core_base)
core_module(core_player player core_library core_decoders core_dsp core_settings core_base)

# ----------------------------------------------------------------- tests ----
# Every host/tests/test_<module>_*.c becomes one executable linked with that module.
enable_testing()
set(TEST_DATA_DIR ${CMAKE_CURRENT_LIST_DIR}/tests/data)
file(GLOB test_srcs CONFIGURE_DEPENDS ${CMAKE_CURRENT_LIST_DIR}/tests/test_*.c)
foreach(src ${test_srcs})
    get_filename_component(tname ${src} NAME_WE)
    string(REGEX MATCH "^test_([a-z]+)" _m ${tname})
    set(mod ${CMAKE_MATCH_1})
    if(mod STREQUAL "base")
        set(libs core_base)
    elseif(mod STREQUAL "dsp")
        set(libs core_dsp)
    elseif(mod STREQUAL "decoders")
        set(libs core_decoders)
    elseif(mod STREQUAL "library")
        set(libs core_library)
    elseif(mod STREQUAL "settings")
        set(libs core_settings)
    elseif(mod STREQUAL "player")
        set(libs core_player)
    else()
        message(FATAL_ERROR "Unknown test module prefix in ${tname}")
    endif()
    add_executable(${tname} ${src})
    target_include_directories(${tname} PRIVATE ${CMAKE_CURRENT_LIST_DIR}/tests ${CORE_DIR}/src ${CORE_DIR}/third_party)
    target_compile_definitions(${tname} PRIVATE TEST_DATA_DIR="${TEST_DATA_DIR}")
    target_compile_options(${tname} PRIVATE ${WARN_FLAGS})
    target_link_libraries(${tname} PRIVATE ${libs})
    add_test(NAME ${tname} COMMAND ${tname} WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
endforeach()

# ------------------------------------------------------- component tests ----
# The portable parts of the platform components (clock planning and SBC math of audio_out,
# input and battery logic of hmi, JSON, paths, files and settings of the web API in net,
# policies, readahead ring and cover scaler of app)
# are tested by standalone projects in firmware/components/<name>/test_host. They are
# added here too, so one ctest run covers everything; each still builds on its own.
# They compile their sources directly (no ESP-IDF), with zig on Windows and gcc/clang on
# Linux and macOS alike.
option(PLAYER_BUILD_COMPONENT_TESTS "Build the host tests of the platform components" ON)
if(PLAYER_BUILD_COMPONENT_TESTS)
    foreach(comp app audio_out hmi net)
        set(comp_test_dir ${REPO_ROOT}/firmware/components/${comp}/test_host)
        if(EXISTS ${comp_test_dir}/CMakeLists.txt)
            add_subdirectory(${comp_test_dir} ${CMAKE_CURRENT_BINARY_DIR}/component_tests/${comp})
        else()
            message(STATUS "No host tests for component ${comp}")
        endif()
    endforeach()
endif()

# ------------------------------------------------------------------- cli ----
# player_cli: decode a file through the full pipeline into a WAV (manual testing).
file(GLOB cli_srcs CONFIGURE_DEPENDS ${CMAKE_CURRENT_LIST_DIR}/cli/*.c)
if(cli_srcs)
    add_executable(player_cli ${cli_srcs})
    target_compile_options(player_cli PRIVATE ${WARN_FLAGS})
    target_link_libraries(player_cli PRIVATE core_player)
endif()

# -------------------------------------------------------------- UI + sim ----
# lvgl            LVGL 9.6 (host/sim/lv_conf.h), headless
# player_fake     host/fake: demo library, fake player, Bluetooth/Wi-Fi/battery stubs
# player_ui       firmware/components/ui (+ generated fonts); links the fakes instead of core_player/core_library
# player_simcore  host/sim/sim_core.c: framebuffer, fake clock, script interpreter, PNG writer
# player_sim      runs a script: player_sim host/sim/scripts/tour.txt docs/screenshots
# test_ui_*       host/sim/tests: UI unit and scenario tests
if(PLAYER_BUILD_UI)
    include(FetchContent)
    if(POLICY CMP0169)
        cmake_policy(SET CMP0169 OLD)  # FetchContent_Populate: LVGL is built from its sources below
    endif()
    FetchContent_Declare(lvgl
        GIT_REPOSITORY https://github.com/lvgl/lvgl.git
        GIT_TAG v9.6.0
        GIT_SHALLOW TRUE)
    FetchContent_GetProperties(lvgl)
    if(NOT lvgl_POPULATED)
        FetchContent_Populate(lvgl)
    endif()
    file(GLOB_RECURSE lvgl_srcs CONFIGURE_DEPENDS ${lvgl_SOURCE_DIR}/src/*.c)
    list(FILTER lvgl_srcs EXCLUDE REGEX "/src/drivers/")
    add_library(lvgl STATIC ${lvgl_srcs})
    target_include_directories(lvgl PUBLIC ${lvgl_SOURCE_DIR} ${lvgl_SOURCE_DIR}/src ${CMAKE_CURRENT_LIST_DIR}/sim)
    target_compile_definitions(lvgl PUBLIC LV_CONF_INCLUDE_SIMPLE LV_LVGL_H_INCLUDE_SIMPLE)
    target_compile_options(lvgl PRIVATE -w)  # third-party code: keep the build log readable

    file(GLOB ui_srcs CONFIGURE_DEPENDS ${UI_DIR}/src/*.c ${UI_DIR}/fonts/*.c)
    if(NOT ui_srcs)
        message(STATUS "UI sources not found yet, skipping player_ui and player_sim")
        return()
    endif()

    # The UI calls the player and library APIs; on the device they come from the core,
    # in the simulator from host/fake/ (demo data, deterministic screenshots).
    file(GLOB fake_srcs CONFIGURE_DEPENDS ${CMAKE_CURRENT_LIST_DIR}/fake/*.c)
    add_library(player_fake STATIC ${fake_srcs})
    target_include_directories(player_fake PUBLIC ${CMAKE_CURRENT_LIST_DIR}/fake ${UI_DIR}/include)
    target_compile_options(player_fake PRIVATE ${WARN_FLAGS})
    target_link_libraries(player_fake PUBLIC core_settings core_dsp core_decoders core_base)

    add_library(player_ui STATIC ${ui_srcs})
    target_include_directories(player_ui PUBLIC ${UI_DIR}/include PRIVATE ${UI_DIR}/src ${UI_DIR}/fonts)
    target_compile_options(player_ui PRIVATE ${WARN_FLAGS})
    target_link_libraries(player_ui PUBLIC lvgl player_fake core_settings core_dsp core_decoders core_base)

    add_library(player_simcore STATIC ${CMAKE_CURRENT_LIST_DIR}/sim/sim_core.c)
    target_include_directories(player_simcore PUBLIC ${CMAKE_CURRENT_LIST_DIR}/sim
                               PRIVATE ${CMAKE_CURRENT_LIST_DIR}/sim/third_party ${UI_DIR}/src)
    target_compile_options(player_simcore PRIVATE ${WARN_FLAGS})
    target_link_libraries(player_simcore PUBLIC player_ui player_fake)

    add_executable(player_sim ${CMAKE_CURRENT_LIST_DIR}/sim/sim_main.c)
    target_compile_options(player_sim PRIVATE ${WARN_FLAGS})
    target_link_libraries(player_sim PRIVATE player_simcore)

    # cmake --build <dir> --target screenshots  -> docs/screenshots/*.png
    add_custom_target(screenshots
        COMMAND player_sim ${CMAKE_CURRENT_LIST_DIR}/sim/scripts/tour.txt ${REPO_ROOT}/docs/screenshots
        DEPENDS player_sim
        WORKING_DIRECTORY ${REPO_ROOT}
        COMMENT "Rendering UI screenshots")

    file(GLOB ui_test_srcs CONFIGURE_DEPENDS ${CMAKE_CURRENT_LIST_DIR}/sim/tests/test_ui_*.c)
    foreach(src ${ui_test_srcs})
        get_filename_component(tname ${src} NAME_WE)
        add_executable(${tname} ${src})
        target_include_directories(${tname} PRIVATE ${CMAKE_CURRENT_LIST_DIR}/tests ${UI_DIR}/src)
        target_compile_definitions(${tname} PRIVATE SIM_SCRIPTS_DIR="${CMAKE_CURRENT_LIST_DIR}/sim/scripts")
        target_compile_options(${tname} PRIVATE ${WARN_FLAGS})
        target_link_libraries(${tname} PRIVATE player_simcore)
        add_test(NAME ${tname} COMMAND ${tname} WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
    endforeach()
endif()
