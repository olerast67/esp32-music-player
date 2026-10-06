// SPDX-License-Identifier: Apache-2.0
#include "cover_cache.h"

#include <stdio.h>
#include <string.h>

// ------------------------------------------------------------------ requests ----

bool cover_req_set(cover_req_t *r, const char *path, uint64_t offset, uint32_t size, uint16_t side) {
    if (!r || !path || !*path) return false;
    size_t n = strlen(path);
    if (n >= sizeof r->path) return false;
    memcpy(r->path, path, n + 1);
    r->offset = offset;
    r->size = size;
    r->side = side;
    return true;
}

bool cover_req_equal(const cover_req_t *a, const cover_req_t *b) {
    return a && b && a->offset == b->offset && a->size == b->size && a->side == b->side &&
           strcmp(a->path, b->path) == 0;
}

// ------------------------------------------------------------------ RAM LRU ----

uint32_t cover_lru_cap_for(uint16_t side, size_t budget) {
    size_t bytes = (size_t)side * side * sizeof(uint16_t);
    size_t n = bytes ? budget / bytes : 1;
    if (n < 1) n = 1;
    if (n > COVER_LRU_MAX) n = COVER_LRU_MAX;
    return (uint32_t)n;
}

void cover_lru_init(cover_lru_t *l, uint32_t cap) {
    if (!l) return;
    memset(l, 0, sizeof *l);
    if (cap < 1) cap = 1;
    if (cap > COVER_LRU_MAX) cap = COVER_LRU_MAX;
    l->cap = cap;
}

static cover_lru_entry_t *find(cover_lru_t *l, const cover_req_t *r) {
    for (uint32_t i = 0; i < l->cap; i++) {
        if (l->e[i].used && cover_req_equal(&l->e[i].req, r)) return &l->e[i];
    }
    return NULL;
}

const cover_lru_entry_t *cover_lru_get(cover_lru_t *l, const cover_req_t *r) {
    if (!l || !r) return NULL;
    cover_lru_entry_t *e = find(l, r);
    if (e) e->stamp = ++l->clock;
    return e;
}

void cover_lru_put(cover_lru_t *l, const cover_req_t *r, bool ok, uint16_t **px, size_t *px_bytes) {
    if (!l || !r || (ok && (!px || !*px || !px_bytes))) return;
    cover_lru_entry_t *e = find(l, r);
    for (uint32_t i = 0; !e && i < l->cap; i++) {
        if (!l->e[i].used) e = &l->e[i];
    }
    if (!e) {
        e = &l->e[0];
        for (uint32_t i = 1; i < l->cap; i++) {
            if ((int32_t)(l->e[i].stamp - e->stamp) < 0) e = &l->e[i];
        }
    }
    e->req = *r;
    e->used = true;
    e->ok = ok;
    e->stamp = ++l->clock;
    if (ok) {
        uint16_t *old = e->px;
        size_t old_bytes = e->px_bytes;
        e->px = *px;
        e->px_bytes = *px_bytes;
        *px = old;
        *px_bytes = old ? old_bytes : 0;
    }
}

void cover_lru_invalidate(cover_lru_t *l) {
    if (!l) return;
    for (uint32_t i = 0; i < COVER_LRU_MAX; i++) l->e[i].used = false;
}

uint16_t *cover_lru_take_buffer(cover_lru_t *l, uint32_t i) {
    if (!l || i >= COVER_LRU_MAX) return NULL;
    uint16_t *p = l->e[i].px;
    l->e[i].px = NULL;
    l->e[i].px_bytes = 0;
    l->e[i].used = false;
    return p;
}

// ------------------------------------------------------------------ card cache ----

uint32_t cover_fnv1a32(uint32_t h, const void *data, size_t len) {
    const uint8_t *p = (const uint8_t *)data;
    for (size_t i = 0; i < len; i++) h = (h ^ p[i]) * 16777619u;
    return h;
}

#define FNV_START 2166136261u
#define IO_CHUNK 4096u

size_t cover_src_key(const cover_src_t *s, char *out, size_t n) {
    if (!s || !s->path || !*s->path || !out || !n) return 0;
    int len = snprintf(out, n, "%s\n%llu %lu %lld %u", s->path, (unsigned long long)s->offset, (unsigned long)s->size,
                       (long long)s->mtime, (unsigned)s->side);
    if (len <= 0 || (size_t)len >= n || (size_t)len > COVER_KEY_MAX) {
        out[0] = '\0';
        return 0;
    }
    return (size_t)len;
}

bool cover_cache_file(const char *dir, const char *key, bool tmp, char *out, size_t n) {
    if (!dir || !key || !*key || !out || !n) return false;
    // 8.3 names: one directory entry per file, quick lookups in a folder of thousands.
    uint32_t h = cover_fnv1a32(FNV_START, key, strlen(key));
    int len = snprintf(out, n, "%s/%08lx.%s", dir, (unsigned long)h, tmp ? "tmp" : "bin");
    return len > 0 && (size_t)len < n;
}

