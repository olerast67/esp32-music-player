// SPDX-License-Identifier: Apache-2.0
// Portable file operations for the web file manager (see net_fs.h).
//
// On ESP-IDF the FAT VFS provides dirent (with d_type), stat, rename and rmdir. On
// Windows (PC tests) mingw provides dirent without d_type, so types come from stat().
// Neither FAT nor Windows renames over an existing file: net_fs_replace removes the
// target first.
#include "net_fs.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>

#include <dirent.h>

#if defined(_WIN32)
#include <direct.h>
#include <io.h>
#else
#include <unistd.h>
#endif

#include "core/collate.h"
#include "net_util.h"

// Room for a full path plus one long name (FAT names reach 255 UTF-16 units).
#define NET_FS_JOIN_MAX 1024
// Paths handled by the API stay below CORE_PATH_MAX; room for a ".part"/".tmp" suffix.
#define NET_FS_PATH_MAX (CORE_PATH_MAX + 16)
// Entries read per directory level while deleting a tree (the rest in later batches).
#define NET_FS_RM_BATCH 256

int net_errno_to_err(int e) {
    switch (e) {
    case 0: return CORE_OK;
    case ENOENT: return CORE_ENOTFOUND;
    case EEXIST: return NET_EEXIST;
    case ENOTEMPTY: return NET_ENOTEMPTY;
    case ENOSPC: return NET_ENOSPC;
    case EISDIR: return NET_EISDIR;
    case ENOTDIR: return NET_ENOTDIR;
    case ENAMETOOLONG: return NET_ETOOLONG;
    case EINVAL: return CORE_EINVAL;
    case ENOMEM: return CORE_ENOMEM;
    default: return CORE_EIO;
    }
}

int net_fs_stat(const char *path, bool *is_dir, uint64_t *size) {
    struct stat st;
    if (!path || stat(path, &st) != 0) return errno == ENOENT || errno == ENOTDIR ? CORE_ENOTFOUND : CORE_EIO;
    if (is_dir) *is_dir = S_ISDIR(st.st_mode);
    if (size) *size = st.st_size > 0 ? (uint64_t)st.st_size : 0;
    return CORE_OK;
}

// ================================================================= listing ====

static bool dirlist_add(net_dirlist_t *l, const char *name, bool is_dir, uint64_t size) {
    const size_t n = strlen(name) + 1;
    if (l->count == l->cap) {
        const uint32_t cap = l->cap ? l->cap * 2 : 64;
        net_dirent_t *it = core_realloc(l->items, (size_t)cap * sizeof *it);
        if (!it) return false;
        l->items = it;
        l->cap = cap;
    }
    if (l->pool_len + n > l->pool_cap) {
        size_t cap = l->pool_cap ? l->pool_cap : 4096;
        while (cap < l->pool_len + n) cap *= 2;
        char *pool = core_realloc(l->pool, cap);
        if (!pool) return false;
        l->pool = pool;
        l->pool_cap = cap;
    }
    memcpy(l->pool + l->pool_len, name, n);
    l->items[l->count].name_off = (uint32_t)l->pool_len;
    l->items[l->count].is_dir = is_dir;
    l->items[l->count].size = size;
    l->count++;
    l->pool_len += n;
    return true;
}

