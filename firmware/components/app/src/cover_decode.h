// SPDX-License-Identifier: Apache-2.0
// Album art decoding, portable C (no ESP-IDF), tested on the PC (test_host/): a baseline JPEG
// read from a FILE (at an offset, of a size) is decoded by TJpgDec (third_party/tjpgd) at the
// largest 1/2^n scale whose output is still at least side x side, and box-scaled to
// side x side RGB565 by cover_scale.c.
//
// Work is bounded: below 1/8 every pixel goes through the IDCT, so such images are capped at
// COVER_MAX_IDCT_PIXELS (bigger ones are decoded at 1/8, where only the DC value of each
// 8 x 8 block is used); sources above COVER_MAX_PIXELS or COVER_MAX_JPEG_BYTES are refused.
// Memory is bounded: the caller's TJpgDec pool and read buffer plus the scaler's band of
// accumulators (about 60 KiB for a 144 px cover), independent of the image size. Corrupt
// data ends the decode with an error; the reader never goes past offset + size.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

#define COVER_JPEG_POOL (12u * 1024u)                // TJpgDec work area (JD_FASTDECODE 2: ~10 KiB used)
#define COVER_IO_BUF (8u * 1024u)                    // read buffer: one card read per refill
#define COVER_MAX_JPEG_BYTES (8u * 1024u * 1024u)
#define COVER_MAX_PIXELS (48u * 1024u * 1024u)       // ~7000 x 7000: Huffman decoding alone takes seconds
#define COVER_MAX_IDCT_PIXELS (4u * 1024u * 1024u)   // full IDCT for 4 Mpx: ~3 s at 160 MHz

// TJpgDec scale (0..3 = 1/1, 1/2, 1/4, 1/8) for a w x h source and a side x side output, or
// -1 when the image is not decoded (empty, over the caps, or still too large at 1/8).
int cover_pick_scale(uint32_t w, uint32_t h, uint16_t side);

typedef enum {
    COVER_DEC_OK = 0,
    COVER_DEC_NOT_JPEG,     // no JPEG start (PNG, GIF, garbage)
    COVER_DEC_UNSUPPORTED,  // progressive, arithmetic, CMYK, unusual sampling, huge tables
    COVER_DEC_TOO_LARGE,    // over the work caps
    COVER_DEC_CORRUPT,      // broken or truncated data
    COVER_DEC_IO,           // read error
    COVER_DEC_NOMEM,
    COVER_DEC_ABORTED,      // keep_going() or before_read() said stop
    COVER_DEC_BAD_ARGS,
} cover_dec_result_t;

const char *cover_dec_result_name(cover_dec_result_t r);

typedef struct {
    void *pool;                   // COVER_JPEG_POOL bytes, 4-byte aligned (internal RAM is faster)
    uint8_t *io;                  // read buffer of io_size bytes (> 0)
    size_t io_size;
    // Called before every read from the file (pacing). May block. False stops the decode.
    bool (*before_read)(void *user);
    // Called after every decoded MCU (cancel, time budget, yielding). False stops the decode.
    bool (*keep_going)(void *user);
    void *user;
} cover_decode_opts_t;

typedef struct {
    uint16_t width, height;       // source size
    int8_t scale;                 // the scale used (-1 before the header was read)
} cover_dec_info_t;

// Decode the JPEG at [offset, offset + size) of f into out (side * side RGB565, native byte
// order). f is read with fseek/fread only. On any result but COVER_DEC_OK the content of out
// is undefined. info (optional) receives the header data.
cover_dec_result_t cover_decode_jpeg(FILE *f, uint64_t offset, uint32_t size, uint16_t side, uint16_t *out,
                                     const cover_decode_opts_t *opts, cover_dec_info_t *info);

#ifdef __cplusplus
}
#endif