static void wr16(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static void wr32(uint8_t *p, uint32_t v) {
    wr16(p, v);
    wr16(p + 2, v >> 16);
}

static uint32_t rd16(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8); }
static uint32_t rd32(const uint8_t *p) { return rd16(p) | (rd16(p + 2) << 16); }

// Header: magic, version, 0, side (2), key length (2), 0 (2), pixel hash (4), header hash (4)
// over bytes 0..15 and the key. Then the key (no terminator), then side * side RGB565 pixels.
static uint32_t header_hash(const uint8_t *hdr, const char *key, size_t klen) {
    return cover_fnv1a32(cover_fnv1a32(FNV_START, hdr, 16), key, klen);
}

bool cover_cache_load(const char *file, const char *key, uint16_t side, uint16_t *out, cover_io_pace_t pace,
                      void *user) {
    if (!file || !key || !out || !side) return false;
    size_t klen = strlen(key);
    if (!klen || klen > COVER_KEY_MAX) return false;
    if (pace && !pace(user, false)) return false;
    FILE *f = fopen(file, "rb");
    if (!f) return false;
    setvbuf(f, NULL, _IONBF, 0);  // chunked reads below: one card access each
    bool ok = false;
    uint8_t hdr[COVER_FILE_HEADER], extra;
    char kbuf[COVER_KEY_MAX];
    const size_t total = (size_t)side * side * sizeof(uint16_t);
    size_t done = 0;
    uint8_t *dst = (uint8_t *)out;
    uint32_t h = FNV_START;
    if (fread(hdr, 1, sizeof hdr, f) != sizeof hdr) goto out;
    if (rd32(hdr) != COVER_FILE_MAGIC || hdr[4] != COVER_FILE_VERSION || rd16(hdr + 6) != side ||
        rd16(hdr + 8) != klen)
        goto out;
    if (fread(kbuf, 1, klen, f) != klen || memcmp(kbuf, key, klen) != 0) goto out;
    if (header_hash(hdr, key, klen) != rd32(hdr + 16)) goto out;
    while (done < total) {
        if (pace && !pace(user, false)) goto out;
        size_t k = total - done < IO_CHUNK ? total - done : IO_CHUNK;
        if (fread(dst + done, 1, k, f) != k) goto out;
        h = cover_fnv1a32(h, dst + done, k);
        done += k;
    }
    ok = h == rd32(hdr + 12) && fread(&extra, 1, 1, f) == 0;  // exactly this long
out:
    fclose(f);
    return ok;
}

int cover_cache_store(const char *file, const char *key, uint16_t side, const uint16_t *px, cover_io_pace_t pace,
                      void *user) {
    if (!file || !key || !px || !side) return CORE_EINVAL;
    size_t klen = strlen(key), flen = strlen(file);
    char tmp[CORE_PATH_MAX + 8];
    if (!klen || klen > COVER_KEY_MAX || flen < 4 || flen >= sizeof tmp || strcmp(file + flen - 4, ".bin") != 0)
        return CORE_EINVAL;
    memcpy(tmp, file, flen - 4);
    memcpy(tmp + flen - 4, ".tmp", 5);

    size_t total = (size_t)side * side * sizeof(uint16_t);
    uint8_t hdr[COVER_FILE_HEADER];
    memset(hdr, 0, sizeof hdr);
    wr32(hdr, COVER_FILE_MAGIC);
    hdr[4] = COVER_FILE_VERSION;
    wr16(hdr + 6, side);
    wr16(hdr + 8, (uint32_t)klen);
    wr32(hdr + 12, cover_fnv1a32(FNV_START, px, total));
    wr32(hdr + 16, header_hash(hdr, key, klen));

    if (pace && !pace(user, true)) return CORE_EAGAIN;
    FILE *f = fopen(tmp, "wb");
    if (!f) return CORE_EIO;
    setvbuf(f, NULL, _IONBF, 0);  // every chunk reaches the card right after its pace() check
    int rc = CORE_OK;
    if (fwrite(hdr, 1, sizeof hdr, f) != sizeof hdr || fwrite(key, 1, klen, f) != klen) rc = CORE_EIO;
    const uint8_t *src = (const uint8_t *)px;
    for (size_t done = 0; rc == CORE_OK && done < total;) {
        if (pace && !pace(user, true)) {
            rc = CORE_EAGAIN;
            break;
        }
        size_t k = total - done < IO_CHUNK ? total - done : IO_CHUNK;
        if (fwrite(src + done, 1, k, f) != k) rc = CORE_EIO;
        done += k;
    }
    if (fclose(f) != 0 && rc == CORE_OK) rc = CORE_EIO;
    if (rc != CORE_OK) {
        remove(tmp);
        return rc;
    }
    remove(file);  // FAT cannot rename over an existing file (an invalid one, or a race)
    if (rename(tmp, file) != 0) {
        remove(tmp);
        return CORE_EIO;
    }
    return CORE_OK;
}