int net_fs_list(const char *dir, uint32_t max_entries, bool want_size, net_dirlist_t *out) {
    if (!out) return CORE_EINVAL;
    memset(out, 0, sizeof *out);
    if (!dir) return CORE_EINVAL;
    DIR *d = opendir(dir);
    if (!d) {
        const int e = errno;
        bool is_dir = false;
        if (net_fs_stat(dir, &is_dir, NULL) == CORE_OK && !is_dir) return NET_ENOTDIR;
        return e == ENOENT ? CORE_ENOTFOUND : net_errno_to_err(e);
    }
    char *join = NULL;
    const size_t dir_len = strlen(dir);
    int r = CORE_OK;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        const char *name = de->d_name;
        if (name[0] == '.' && (name[1] == 0 || (name[1] == '.' && name[2] == 0))) continue;
        if (max_entries && out->count >= max_entries) {
            out->truncated = true;
            break;
        }
        int type = -1;  // -1 unknown, 0 file, 1 dir
#if defined(DT_DIR) && defined(DT_REG)
        if (de->d_type == DT_DIR) type = 1;
        else if (de->d_type == DT_REG) type = 0;
#endif
        uint64_t size = 0;
        if (type < 0 || (type == 0 && want_size)) {
            if (!join) {
                join = core_malloc(NET_FS_JOIN_MAX);
                if (!join) {
                    r = CORE_ENOMEM;
                    break;
                }
            }
            const size_t nl = strlen(name);
            if (dir_len + 1 + nl + 1 > NET_FS_JOIN_MAX) continue;  // unreachable through the API anyway
            memcpy(join, dir, dir_len);
            join[dir_len] = '/';
            memcpy(join + dir_len + 1, name, nl + 1);
            bool is_dir = false;
            if (net_fs_stat(join, &is_dir, &size) != CORE_OK) continue;  // vanished meanwhile
            type = is_dir ? 1 : 0;
            if (is_dir) size = 0;
        }
        if (!dirlist_add(out, name, type == 1, size)) {
            r = CORE_ENOMEM;
            break;
        }
    }
    closedir(d);
    core_free(join);
    return r;
}

static int ent_cmp(const net_dirlist_t *l, const net_dirent_t *a, const net_dirent_t *b) {
    if (a->is_dir != b->is_dir) return a->is_dir ? -1 : 1;
    return collate_cmp(l->pool + a->name_off, l->pool + b->name_off, NULL);
}

static void sift_down(net_dirlist_t *l, uint32_t start, uint32_t n) {
    net_dirent_t *it = l->items;
    uint32_t root = start;
    for (;;) {
        uint32_t child = 2 * root + 1;
        if (child >= n) return;
        if (child + 1 < n && ent_cmp(l, &it[child], &it[child + 1]) < 0) child++;
        if (ent_cmp(l, &it[root], &it[child]) >= 0) return;
        const net_dirent_t t = it[root];
        it[root] = it[child];
        it[child] = t;
        root = child;
    }
}

void net_dirlist_sort(net_dirlist_t *l) {
    // Heap sort: O(n log n), no extra memory, and names are unique so stability is moot.
    if (!l || l->count < 2) return;
    const uint32_t n = l->count;
    for (uint32_t i = n / 2; i-- > 0;) sift_down(l, i, n);
    for (uint32_t end = n - 1; end > 0; end--) {
        const net_dirent_t t = l->items[0];
        l->items[0] = l->items[end];
        l->items[end] = t;
        sift_down(l, 0, end);
    }
}

void net_dirlist_free(net_dirlist_t *l) {
    if (!l) return;
    core_free(l->items);
    core_free(l->pool);
    memset(l, 0, sizeof *l);
}

// ============================================================== mutations ====

static int do_mkdir(const char *path) {
#if defined(_WIN32)
    return _mkdir(path);
#else
    return mkdir(path, 0775);
#endif
}

int net_fs_mkdirs(const char *path, size_t keep) {
    if (!path) return CORE_EINVAL;
    const size_t len = strlen(path);
    if (len >= NET_FS_PATH_MAX) return NET_ETOOLONG;
    char buf[NET_FS_PATH_MAX];
    memcpy(buf, path, len + 1);
    for (size_t i = keep + 1; i <= len; i++) {
        if (buf[i] != '/' && buf[i] != 0) continue;
        const char saved = buf[i];
        buf[i] = 0;
        bool is_dir = false;
        const int st = net_fs_stat(buf, &is_dir, NULL);
        if (st == CORE_OK) {
            if (!is_dir) return NET_ENOTDIR;
        } else if (do_mkdir(buf) != 0) {
            const int e = errno;
            if (net_fs_stat(buf, &is_dir, NULL) != CORE_OK || !is_dir) return net_errno_to_err(e);
        }
        buf[i] = saved;
    }
    return CORE_OK;
}

