// SPDX-License-Identifier: Apache-2.0
// Ring buffer of one readahead stream, addressed by file offset: the byte at file offset x
// lives at buf[x % cap] while start <= x < fill. The reader task appends at `fill`, the
// decoder reads at `pos`. Up to `back_keep` bytes behind pos stay in the ring, so the short
// backward seeks of decoders and tag parsers (re-reading a header) need no card access.
// Not thread-safe: the owner (readahead.c) holds its lock around every call. Portable C,
// tested on the PC (test_host/).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint8_t *buf;
    size_t cap;
    size_t back_keep;
    int64_t start;  // oldest byte kept
    int64_t fill;   // one past the newest byte (next card read starts here)
    int64_t pos;    // consumer position
} ra_ring_t;

void ra_ring_init(ra_ring_t *r, uint8_t *buf, size_t cap, size_t back_keep);
// Drop everything and continue at file offset pos (seek outside the buffered range).
void ra_ring_reset(ra_ring_t *r, int64_t pos);
// Bytes the producer may append without overwriting unread data or the back window.
size_t ra_ring_space(const ra_ring_t *r);
// Append n <= ra_ring_space() bytes (file offsets fill .. fill + n).
void ra_ring_write(ra_ring_t *r, const void *data, size_t n);
// Unread bytes from pos.
size_t ra_ring_avail(const ra_ring_t *r);
// Copy up to n unread bytes, advance pos. Returns the bytes copied.
size_t ra_ring_read(ra_ring_t *r, void *out, size_t n);
// Move pos to target if it is buffered (start <= target <= fill). Returns false otherwise
// (the caller resets the ring to target and refills from the card).
bool ra_ring_seek(ra_ring_t *r, int64_t target);
// Unread bytes relative to the capacity, 0..1000.
uint32_t ra_ring_level_permille(const ra_ring_t *r);

#ifdef __cplusplus
}
#endif
