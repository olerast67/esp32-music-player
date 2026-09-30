// SPDX-License-Identifier: Apache-2.0
// URL path -> embedded web UI file (see web_assets.h). The blobs come from
// target_add_binary_data (CMakeLists.txt): symbols _binary_<file name>_start / _end,
// with dots turned into underscores ("index.html.gz" -> _binary_index_html_gz_start).
#include "web_assets.h"

#include <string.h>

#ifndef WEB_ASSETS_GZIP
#define WEB_ASSETS_GZIP 0
#endif

#if WEB_ASSETS_GZIP
extern const uint8_t index_html_start[] asm("_binary_index_html_gz_start");
extern const uint8_t index_html_end[] asm("_binary_index_html_gz_end");
extern const uint8_t app_js_start[] asm("_binary_app_js_gz_start");
extern const uint8_t app_js_end[] asm("_binary_app_js_gz_end");
extern const uint8_t style_css_start[] asm("_binary_style_css_gz_start");
extern const uint8_t style_css_end[] asm("_binary_style_css_gz_end");
#else
extern const uint8_t index_html_start[] asm("_binary_index_html_start");
extern const uint8_t index_html_end[] asm("_binary_index_html_end");
extern const uint8_t app_js_start[] asm("_binary_app_js_start");
extern const uint8_t app_js_end[] asm("_binary_app_js_end");
extern const uint8_t style_css_start[] asm("_binary_style_css_start");
extern const uint8_t style_css_end[] asm("_binary_style_css_end");
#endif

typedef struct {
    const char *path;
    const char *mime;
    const uint8_t *start;
    const uint8_t *end;
} entry_t;

static const entry_t k_assets[] = {
    {"/index.html", "text/html; charset=utf-8", index_html_start, index_html_end},
    {"/app.js", "text/javascript; charset=utf-8", app_js_start, app_js_end},
    {"/style.css", "text/css; charset=utf-8", style_css_start, style_css_end},
};

static void fill(const entry_t *e, web_asset_t *out) {
    out->path = e->path;
    out->mime = e->mime;
    out->data = e->start;
    out->size = (size_t)(e->end - e->start);
    out->gzip = WEB_ASSETS_GZIP != 0;
}

bool web_asset_get(const char *uri, size_t len, web_asset_t *out) {
    if (!uri || !out) return false;
    if (len == 1 && uri[0] == '/') {
        fill(&k_assets[0], out);
        return true;
    }
    for (size_t i = 0; i < sizeof k_assets / sizeof k_assets[0]; i++) {
        if (strlen(k_assets[i].path) == len && memcmp(k_assets[i].path, uri, len) == 0) {
            fill(&k_assets[i], out);
            return true;
        }
    }
    return false;
}

void web_asset_index(web_asset_t *out) {
    if (out) fill(&k_assets[0], out);
}

bool web_asset_at(size_t index, web_asset_t *out) {
    if (!out || index >= sizeof k_assets / sizeof k_assets[0]) return false;
    fill(&k_assets[index], out);
    return true;
}
