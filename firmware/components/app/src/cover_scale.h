// SPDX-License-Identifier: Apache-2.0
// Streaming resampler for album art: takes the RGB888 blocks a JPEG decoder produces in
// raster order of MCUs (rows of blocks, each row left to right) and writes a side x side
// RGB565 image. Downscaling averages every source pixel of an output pixel's box (area
// filter), upscaling repeats pixels (nearest neighbour). Memory is bounded: accumulators for
// the output rows one MCU row can touch plus a column map, independent of the source height.
// Portable C, tested on the PC (test_host/).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define COVER_MAX_SRC 4096u   // larger images are refused (decode time)
#define COVER_MAX_SIDE 512u

typedef struct {
    uint16_t src_w, src_h, side, mcu_h;
    uint16_t band_rows;       // accumulator rows (ring, indexed by output row % band_rows)
    uint16_t band_base;       // first output row not written yet
    int32_t cur_row_y;        // top source row of the MCU row being received, -1 before the first
    uint32_t *acc;            // band_rows * side * 4 (r, g, b, count)
    uint16_t *col_first, *col_last;  // output columns covered by each source column
    uint16_t *out;            // side * side RGB565, little-endian (native on ESP32 and x86)
    bool bgr;                 // input bytes are B, G, R (as LVGL's TJpgDec writes them) instead of R, G, B
} cover_scaler_t;

// Bytes of working memory for cover_scaler_init (0 if the sizes are not supported).
size_t cover_scaler_mem(uint16_t src_w, uint16_t src_h, uint16_t side, uint16_t mcu_h);
// mem must hold cover_scaler_mem() bytes, aligned for uint32_t. out is cleared to black.
bool cover_scaler_init(cover_scaler_t *s, void *mem, size_t mem_size, uint16_t src_w, uint16_t src_h, uint16_t side,
                       uint16_t mcu_h, uint16_t *out);
// One decoded block: w x h RGB888 pixels (row stride w * 3, byte order R G B, or B G R when
// s->bgr is set after init) at source position (x0, y0).
// Blocks must arrive in raster order of MCUs; out-of-order data is dropped, never written
// outside the buffers.
void cover_scaler_block(cover_scaler_t *s, const uint8_t *rgb, uint16_t x0, uint16_t y0, uint16_t w, uint16_t h);
// Write the remaining rows.
void cover_scaler_finish(cover_scaler_t *s);

#ifdef __cplusplus
}
#endif