int net_fs_remove_file(const char *path) {
    if (remove(path) == 0) return CORE_OK;
    return net_errno_to_err(errno);
}

int net_fs_rmdir(const char *path) {
#if defined(_WIN32)
    if (_rmdir(path) == 0) return CORE_OK;
#else
    if (rmdir(path) == 0) return CORE_OK;
#endif
    return net_errno_to_err(errno);
}

int net_fs_rename(const char *from, const char *to) {
    // POSIX rename() silently replaces an existing file; FAT refuses. Refuse everywhere.
    bool to_is_dir = false;
    if (net_fs_stat(to, &to_is_dir, NULL) == CORE_OK) return NET_EEXIST;
    if (rename(from, to) == 0) return CORE_OK;
    return net_errno_to_err(errno);
}

int net_fs_replace(const char *from, const char *to) {
    if (rename(from, to) == 0) return CORE_OK;
    bool is_dir = false;
    if (net_fs_stat(to, &is_dir, NULL) != CORE_OK) return net_errno_to_err(errno);
    if (is_dir) return NET_EISDIR;
    if (remove(to) != 0) return net_errno_to_err(errno);
    return rename(from, to) == 0 ? CORE_OK : net_errno_to_err(errno);
}

typedef struct {
    net_dirlist_t list;
    uint32_t next;
    size_t path_len;
} rm_level_t;

int net_fs_rmtree(const char *path, uint32_t max_depth) {
    bool is_dir = false;
    int r = net_fs_stat(path, &is_dir, NULL);
    if (r != CORE_OK) return r;
    if (!is_dir) return net_fs_remove_file(path);
    if (max_depth == 0) max_depth = 1;
    const size_t len = strlen(path);
    if (len >= NET_FS_JOIN_MAX) return NET_ETOOLONG;

    char *buf = core_malloc(NET_FS_JOIN_MAX);
    rm_level_t *lv = core_calloc(max_depth, sizeof *lv);
    if (!buf || !lv) {
        core_free(buf);
        core_free(lv);
        return CORE_ENOMEM;
    }
    memcpy(buf, path, len + 1);
    // Each level holds the names of one folder (read in batches, the folder handle is
    // closed before anything is deleted), so no directory stays open during deletes.
    uint32_t depth = 1;
    lv[0].path_len = len;
    r = net_fs_list(buf, NET_FS_RM_BATCH, false, &lv[0].list);
    while (r == CORE_OK && depth > 0) {
        rm_level_t *L = &lv[depth - 1];
        buf[L->path_len] = 0;
        if (L->next < L->list.count) {
            const uint32_t i = L->next++;
            const char *name = net_dirlist_name(&L->list, i);
            const size_t nl = strlen(name);
            if (L->path_len + 1 + nl + 1 > NET_FS_JOIN_MAX) {
                r = NET_ETOOLONG;
                break;
            }
            buf[L->path_len] = '/';
            memcpy(buf + L->path_len + 1, name, nl + 1);
            if (L->list.items[i].is_dir) {
                if (depth >= max_depth) {
                    r = NET_ETOODEEP;
                    break;
                }
                rm_level_t *C = &lv[depth];
                C->path_len = L->path_len + 1 + nl;
                C->next = 0;
                r = net_fs_list(buf, NET_FS_RM_BATCH, false, &C->list);
                depth++;  // freed below even on failure
            } else {
                r = net_fs_remove_file(buf);
            }
        } else if (L->list.truncated) {
            net_dirlist_free(&L->list);  // next batch: the deleted names are gone now
            L->next = 0;
            r = net_fs_list(buf, NET_FS_RM_BATCH, false, &L->list);
        } else {
            net_dirlist_free(&L->list);
            r = net_fs_rmdir(buf);
            depth--;
        }
    }
    for (uint32_t i = 0; i < max_depth; i++) net_dirlist_free(&lv[i].list);
    core_free(lv);
    core_free(buf);
    return r;
}

// ============================================================ whole files ====

