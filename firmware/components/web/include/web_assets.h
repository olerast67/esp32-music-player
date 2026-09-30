// SPDX-License-Identifier: Apache-2.0
// The web interface (www/index.html, app.js, style.css) embedded into the firmware image.
//
// The build compresses every file with gzip -9 (CMakeLists.txt) and embeds the .gz files,
// so the page travels as about a third of its size over the slow ESP32 Wi-Fi; the HTTP
// server then sends them with "Content-Encoding: gzip". Without Python at build time
// (or with -DWEB_ASSETS_GZIP=OFF) the raw files are embedded and gzip is false.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const char *path;     // URL path: "/index.html", "/app.js", "/style.css"
    const char *mime;     // Content-Type value
    const uint8_t *data;  // file contents (a gzip stream when gzip is true)
    size_t size;
    bool gzip;
} web_asset_t;

// The asset for the URL path uri[0..len) ("/" is index.html). False for any other path.
bool web_asset_get(const char *uri, size_t len, web_asset_t *out);
// index.html: the single-page app, also served for unknown paths (its router reads location.hash).
void web_asset_index(web_asset_t *out);
// All assets by index (0 = index.html), e.g. for a size report. False past the end.
bool web_asset_at(size_t index, web_asset_t *out);

#ifdef __cplusplus
}
#endif
