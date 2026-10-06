// SPDX-License-Identifier: Apache-2.0
#include "cover_decode.h"

#include <string.h>

#include "core/base.h"
#include "cover_scale.h"
#include "tjpgd.h"

int cover_pick_scale(uint32_t w, uint32_t h, uint16_t side) {
    if (!w || !h || !side || (uint64_t)w * h > COVER_MAX_PIXELS) return -1;
    int s = 0;
    while (s < 3 && (w >> (s + 1)) >= side && (h >> (s + 1)) >= side) s++;
    // Below 1/8 every pixel goes through the IDCT; at 1/8 only the DC value of each block.
    if (s < 3 && (uint64_t)w * h > COVER_MAX_IDCT_PIXELS) s = 3;
    while (s < 3 && ((w >> s) > COVER_MAX_SRC || (h >> s) > COVER_MAX_SRC)) s++;
    uint32_t sw = w >> s, sh = h >> s;
    if (!sw || !sh || sw > COVER_MAX_SRC || sh > COVER_MAX_SRC) return -1;
    return s;
}

const char *cover_dec_result_name(cover_dec_result_t r) {
    switch (r) {
    case COVER_DEC_OK: return "ok";
    case COVER_DEC_NOT_JPEG: return "not a JPEG";
    case COVER_DEC_UNSUPPORTED: return "unsupported JPEG (progressive?)";
    case COVER_DEC_TOO_LARGE: return "too large";
    case COVER_DEC_CORRUPT: return "corrupt";
    case COVER_DEC_IO: return "read error";
    case COVER_DEC_NOMEM: return "out of memory";
    case COVER_DEC_ABORTED: return "aborted";
    case COVER_DEC_BAD_ARGS: return "bad arguments";
    }
    return "?";
}

typedef struct {
    FILE *f;
    uint32_t left;  // bytes of the image not taken from the file yet
    uint8_t *buf;
    size_t buf_size, buf_len, buf_pos;
    bool io_error;  // read error or end of file before offset + size
    bool stopped;   // a callback said stop
    const cover_decode_opts_t *o;
    cover_scaler_t sc;
} dec_ctx_t;

static bool refill(dec_ctx_t *c) {
    c->buf_len = c->buf_pos = 0;
    if (!c->left) return false;
    if (c->o->before_read && !c->o->before_read(c->o->user)) {
        c->stopped = true;
        return false;
    }
    size_t want = c->buf_size < c->left ? c->buf_size : c->left;
    size_t got = fread(c->buf, 1, want, c->f);
    if (!got) {
        c->io_error = true;
        return false;
    }
    c->left -= (uint32_t)got;
    c->buf_len = got;
    return true;
}

// TJpgDec input: copy n bytes to dst, or skip them when dst is NULL (APPn segments: EXIF
// thumbnails, ICC profiles). Returns the bytes handled; fewer means error or end of data.
static size_t jpg_in(JDEC *jd, uint8_t *dst, size_t n) {
    dec_ctx_t *c = (dec_ctx_t *)jd->device;
    size_t done = 0;
    while (done < n && !c->stopped) {
        if (c->buf_pos == c->buf_len) {
            size_t skip = n - done;
            if (!dst && skip > c->buf_size) {
                // A large segment to skip: seek over it instead of reading it.
                if (skip > c->left) skip = c->left;
                if (!skip || fseek(c->f, (long)skip, SEEK_CUR) != 0) {
                    c->io_error = skip != 0;
                    break;
                }
                c->left -= (uint32_t)skip;
                done += skip;
                continue;
            }
            if (!refill(c)) break;
        }
        size_t k = c->buf_len - c->buf_pos;
        if (k > n - done) k = n - done;
        if (dst) memcpy(dst + done, c->buf + c->buf_pos, k);
        c->buf_pos += k;
        done += k;
    }
    return done;
}