static int fsync_file(FILE *f) {
    if (fflush(f) != 0) return net_errno_to_err(errno);
#if defined(_WIN32)
    return _commit(_fileno(f)) == 0 ? CORE_OK : CORE_EIO;
#else
    return fsync(fileno(f)) == 0 ? CORE_OK : net_errno_to_err(errno);
#endif
}

char *net_fs_read_all(const char *path, size_t max, size_t *len, int *err) {
    int e = CORE_OK;
    char *buf = NULL;
    size_t n = 0;
    FILE *f = path ? fopen(path, "rb") : NULL;
    if (!f) {
        e = path ? net_errno_to_err(errno) : CORE_EINVAL;
        goto out;
    }
    bool is_dir = false;
    uint64_t size = 0;
    if (net_fs_stat(path, &is_dir, &size) != CORE_OK || is_dir) {
        e = is_dir ? NET_EISDIR : CORE_EIO;
        goto out;
    }
    if (size > max) {
        e = NET_ETOOLONG;
        goto out;
    }
    buf = core_malloc((size_t)size + 1);
    if (!buf) {
        e = CORE_ENOMEM;
        goto out;
    }
    n = fread(buf, 1, (size_t)size, f);
    if (n != (size_t)size && ferror(f)) {
        e = CORE_EIO;
        goto out;
    }
    buf[n] = 0;
out:
    if (f) fclose(f);
    if (e != CORE_OK) {
        core_free(buf);
        buf = NULL;
        n = 0;
    }
    if (len) *len = n;
    if (err) *err = e;
    return buf;
}

int net_fs_write_atomic(const char *path, const void *data, size_t len) {
    char tmp[NET_FS_PATH_MAX];
    if (!path || (size_t)snprintf(tmp, sizeof tmp, "%s.tmp", path) >= sizeof tmp) return NET_ETOOLONG;
    FILE *f = fopen(tmp, "wb");
    if (!f) return net_errno_to_err(errno);
    int r = CORE_OK;
    if (len && fwrite(data, 1, len, f) != len) r = errno == ENOSPC ? NET_ENOSPC : CORE_EIO;
    if (r == CORE_OK) r = fsync_file(f);
    if (fclose(f) != 0 && r == CORE_OK) r = net_errno_to_err(errno);
    if (r == CORE_OK) r = net_fs_replace(tmp, path);
    if (r != CORE_OK) remove(tmp);
    return r;
}

int net_fs_receive(const char *dest, uint64_t total, net_read_fn rd, void *user, char *buf, size_t cap,
                   uint64_t *written) {
    if (written) *written = 0;
    if (!dest || !rd || !buf || cap == 0) return CORE_EINVAL;
    char part[NET_FS_PATH_MAX];
    if ((size_t)snprintf(part, sizeof part, "%s.part", dest) >= sizeof part) return NET_ETOOLONG;
    FILE *f = fopen(part, "wb");
    if (!f) return net_errno_to_err(errno);
    setvbuf(f, NULL, _IONBF, 0);  // full blocks go straight to the file system

    int r = CORE_OK;
    uint64_t left = total, stored = 0;
    size_t fill = 0;
    while (left > 0) {
        size_t want = cap - fill;
        if (want > left) want = (size_t)left;
        const int n = rd(user, buf + fill, want);
        if (n <= 0 || (size_t)n > want) {
            r = NET_ECLIENT;
            break;
        }
        fill += (size_t)n;
        left -= (uint64_t)n;
        if (fill == cap || left == 0) {
            errno = 0;
            if (fwrite(buf, 1, fill, f) != fill) {
                r = errno == ENOSPC ? NET_ENOSPC : CORE_EIO;
                break;
            }
            stored += fill;
            fill = 0;
        }
    }
    if (r == CORE_OK) r = fsync_file(f);
    if (fclose(f) != 0 && r == CORE_OK) r = errno == ENOSPC ? NET_ENOSPC : CORE_EIO;
    if (r == CORE_OK) r = net_fs_replace(part, dest);
    if (r != CORE_OK) {
        remove(part);
        stored = 0;
    }
    if (written) *written = stored;
    return r;
}
