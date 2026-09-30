# SPDX-License-Identifier: Apache-2.0
# Web interface files (www/) embedded into the firmware image.
#
# Every file is compressed at build time with gzip -9 (tools/gzip_asset.py) into the
# build directory and the .gz file is embedded: symbols _binary_<file>_<ext>_gz_start /
# _end. The HTTP server sends them with "Content-Encoding: gzip", about 27 KB instead of
# ~76 KB over the slow ESP32 Wi-Fi. Without Python, or with -DWEB_ASSETS_GZIP=OFF, the
# raw files are embedded instead (_binary_<file>_<ext>_start / _end). src/web_assets.c
# hides the difference behind include/web_assets.h.
idf_component_register(SRCS src/web_assets.c
                       INCLUDE_DIRS include)

set(WEB_ASSETS_GZIP ON CACHE BOOL "Embed the web UI gzip-compressed")
set(web_files index.html app.js style.css)
idf_build_get_property(web_python PYTHON)
if(WEB_ASSETS_GZIP AND NOT web_python)
    message(WARNING "web: Python not found, embedding the web UI uncompressed")
endif()

if(WEB_ASSETS_GZIP AND web_python)
    set(web_gz_dir ${CMAKE_CURRENT_BINARY_DIR}/www_gz)
    file(MAKE_DIRECTORY ${web_gz_dir})
    foreach(f ${web_files})
        set(src ${CMAKE_CURRENT_LIST_DIR}/www/${f})
        set(gz ${web_gz_dir}/${f}.gz)
        add_custom_command(OUTPUT ${gz}
                           COMMAND ${web_python} ${CMAKE_CURRENT_LIST_DIR}/tools/gzip_asset.py ${src} ${gz}
                           DEPENDS ${src} ${CMAKE_CURRENT_LIST_DIR}/tools/gzip_asset.py
                           COMMENT "gzip -9 www/${f}"
                           VERBATIM)
        target_add_binary_data(${COMPONENT_LIB} ${gz} BINARY)
    endforeach()
    target_compile_definitions(${COMPONENT_LIB} PRIVATE WEB_ASSETS_GZIP=1)
else()
    foreach(f ${web_files})
        target_add_binary_data(${COMPONENT_LIB} ${CMAKE_CURRENT_LIST_DIR}/www/${f} BINARY)
    endforeach()
    target_compile_definitions(${COMPONENT_LIB} PRIVATE WEB_ASSETS_GZIP=0)
endif()