// TJpgDec output: one decoded (and descaled) MCU in RGB888, in raster order of MCUs.
static int jpg_out(JDEC *jd, void *bitmap, JRECT *r) {
    dec_ctx_t *c = (dec_ctx_t *)jd->device;
    if (r->right < r->left || r->bottom < r->top) return 0;
    cover_scaler_block(&c->sc, (const uint8_t *)bitmap, r->left, r->top, (uint16_t)(r->right - r->left + 1),
                       (uint16_t)(r->bottom - r->top + 1));
    if (c->o->keep_going && !c->o->keep_going(c->o->user)) {
        c->stopped = true;
        return 0;
    }
    return 1;
}

static cover_dec_result_t map_result(JRESULT rc, const dec_ctx_t *c) {
    if (c->stopped) return COVER_DEC_ABORTED;
    switch (rc) {
    case JDR_OK: return COVER_DEC_OK;
    case JDR_INTR: return COVER_DEC_ABORTED;
    case JDR_INP: return (c->io_error && ferror(c->f)) ? COVER_DEC_IO : COVER_DEC_CORRUPT;
    case JDR_MEM1:
    case JDR_MEM2:
    case JDR_FMT2:
    case JDR_FMT3: return COVER_DEC_UNSUPPORTED;
    case JDR_FMT1: return COVER_DEC_CORRUPT;
    case JDR_PAR: return COVER_DEC_BAD_ARGS;
    }
    return COVER_DEC_CORRUPT;
}

cover_dec_result_t cover_decode_jpeg(FILE *f, uint64_t offset, uint32_t size, uint16_t side, uint16_t *out,
                                     const cover_decode_opts_t *opts, cover_dec_info_t *info) {
    if (info) {
        memset(info, 0, sizeof *info);
        info->scale = -1;
    }
    if (!f || !out || !opts || !opts->pool || !opts->io || !opts->io_size || !side || side > COVER_MAX_SIDE)
        return COVER_DEC_BAD_ARGS;
    if (size < 4) return COVER_DEC_NOT_JPEG;
    if (size > COVER_MAX_JPEG_BYTES) return COVER_DEC_TOO_LARGE;
    if (offset > 0x7FFFFFFFu || fseek(f, (long)offset, SEEK_SET) != 0) return COVER_DEC_IO;

    dec_ctx_t c;
    memset(&c, 0, sizeof c);
    c.f = f;
    c.left = size;
    c.buf = opts->io;
    c.buf_size = opts->io_size;
    c.o = opts;
    // A JPEG starts with SOI and the next marker. TJpgDec would otherwise search the whole
    // file for an SOI byte by byte (a PNG of some megabytes).
    if (!refill(&c)) return c.stopped ? COVER_DEC_ABORTED : COVER_DEC_IO;
    if (c.buf_len < 3 || c.buf[0] != 0xFF || c.buf[1] != 0xD8 || c.buf[2] != 0xFF) return COVER_DEC_NOT_JPEG;

    JDEC jd;
    JRESULT rc = jd_prepare(&jd, jpg_in, opts->pool, COVER_JPEG_POOL, &c);
    if (rc != JDR_OK) return map_result(rc, &c);
    if (info) {
        info->width = jd.width;
        info->height = jd.height;
    }
    int s = cover_pick_scale(jd.width, jd.height, side);
    if (s < 0) return COVER_DEC_TOO_LARGE;
    if (info) info->scale = (int8_t)s;
    uint16_t sw = (uint16_t)(jd.width >> s), sh = (uint16_t)(jd.height >> s);
    uint16_t mcu_h = (uint16_t)((jd.msy * 8u) >> s);
    size_t need = cover_scaler_mem(sw, sh, side, mcu_h);
    if (!need) return COVER_DEC_TOO_LARGE;
    void *mem = core_malloc(need);
    if (!mem) return COVER_DEC_NOMEM;
    cover_dec_result_t res = COVER_DEC_BAD_ARGS;
    if (cover_scaler_init(&c.sc, mem, need, sw, sh, side, mcu_h, out)) {
        rc = jd_decomp(&jd, jpg_out, (uint8_t)s);
        if (rc == JDR_OK) cover_scaler_finish(&c.sc);
        res = map_result(rc, &c);
    }
    core_free(mem);
    return res;
}
