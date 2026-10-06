// SPDX-License-Identifier: Apache-2.0
// Album art for Now Playing: the embedded picture of the track (FLAC PICTURE, ID3 APIC, MP4
// covr: offset and size come from the tag parser), else cover.jpg / folder.jpg / front.jpg
// next to the file. JPEG only (baseline, via LVGL's TJpgDec); PNG and progressive JPEG are
// not supported. The picture is scaled to side x side RGB565 with cover_scale.c. Memory is
// bounded (decoder pool + one band of accumulators, ~60 KiB for a 144 px cover) and any
// failure returns false. Called from the UI task.
//
// Time: LVGL's TJpgDec is built without its descaling (JD_USE_SCALE 0), so every pixel goes
// through the IDCT: about 1 s per 1-1.5 Mpx at 160 MHz. Pictures above COVER_MAX_PIXELS are
// skipped (the next candidate is tried: embedded, then cover.jpg, folder.jpg, ...), the CPU
// is boosted while decoding, and the decoder yields a tick every COVER_YIELD_MS so the
// service and scan tasks and the core 0 idle task (task watchdog) keep running. The UI keeps
// the result per album (scr_now.c), so this runs once per album, not per track.
#include <stdio.h>
#include <string.h>

#include "app_logic.h"
#include "app_priv.h"
#include "core/base.h"
#include "cover_scale.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "hmi.h"
#include "libs/tjpgd/tjpgd.h"

static const char *TAG = "cover";

#define JPEG_POOL 4096u  // TJpgDec work area (JD_FASTDECODE 1 without scaling needs ~3.1 KiB)
#define FOLDER_ART_MAX (8u * 1024u * 1024u)
#define COVER_MAX_PIXELS (2048u * 2048u)  // ~3-4 s of decoding; a 3000 x 3000 scan would take ~8 s
#define COVER_YIELD_MS 25

typedef struct {
    FILE *f;
    uint32_t left;        // bytes of the image still unread
    cover_scaler_t sc;
    int64_t next_yield_us;
    bool failed;
} jpg_ctx_t;

static size_t jpg_in(JDEC *jd, uint8_t *buf, size_t n) {
    jpg_ctx_t *c = jd->device;
    if (n > c->left) n = c->left;
    if (!n) return 0;
    size_t got;
    if (buf) {
        got = fread(buf, 1, n, c->f);
    } else {
        got = fseek(c->f, (long)n, SEEK_CUR) == 0 ? n : 0;
    }
    c->left -= (uint32_t)got;
    return got;
}

static int jpg_out(JDEC *jd, void *bitmap, JRECT *r) {
    jpg_ctx_t *c = jd->device;
    if (r->right < r->left || r->bottom < r->top) return 1;
    cover_scaler_block(&c->sc, bitmap, r->left, r->top, (uint16_t)(r->right - r->left + 1),
                       (uint16_t)(r->bottom - r->top + 1));
    int64_t now = esp_timer_get_time();
    if (now >= c->next_yield_us) {
        vTaskDelay(1);  // lower priorities on this core (svc, scan, IDLE0) get a tick
        c->next_yield_us = esp_timer_get_time() + COVER_YIELD_MS * 1000;
    }
    return 1;
}

static bool decode_at(const char *path, uint64_t offset, uint32_t size, uint16_t *out, uint16_t side) {
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    bool ok = false;
    uint8_t *pool = NULL;
    void *mem = NULL;
    jpg_ctx_t c = {.f = f, .left = size};
    uint8_t magic[3];
    if (offset > (uint64_t)0x7FFFFFFF || fseek(f, (long)offset, SEEK_SET) != 0) goto out;
    if (fread(magic, 1, 3, f) != 3 || magic[0] != 0xFF || magic[1] != 0xD8 || magic[2] != 0xFF) goto out;  // not JPEG
    if (fseek(f, (long)offset, SEEK_SET) != 0) goto out;

    pool = heap_caps_malloc(JPEG_POOL, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!pool) pool = core_malloc(JPEG_POOL);
    if (!pool) goto out;
    JDEC jd;
    JRESULT rc = jd_prepare(&jd, jpg_in, pool, JPEG_POOL, &c);
    if (rc != JDR_OK) {
        ESP_LOGD(TAG, "%s: jd_prepare %d", core_path_basename(path), (int)rc);
        goto out;
    }
    if ((uint32_t)jd.width * jd.height > COVER_MAX_PIXELS) {
        ESP_LOGI(TAG, "%s: %ux%u is too large to decode in time (at most %u pixels): skipped",
                 core_path_basename(path), jd.width, jd.height, (unsigned)COVER_MAX_PIXELS);
        goto out;
    }
    uint16_t mcu_h = (uint16_t)(jd.msy * 8u);
    size_t need = cover_scaler_mem(jd.width, jd.height, side, mcu_h);
    if (!need) {
        ESP_LOGD(TAG, "%s: %ux%u not supported", core_path_basename(path), jd.width, jd.height);
        goto out;
    }
    mem = core_malloc(need);
    if (!mem || !cover_scaler_init(&c.sc, mem, need, jd.width, jd.height, side, mcu_h, out)) goto out;
    c.sc.bgr = true;  // LVGL's copy of TJpgDec writes B, G, R
    c.next_yield_us = esp_timer_get_time() + COVER_YIELD_MS * 1000;
    power_boost(true);
    rc = jd_decomp(&jd, jpg_out, 0);
    power_boost(false);
    if (rc != JDR_OK) {
        ESP_LOGD(TAG, "%s: jd_decomp %d", core_path_basename(path), (int)rc);
        goto out;
    }
    cover_scaler_finish(&c.sc);
    ok = true;
out:
    core_free(mem);
    if (pool) heap_caps_free(pool);
    fclose(f);
    return ok;
}

static bool folder_art(const char *track, uint16_t *out, uint16_t side) {
    static const char *const names[] = {"cover.jpg", "folder.jpg", "front.jpg", "albumart.jpg"};
    char dir[CORE_PATH_MAX], path[CORE_PATH_MAX];
    core_path_dirname(track, dir, sizeof dir);
    for (size_t i = 0; i < CORE_ARRAY_SIZE(names); i++) {
        if (core_path_join(path, sizeof path, dir, names[i]) != CORE_OK) continue;
        FILE *f = fopen(path, "rb");  // FAT names are case-insensitive: Cover.JPG matches
        if (!f) continue;
        long sz = -1;
        if (fseek(f, 0, SEEK_END) == 0) sz = ftell(f);
        fclose(f);
        if (sz <= 0 || (uint64_t)sz > FOLDER_ART_MAX) continue;
        if (decode_at(path, 0, (uint32_t)sz, out, side)) return true;
    }
    return false;
}

bool cover_load(const char *path, uint64_t offset, uint32_t size, uint16_t *out, uint16_t side) {
    if (!path || !*path || !out || side == 0 || side > COVER_MAX_SIDE || !storage_available()) return false;
    if (!app_path_below(APP_MOUNT, path)) return false;
    if (offset && size && decode_at(path, offset, size, out, side)) return true;
    return folder_art(path, out, side);
}
