// SPDX-License-Identifier: Apache-2.0
// Album art caches, portable C (no ESP-IDF), tested on the PC (test_host/).
//
// RAM: a small LRU of decoded covers keyed by the exact load_cover request (track path,
// embedded picture offset and size, side), with negative entries for tracks that have no
// usable picture, so a repeated request never decodes again. Pixel buffers move in and out by
// swapping pointers (no copies, no allocation in here).
//
// Card: one file per decoded picture, <dir>/<8 hex digits>.bin, named by a hash of the
// picture's identity (the file that holds the JPEG, offset, size, modification time and the
// side). The file repeats the full identity and checksums, so a hash collision, a torn write
// or any other invalid file reads as a miss. Files are written as <name>.tmp and renamed.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/base.h"

#ifdef __cplusplus
extern "C" {
#endif

// ------------------------------------------------------------------ requests ----
typedef struct {
    char path[CORE_PATH_MAX];
    uint64_t offset;
    uint32_t size;
    uint16_t side;
} cover_req_t;

// False when path is empty or does not fit.
bool cover_req_set(cover_req_t *r, const char *path, uint64_t offset, uint32_t size, uint16_t side);
bool cover_req_equal(const cover_req_t *a, const cover_req_t *b);

// ------------------------------------------------------------------ RAM LRU ----
#define COVER_LRU_MAX 4u

typedef struct {
    cover_req_t req;
    bool used;
    bool ok;            // true: px holds req.side x req.side pixels; false: no usable picture
    uint32_t stamp;     // last use
    uint16_t *px;       // kept across reuse of the slot (may be non-NULL for a negative entry)
    size_t px_bytes;    // allocated size of px
} cover_lru_entry_t;

typedef struct {
    cover_lru_entry_t e[COVER_LRU_MAX];
    uint32_t cap;       // usable slots, 1..COVER_LRU_MAX
    uint32_t clock;
} cover_lru_t;

// Slots for pictures of side x side within budget bytes of pixels (at least 1).
uint32_t cover_lru_cap_for(uint16_t side, size_t budget);
// Empty cache with cap slots (clamped to 1..COVER_LRU_MAX). No buffers.
void cover_lru_init(cover_lru_t *l, uint32_t cap);
// The entry for r (and mark it used now), or NULL.
const cover_lru_entry_t *cover_lru_get(cover_lru_t *l, const cover_req_t *r);
// Store the result for r in its own slot, a free one or the least recently used one.
// ok: *px (side * side pixels, *px_bytes allocated) moves into the slot and *px / *px_bytes
// receive the buffer the slot held (maybe NULL) for the caller to reuse or free.
// !ok: a negative entry; *px stays with the caller.
void cover_lru_put(cover_lru_t *l, const cover_req_t *r, bool ok, uint16_t **px, size_t *px_bytes);
// Forget every entry; the buffers stay allocated in their slots.
void cover_lru_invalidate(cover_lru_t *l);
// Take the buffer of slot i out of the cache (for freeing); i < COVER_LRU_MAX.
uint16_t *cover_lru_take_buffer(cover_lru_t *l, uint32_t i);

// ------------------------------------------------------------------ card cache ----
#define COVER_FILE_MAGIC 0x63504D45u   // "EMPc" little-endian
#define COVER_FILE_VERSION 1u
#define COVER_FILE_HEADER 20u
#define COVER_KEY_MAX (CORE_PATH_MAX + 64u)

typedef struct {
    const char *path;   // the file that holds the JPEG: the track (embedded art) or cover.jpg
    uint64_t offset;
    uint32_t size;
    int64_t mtime;      // seconds; 0 when unknown
    uint16_t side;
} cover_src_t;

// Identity text stored in the cache file: "<path>\n<offset> <size> <mtime> <side>".
// Returns its length, 0 when it does not fit in n.
size_t cover_src_key(const cover_src_t *s, char *out, size_t n);
uint32_t cover_fnv1a32(uint32_t h, const void *data, size_t len);  // h = 2166136261 to start
// "<dir>/<hash>.bin" (or ".tmp"). False when it does not fit.
bool cover_cache_file(const char *dir, const char *key, bool tmp, char *out, size_t n);

// Pacing for card I/O: called before every chunk; false stops (a read gives up, a write is
// abandoned and its temporary file removed).
typedef bool (*cover_io_pace_t)(void *user, bool write);

// Read a cache file into out (side * side pixels). True only when the file is complete and
// valid for exactly this key and side.
bool cover_cache_load(const char *file, const char *key, uint16_t side, uint16_t *out, cover_io_pace_t pace,
                      void *user);
// Write px as the cache file for key and side: <file>.tmp first, then renamed over file.
// Returns CORE_OK, CORE_EAGAIN when pace() stopped it, CORE_EIO.
int cover_cache_store(const char *file, const char *key, uint16_t side, const uint16_t *px, cover_io_pace_t pace,
                      void *user);

#ifdef __cplusplus
}
#endif
