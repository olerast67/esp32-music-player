// SPDX-License-Identifier: Apache-2.0
#include "ra_ring.h"

#include <string.h>

void ra_ring_init(ra_ring_t *r, uint8_t *buf, size_t cap, size_t back_keep) {
    memset(r, 0, sizeof *r);
    r->buf = buf;
    r->cap = cap;
    r->back_keep = back_keep < cap / 2 ? back_keep : cap / 2;
}

void ra_ring_reset(ra_ring_t *r, int64_t pos) {
    if (pos < 0) pos = 0;
    r->start = r->fill = r->pos = pos;
}

// First byte that must survive the next write.
static int64_t keep_from(const ra_ring_t *r) {
    int64_t k = r->pos - (int64_t)r->back_keep;
    return k > r->start ? k : r->start;
}

size_t ra_ring_space(const ra_ring_t *r) {
    if (!r->cap) return 0;
    int64_t used = r->fill - keep_from(r);
    if (used < 0) used = 0;
    return used >= (int64_t)r->cap ? 0 : r->cap - (size_t)used;
}

static void copy_in(ra_ring_t *r, int64_t off, const uint8_t *src, size_t n) {
    size_t i = (size_t)(off % (int64_t)r->cap);
    size_t first = r->cap - i < n ? r->cap - i : n;
    memcpy(r->buf + i, src, first);
    if (n > first) memcpy(r->buf, src + first, n - first);
}

static void copy_out(const ra_ring_t *r, int64_t off, uint8_t *dst, size_t n) {
    size_t i = (size_t)(off % (int64_t)r->cap);
    size_t first = r->cap - i < n ? r->cap - i : n;
    memcpy(dst, r->buf + i, first);
    if (n > first) memcpy(dst + first, r->buf, n - first);
}

void ra_ring_write(ra_ring_t *r, const void *data, size_t n) {
    size_t space = ra_ring_space(r);
    if (n > space) n = space;  // defensive: never overwrite unread data
    if (!n) return;
    copy_in(r, r->fill, (const uint8_t *)data, n);
    r->fill += (int64_t)n;
    if (r->fill - r->start > (int64_t)r->cap) r->start = r->fill - (int64_t)r->cap;
}

size_t ra_ring_avail(const ra_ring_t *r) {
    int64_t a = r->fill - r->pos;
    return a > 0 ? (size_t)a : 0;
}

size_t ra_ring_read(ra_ring_t *r, void *out, size_t n) {
    size_t a = ra_ring_avail(r);
    if (n > a) n = a;
    if (!n) return 0;
    copy_out(r, r->pos, (uint8_t *)out, n);
    r->pos += (int64_t)n;
    return n;
}

bool ra_ring_seek(ra_ring_t *r, int64_t target) {
    if (target < r->start || target > r->fill) return false;
    r->pos = target;
    return true;
}

uint32_t ra_ring_level_permille(const ra_ring_t *r) {
    if (!r->cap) return 0;
    uint64_t a = ra_ring_avail(r);
    uint64_t p = a * 1000u / r->cap;
    return p > 1000u ? 1000u : (uint32_t)p;
}
