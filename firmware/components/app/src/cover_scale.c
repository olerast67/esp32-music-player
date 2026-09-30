// SPDX-License-Identifier: Apache-2.0
#include "cover_scale.h"

#include <string.h>

// Output pixel o covers source pixels [o*S/side, max(o*S/side + 1, (o+1)*S/side)).
// For a source coordinate x these give the range of output coordinates it belongs to.
static uint16_t map_first(uint32_t x, uint32_t src, uint32_t side) {
    uint32_t v = src >= side ? ((x + 1) * side + src - 1) / src - 1  // ceil((x+1)*side/src) - 1
                             : (x * side + src - 1) / src;            // ceil(x*side/src)
    return (uint16_t)(v < side ? v : side - 1);
}

static uint16_t map_last(uint32_t x, uint32_t src, uint32_t side) {
    uint32_t v = ((x + 1) * side - 1) / src;  // floor(((x+1)*side - 1)/src)
    return (uint16_t)(v < side ? v : side - 1);
}

static bool sizes_ok(uint16_t src_w, uint16_t src_h, uint16_t side, uint16_t mcu_h) {
    if (!(src_w && src_h && side && mcu_h && src_w <= COVER_MAX_SRC && src_h <= COVER_MAX_SRC &&
          side <= COVER_MAX_SIDE && mcu_h <= 32))
        return false;
    // The 32-bit sums of one output pixel must not overflow: box * 255 < 2^32.
    uint64_t box = (uint64_t)((src_w + side - 1u) / side) * ((src_h + side - 1u) / side);
    return box < (1u << 24);
}

static uint16_t band_rows_for(uint16_t src_h, uint16_t side, uint16_t mcu_h) {
    uint32_t rows = ((uint32_t)mcu_h * side + src_h - 1) / src_h + 2;
    return (uint16_t)(rows < side ? rows : side);
}

size_t cover_scaler_mem(uint16_t src_w, uint16_t src_h, uint16_t side, uint16_t mcu_h) {
    if (!sizes_ok(src_w, src_h, side, mcu_h)) return 0;
    size_t acc = (size_t)band_rows_for(src_h, side, mcu_h) * side * 4u * sizeof(uint32_t);
    return acc + (size_t)src_w * 2u * sizeof(uint16_t);
}

bool cover_scaler_init(cover_scaler_t *s, void *mem, size_t mem_size, uint16_t src_w, uint16_t src_h, uint16_t side,
                       uint16_t mcu_h, uint16_t *out) {
    if (!s || !mem || !out) return false;
    size_t need = cover_scaler_mem(src_w, src_h, side, mcu_h);
    if (!need || mem_size < need) return false;
    memset(s, 0, sizeof *s);
    s->src_w = src_w;
    s->src_h = src_h;
    s->side = side;
    s->mcu_h = mcu_h;
    s->band_rows = band_rows_for(src_h, side, mcu_h);
    s->cur_row_y = -1;
    s->acc = (uint32_t *)mem;
    size_t acc_words = (size_t)s->band_rows * side * 4u;
    memset(s->acc, 0, acc_words * sizeof(uint32_t));
    s->col_first = (uint16_t *)(s->acc + acc_words);
    s->col_last = s->col_first + src_w;
    for (uint32_t x = 0; x < src_w; x++) {
        s->col_first[x] = map_first(x, src_w, side);
        s->col_last[x] = map_last(x, src_w, side);
    }
    s->out = out;
    memset(out, 0, (size_t)side * side * sizeof(uint16_t));
    return true;
}

static uint32_t *acc_row(cover_scaler_t *s, uint32_t oy) {
    return s->acc + (size_t)(oy % s->band_rows) * s->side * 4u;
}

// Write output rows [band_base, upto) and clear their accumulators.
static void emit_rows(cover_scaler_t *s, uint32_t upto) {
    if (upto > s->side) upto = s->side;
    for (uint32_t oy = s->band_base; oy < upto; oy++) {
        uint32_t *a = acc_row(s, oy);
        uint16_t *o = s->out + (size_t)oy * s->side;
        for (uint32_t ox = 0; ox < s->side; ox++, a += 4) {
            uint32_t n = a[3];
            if (n) {
                uint32_t c0 = (a[0] + n / 2) / n, g = (a[1] + n / 2) / n, c2 = (a[2] + n / 2) / n;
                uint32_t r = s->bgr ? c2 : c0, b = s->bgr ? c0 : c2;
                o[ox] = (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
            }
            a[0] = a[1] = a[2] = a[3] = 0;
        }
    }
    if (upto > s->band_base) s->band_base = (uint16_t)upto;
}

void cover_scaler_block(cover_scaler_t *s, const uint8_t *rgb, uint16_t x0, uint16_t y0, uint16_t w, uint16_t h) {
    if (!s || !s->acc || !rgb || !w || !h || x0 >= s->src_w || y0 >= s->src_h) return;
    if ((int32_t)y0 != s->cur_row_y) {
        if ((int32_t)y0 < s->cur_row_y) return;  // blocks out of raster order
        // A new row of MCUs: output rows that end above it are complete.
        emit_rows(s, map_first(y0, s->src_h, s->side));
        s->cur_row_y = y0;
    }
    const uint32_t band_end = (uint32_t)s->band_base + s->band_rows;
    for (uint32_t yy = 0; yy < h; yy++) {
        uint32_t sy = (uint32_t)y0 + yy;
        if (sy >= s->src_h) break;
        uint32_t oy0 = map_first(sy, s->src_h, s->side), oy1 = map_last(sy, s->src_h, s->side);
        const uint8_t *px = rgb + (size_t)yy * w * 3u;
        for (uint32_t xx = 0; xx < w; xx++, px += 3) {
            uint32_t sx = (uint32_t)x0 + xx;
            if (sx >= s->src_w) break;
            uint32_t ox0 = s->col_first[sx], ox1 = s->col_last[sx];
            for (uint32_t oy = oy0; oy <= oy1; oy++) {
                if (oy < s->band_base || oy >= band_end) continue;
                uint32_t *a = acc_row(s, oy) + ox0 * 4u;
                for (uint32_t ox = ox0; ox <= ox1; ox++, a += 4) {
                    a[0] += px[0];
                    a[1] += px[1];
                    a[2] += px[2];
                    a[3]++;
                }
            }
        }
    }
}

void cover_scaler_finish(cover_scaler_t *s) {
    if (s && s->acc) emit_rows(s, s->side);
}
