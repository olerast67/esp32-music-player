// SPDX-License-Identifier: Apache-2.0
// Portable file operations behind the file manager of the web API: directory listing,
// mkdir -p, recursive delete, rename, atomic writes and streaming an upload into
// "<name>.part" with a rename at the end. Plain stdio/dirent, so the same code runs on
// the ESP-IDF FAT VFS and in the PC tests. Paths are file-system paths (already mapped
// and sandboxed by net_path_resolve). Big lists live in core_malloc memory (PSRAM).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "core/base.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint32_t name_off;  // offset into net_dirlist_t.pool
    bool is_dir;
    uint64_t size;      // files, when requested
} net_dirent_t;

typedef struct {
    net_dirent_t *items;
    uint32_t count;
    uint32_t cap;
    char *pool;         // NUL-terminated names
    size_t pool_len;
    size_t pool_cap;
    bool truncated;     // more entries than max_entries
} net_dirlist_t;

static inline const char *net_dirlist_name(const net_dirlist_t *l, uint32_t i) { return l->pool + l->items[i].name_off; }

// errno -> CORE_* / NET_* code.
int net_errno_to_err(int e);

// CORE_OK, CORE_ENOTFOUND or CORE_EIO.
int net_fs_stat(const char *path, bool *is_dir, uint64_t *size);

// Read a directory ("." and ".." skipped). want_size adds file sizes (one stat per file).
// CORE_ENOTFOUND, NET_ENOTDIR, CORE_ENOMEM or CORE_EIO on failure; *out is always
// initialized and must be released with net_dirlist_free().
int net_fs_list(const char *dir, uint32_t max_entries, bool want_size, net_dirlist_t *out);
// Folders first, then names in collate_cmp order.
void net_dirlist_sort(net_dirlist_t *l);
void net_dirlist_free(net_dirlist_t *l);

// Create every missing folder of path after its first keep bytes (the mount point).
// NET_ENOTDIR when a component exists as a file.
int net_fs_mkdirs(const char *path, size_t keep);
// Delete a file, or a folder with everything inside (iterative, at most max_depth levels).
int net_fs_rmtree(const char *path, uint32_t max_depth);
int net_fs_remove_file(const char *path);
int net_fs_rmdir(const char *path);
// Plain rename (fails when the target exists).
int net_fs_rename(const char *from, const char *to);
// Rename over an existing file (FAT cannot rename over a file: remove it first).
int net_fs_replace(const char *from, const char *to);

// Whole small file into a NUL-terminated core_malloc buffer. NET_ETOOLONG when larger
// than max. Returns NULL on failure with *err set.
char *net_fs_read_all(const char *path, size_t max, size_t *len, int *err);
// Write <path>.tmp, fsync, then replace path.
int net_fs_write_atomic(const char *path, const void *data, size_t len);

// Body source for net_fs_receive: returns bytes read (> 0) or <= 0 when the client is gone.
typedef int (*net_read_fn)(void *user, char *buf, size_t len);

// Stream exactly total bytes from rd into "<dest>.part" (buf/cap is the staging buffer,
// written in full-size blocks), fsync, then replace dest. On any failure the .part file
// is removed and dest is left untouched. *written receives the bytes stored.
// Errors: NET_ECLIENT (body ended early), NET_ENOSPC, CORE_ENOTFOUND (no parent), CORE_EIO.
int net_fs_receive(const char *dest, uint64_t total, net_read_fn rd, void *user, char *buf, size_t cap,
                   uint64_t *written);

#ifdef __cplusplus
}
#endif
