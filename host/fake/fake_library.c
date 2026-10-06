// SPDX-License-Identifier: Apache-2.0
// Fake library index, folder browsing and playlists over the demo catalogue.
// Implements core/library.h, core/fsbrowse.h and core/playlist.h for the simulator.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/base.h"
#include "fake.h"

// ===========================================================================
// Library
// ===========================================================================
#define VIEW_CACHE 6
#define VIEW_MAX 2000
#define POS_MAX 64

typedef struct {
    bool valid;
    lib_view_t view;
    lib_id_t parent;
    uint32_t n;
    uint32_t ids[VIEW_MAX];
    uint32_t stamp;
} view_cache_t;

struct library {
    bool scanning;
    view_cache_t cache[VIEW_CACHE];
    uint32_t stamp;
    struct {
        char path[CORE_PATH_MAX];
        uint32_t ms;
    } pos[POS_MAX];
    uint32_t npos;
};

static struct library s_lib;
static bool s_lib_open;

// Entity ids as the UI sees them: rotated by s_shift (fake_library_renumber), the way a
// rescan renumbers them in the real index. Views and the catalogue use internal indices.
static uint32_t s_shift;

static uint32_t ext_id(uint32_t internal, uint32_t count) { return count ? (internal + s_shift) % count : internal; }
static uint32_t int_id(lib_id_t ext, uint32_t count) {
    return (count && ext < count) ? (ext + count - s_shift % count) % count : UINT32_MAX;
}
static uint32_t artist_int(lib_id_t ext) { return int_id(ext, fake_artist_count()); }
static uint32_t album_int(lib_id_t ext) { return int_id(ext, fake_album_count()); }
static uint32_t genre_int(lib_id_t ext) { return int_id(ext, fake_genre_count()); }

static int cmp_artist(const void *a, const void *b) {
    return fake_collate(fake_artist(*(const uint32_t *)a)->name, fake_artist(*(const uint32_t *)b)->name);
}
static int cmp_genre(const void *a, const void *b) {
    return fake_collate(fake_genre(*(const uint32_t *)a)->name, fake_genre(*(const uint32_t *)b)->name);
}
static int cmp_album_title(const void *a, const void *b) {
    const fake_album_t *x = fake_album(*(const uint32_t *)a), *y = fake_album(*(const uint32_t *)b);
    int c = fake_collate(x->title, y->title);
    return c ? c : fake_collate(x->artist, y->artist);
}
static int cmp_album_year(const void *a, const void *b) {
    const fake_album_t *x = fake_album(*(const uint32_t *)a), *y = fake_album(*(const uint32_t *)b);
    if (x->year != y->year) return x->year < y->year ? -1 : 1;
    return fake_collate(x->title, y->title);
}
static int cmp_track_title(const void *a, const void *b) {
    const fake_track_t *x = fake_track(*(const uint32_t *)a), *y = fake_track(*(const uint32_t *)b);
    int c = fake_collate(x->title, y->title);
    return c ? c : (*(const uint32_t *)a < *(const uint32_t *)b ? -1 : 1);
}
static int cmp_track_recent(const void *a, const void *b) {
    const fake_track_t *x = fake_track(*(const uint32_t *)a), *y = fake_track(*(const uint32_t *)b);
    if (x->mtime != y->mtime) return x->mtime > y->mtime ? -1 : 1;
    return *(const uint32_t *)a < *(const uint32_t *)b ? -1 : 1;
}

static bool artist_has_music(uint32_t artist) {
    for (uint32_t i = 0; i < fake_album_count(); i++)
        if (fake_album(i)->artist_id == artist && !fake_album(i)->book) return true;
    return false;
}
static bool genre_has_music(uint32_t genre) {
    for (uint32_t i = 0; i < fake_album_count(); i++)
        if (fake_album(i)->genre_id == genre && !fake_album(i)->book) return true;
    return false;
}

static uint32_t build_view(lib_view_t view, lib_id_t parent, uint32_t *out) {
    uint32_t n = 0;
    switch (view) {
    case LIB_VIEW_ARTISTS:
        for (uint32_t i = 0; i < fake_artist_count() && n < VIEW_MAX; i++)
            if (artist_has_music(i)) out[n++] = i;
        qsort(out, n, sizeof *out, cmp_artist);
        break;
    case LIB_VIEW_GENRES:
        for (uint32_t i = 0; i < fake_genre_count() && n < VIEW_MAX; i++)
            if (genre_has_music(i)) out[n++] = i;
        qsort(out, n, sizeof *out, cmp_genre);
        break;
    case LIB_VIEW_ALBUMS:
        for (uint32_t i = 0; i < fake_album_count() && n < VIEW_MAX; i++)
            if (!fake_album(i)->book) out[n++] = i;
        qsort(out, n, sizeof *out, cmp_album_title);
        break;
    case LIB_VIEW_AUDIOBOOKS:
        for (uint32_t i = 0; i < fake_album_count() && n < VIEW_MAX; i++)
            if (fake_album(i)->book) out[n++] = i;
        qsort(out, n, sizeof *out, cmp_album_title);
        break;
    case LIB_VIEW_ARTIST_ALBUMS:
        for (uint32_t i = 0; i < fake_album_count() && n < VIEW_MAX; i++)
            if (fake_album(i)->artist_id == artist_int(parent)) out[n++] = i;
        qsort(out, n, sizeof *out, cmp_album_year);
        break;
    case LIB_VIEW_GENRE_ALBUMS:
        for (uint32_t i = 0; i < fake_album_count() && n < VIEW_MAX; i++)
            if (fake_album(i)->genre_id == genre_int(parent) && !fake_album(i)->book) out[n++] = i;
        qsort(out, n, sizeof *out, cmp_album_title);
        break;
    case LIB_VIEW_ALBUM_TRACKS: {
        const fake_album_t *a = fake_album(album_int(parent));
        if (!a) break;
        for (uint32_t i = 0; i < a->track_count && n < VIEW_MAX; i++) out[n++] = a->first_track + i;
        break;
    }
    case LIB_VIEW_ARTIST_TRACKS: {
        uint32_t albums[256], na = 0;
        for (uint32_t i = 0; i < fake_album_count() && na < 256; i++)
            if (fake_album(i)->artist_id == artist_int(parent)) albums[na++] = i;
        qsort(albums, na, sizeof *albums, cmp_album_year);
        for (uint32_t k = 0; k < na; k++) {
            const fake_album_t *a = fake_album(albums[k]);
            for (uint32_t i = 0; i < a->track_count && n < VIEW_MAX; i++) out[n++] = a->first_track + i;
        }
        break;
    }
    case LIB_VIEW_TRACKS:
    case LIB_VIEW_RECENT:
        for (uint32_t i = 0; i < fake_track_count() && n < VIEW_MAX; i++)
            if (!fake_album(fake_track(i)->album)->book) out[n++] = i;
        qsort(out, n, sizeof *out, view == LIB_VIEW_TRACKS ? cmp_track_title : cmp_track_recent);
        if (view == LIB_VIEW_RECENT && n > 200) n = 200;
        break;
    default:
        break;
    }
    return n;
}

static const view_cache_t *get_view(library_t *lib, lib_view_t view, lib_id_t parent) {
    view_cache_t *oldest = &lib->cache[0];
    for (int i = 0; i < VIEW_CACHE; i++) {
        view_cache_t *c = &lib->cache[i];
        if (c->valid && c->view == view && c->parent == parent) {
            c->stamp = ++lib->stamp;
            return c;
        }
        if (!c->valid || c->stamp < oldest->stamp) oldest = c;
    }
    oldest->valid = true;
    oldest->view = view;
    oldest->parent = parent;
    oldest->n = build_view(view, parent, oldest->ids);
    oldest->stamp = ++lib->stamp;
    return oldest;
}

static bool is_track_view(lib_view_t v) {
    return v == LIB_VIEW_ALBUM_TRACKS || v == LIB_VIEW_ARTIST_TRACKS || v == LIB_VIEW_TRACKS || v == LIB_VIEW_RECENT;
}

library_t *library_open(const library_config_t *cfg) {
    (void)cfg;
    fake_data_build();
    if (!s_lib_open) {
        memset(&s_lib, 0, sizeof s_lib);
        s_lib_open = true;
        // An audiobook in progress: chapter 3 at 12:34.
        const fake_album_t *book = NULL;
        for (uint32_t i = 0; i < fake_album_count(); i++)
            if (fake_album(i)->book && strcmp(fake_album(i)->title, "Мастер и Маргарита") == 0) book = fake_album(i);
        if (book && book->track_count > 2)
            library_save_position(&s_lib, fake_track(book->first_track + 2)->path, 754000);
    }
    return &s_lib;
}

void library_close(library_t *lib) { (void)lib; }

void fake_library_renumber(uint32_t shift) {
    s_shift = shift;
    for (int i = 0; i < VIEW_CACHE; i++) s_lib.cache[i].valid = false;
}

int library_scan(library_t *lib, bool full_rebuild, lib_scan_cb_t cb, void *user) {
    (void)full_rebuild;
    if (!lib) return CORE_EINVAL;
    lib->scanning = true;
    lib_scan_progress_t p;
    memset(&p, 0, sizeof p);
    p.files_total = fake_track_count();
    for (uint32_t i = 0; i < fake_track_count(); i += 100) {
        p.files_seen = i;
        p.current_path = fake_track(i)->path;
        if (cb && !cb(&p, user)) break;
    }
    for (int i = 0; i < VIEW_CACHE; i++) lib->cache[i].valid = false;
    lib->scanning = false;
    return CORE_OK;
}

bool library_is_scanning(const library_t *lib) { return lib && lib->scanning; }

uint32_t library_track_count(const library_t *lib) {
    (void)lib;
    uint32_t n = 0;
    for (uint32_t i = 0; i < fake_track_count(); i++)
        if (!fake_album(fake_track(i)->album)->book) n++;
    return n;
}

uint32_t library_view_count(library_t *lib, lib_view_t view, lib_id_t parent) {
    if (!lib) return 0;
    return get_view(lib, view, parent)->n;
}

static void fill_album(const fake_album_t *a, uint32_t id, lib_item_t *out) {
    out->id = id;
    core_strlcpy(out->title, a->title, sizeof out->title);
    core_strlcpy(out->subtitle, a->artist, sizeof out->subtitle);
    out->count = a->track_count;
    out->duration_ms = a->duration_ms;
    out->year = a->year;
    out->sort_letter = fake_index_letter(a->title);
}

int library_view_item(library_t *lib, lib_view_t view, lib_id_t parent, uint32_t index, lib_item_t *out) {
    if (!lib || !out) return CORE_EINVAL;
    const view_cache_t *c = get_view(lib, view, parent);
    if (index >= c->n) return CORE_ENOTFOUND;
    uint32_t id = c->ids[index];
    memset(out, 0, sizeof *out);
    switch (view) {
    case LIB_VIEW_ARTISTS: {
        const fake_named_t *a = fake_artist(id);
        out->id = ext_id(id, fake_artist_count());
        core_strlcpy(out->title, a->name, sizeof out->title);
        out->count = a->album_count;
        out->sort_letter = fake_index_letter(a->name);
        break;
    }
    case LIB_VIEW_GENRES: {
        const fake_named_t *g = fake_genre(id);
        out->id = ext_id(id, fake_genre_count());
        core_strlcpy(out->title, g->name, sizeof out->title);
        out->count = g->album_count;
        out->sort_letter = fake_index_letter(g->name);
        break;
    }
    default:
        if (is_track_view(view)) {
            const fake_track_t *t = fake_track(id);
            const fake_album_t *a = fake_album(t->album);
            out->id = id;
            core_strlcpy(out->title, t->title, sizeof out->title);
            core_strlcpy(out->subtitle, t->artist, sizeof out->subtitle);
            out->duration_ms = t->duration_ms;
            out->year = a->year;
            out->sort_letter = fake_index_letter(t->title);
        } else {
            fill_album(fake_album(id), ext_id(id, fake_album_count()), out);
        }
        break;
    }
    return CORE_OK;
}

uint32_t library_view_find_letter(library_t *lib, lib_view_t view, lib_id_t parent, uint32_t letter) {
    if (!lib) return 0;
    const view_cache_t *c = get_view(lib, view, parent);
    lib_item_t it;
    for (uint32_t i = 0; i < c->n; i++) {
        if (library_view_item(lib, view, parent, i, &it) == CORE_OK && it.sort_letter >= letter) return i;
    }
    return c->n;
}

uint32_t library_view_track_ids(library_t *lib, lib_view_t view, lib_id_t parent, lib_id_t *out, uint32_t max) {
    if (!lib) return 0;
    const view_cache_t *c = get_view(lib, view, parent);
    if (is_track_view(view)) {
        for (uint32_t i = 0; i < c->n && i < max && out; i++) out[i] = c->ids[i];
        return c->n;
    }
    // Album-like views expand to their tracks.
    uint32_t total = 0;
    for (uint32_t i = 0; i < c->n; i++) {
        const fake_album_t *a = fake_album(c->ids[i]);
        if (!a || view == LIB_VIEW_ARTISTS || view == LIB_VIEW_GENRES) continue;
        for (uint32_t k = 0; k < a->track_count; k++, total++)
            if (out && total < max) out[total] = a->first_track + k;
    }
    return total;
}

int library_get_track(library_t *lib, lib_id_t track_id, lib_track_t *out) {
    if (!lib || !out) return CORE_EINVAL;
    const fake_track_t *t = fake_track(track_id);
    if (!t) return CORE_ENOTFOUND;
    const fake_album_t *a = fake_album(t->album);
    memset(out, 0, sizeof *out);
    out->id = track_id;
    core_strlcpy(out->path, t->path, sizeof out->path);
    track_tags_t *g = &out->tags;
    core_strlcpy(g->title, t->title, sizeof g->title);
    core_strlcpy(g->artist, t->artist, sizeof g->artist);
    core_strlcpy(g->album, a->title, sizeof g->album);
    core_strlcpy(g->album_artist, a->artist, sizeof g->album_artist);
    core_strlcpy(g->genre, a->genre, sizeof g->genre);
    g->year = a->year;
    g->track_no = t->track_no;
    g->track_total = (uint16_t)a->track_count;
    g->disc_no = 1;
    g->disc_total = 1;
    g->duration_ms = t->duration_ms;
    g->sample_rate = a->fmt.sample_rate;
    g->bits = a->fmt.bits;
    g->channels = 2;
    g->codec = a->codec;
    g->cover_offset = a->has_cover ? 4096u : 0u;
    g->cover_size = a->has_cover ? 65536u : 0u;
    g->cover_mime = a->has_cover ? 1 : 0;
    g->is_audiobook_hint = a->book;
    out->album_id = ext_id(t->album, fake_album_count());
    out->artist_id = ext_id(a->artist_id, fake_artist_count());
    out->genre_id = ext_id(a->genre_id, fake_genre_count());
    out->file_size = (uint32_t)((uint64_t)t->duration_ms * a->kbps / 8u);
    out->mtime = t->mtime;
    return CORE_OK;
}

static uint32_t s_find_path_calls;
uint32_t fake_find_path_calls(void) { return s_find_path_calls; }

lib_id_t library_find_path(library_t *lib, const char *path) {
    (void)lib;
    s_find_path_calls++;  // on the device each lookup reads index blocks from the card
    return fake_track_by_path(path);
}

int library_save_position(library_t *lib, const char *path, uint32_t position_ms) {
    if (!lib || !path) return CORE_EINVAL;
    for (uint32_t i = 0; i < lib->npos; i++) {
        if (strcmp(lib->pos[i].path, path) == 0) {
            lib->pos[i].ms = position_ms;
            return CORE_OK;
        }
    }
    if (lib->npos >= POS_MAX) return CORE_ENOMEM;
    core_strlcpy(lib->pos[lib->npos].path, path, sizeof lib->pos[0].path);
    lib->pos[lib->npos].ms = position_ms;
    lib->npos++;
    return CORE_OK;
}

uint32_t library_load_position(library_t *lib, const char *path) {
    if (!lib || !path) return 0;
    for (uint32_t i = 0; i < lib->npos; i++)
        if (strcmp(lib->pos[i].path, path) == 0) return lib->pos[i].ms;
    return 0;
}

// ===========================================================================
// Folders
// ===========================================================================
#define EXTRA_FILES 128

static char s_extra[EXTRA_FILES][CORE_PATH_MAX];
static uint32_t s_nextra;

static const char *const k_dirs[] = {"/sdcard", "/sdcard/.player", "/sdcard/Music", "/sdcard/Audiobooks",
                                     "/sdcard/Playlists", "/sdcard/Podcasts"};

void fake_fs_add_file(const char *path) {
    for (uint32_t i = 0; i < s_nextra; i++)
        if (strcmp(s_extra[i], path) == 0) return;
    if (s_nextra < EXTRA_FILES) core_strlcpy(s_extra[s_nextra++], path, CORE_PATH_MAX);
}

struct fs_listing {
    uint32_t n;
    fs_entry_t *e;
    bool truncated;
};

static bool ext_is(const char *name, const char *ext) { return core_str_ends_with_ci(name, ext); }

static int cmp_entry(const void *a, const void *b) {
    const fs_entry_t *x = a, *y = b;
    bool dx = x->type == FS_ENTRY_DIR, dy = y->type == FS_ENTRY_DIR;
    if (dx != dy) return dx ? -1 : 1;
    return fake_collate(x->name, y->name);
}

static void consider(fs_listing_t *l, uint32_t max, const char *dir, size_t dlen, const char *path, uint32_t size) {
    if (strncmp(path, dir, dlen) != 0 || path[dlen] != '/') return;
    const char *rest = path + dlen + 1;
    if (!*rest || rest[0] == '.') return;
    const char *slash = strchr(rest, '/');
    fs_entry_t e;
    memset(&e, 0, sizeof e);
    if (slash) {
        size_t len = (size_t)(slash - rest);
        if (len >= sizeof e.name) len = sizeof e.name - 1;
        memcpy(e.name, rest, len);
        e.type = FS_ENTRY_DIR;
    } else {
        core_strlcpy(e.name, rest, sizeof e.name);
        if (ext_is(rest, ".m3u") || ext_is(rest, ".m3u8"))
            e.type = FS_ENTRY_PLAYLIST;
        else if (ext_is(rest, ".cue"))
            e.type = FS_ENTRY_CUE;
        else if (ext_is(rest, ".flac") || ext_is(rest, ".mp3") || ext_is(rest, ".ogg") || ext_is(rest, ".dsf") ||
                 ext_is(rest, ".wav"))
            e.type = FS_ENTRY_AUDIO;
        else
            return;
        e.size = size;
    }
    for (uint32_t i = 0; i < l->n; i++)
        if (l->e[i].type == e.type && strcmp(l->e[i].name, e.name) == 0) return;
    if (l->n < max)
        l->e[l->n++] = e;
    else
        l->truncated = true;
}

fs_listing_t *fs_list_dir(const char *path, uint32_t max_entries) {
    if (!path) return NULL;
    fake_data_build();
    char dir[CORE_PATH_MAX];
    core_strlcpy(dir, path, sizeof dir);
    size_t dlen = strlen(dir);
    while (dlen > 1 && dir[dlen - 1] == '/') dir[--dlen] = '\0';
    fs_listing_t *l = calloc(1, sizeof *l);
    if (!l) return NULL;
    uint32_t cap = max_entries ? max_entries : 1;
    l->e = calloc(cap, sizeof(fs_entry_t));
    if (!l->e) {
        free(l);
        return NULL;
    }
    for (uint32_t i = 0; i < fake_track_count(); i++) {
        const fake_track_t *t = fake_track(i);
        consider(l, cap, dir, dlen, t->path, (uint32_t)((uint64_t)t->duration_ms * fake_album(t->album)->kbps / 8u));
    }
    for (uint32_t i = 0; i < s_nextra; i++) consider(l, cap, dir, dlen, s_extra[i], 2048);
    for (size_t i = 0; i < sizeof k_dirs / sizeof k_dirs[0]; i++) {
        char probe[CORE_PATH_MAX];
        snprintf(probe, sizeof probe, "%s/", k_dirs[i]);
        consider(l, cap, dir, dlen, probe, 0);  // makes empty known folders visible
    }
    bool known = l->n > 0;
    for (size_t i = 0; i < sizeof k_dirs / sizeof k_dirs[0]; i++)
        if (strcmp(dir, k_dirs[i]) == 0) known = true;
    if (!known) {
        fs_listing_free(l);
        return NULL;
    }
    qsort(l->e, l->n, sizeof(fs_entry_t), cmp_entry);
    return l;
}

uint32_t fs_listing_count(const fs_listing_t *l) { return l ? l->n : 0; }

bool fs_listing_truncated(const fs_listing_t *l) { return l && l->truncated; }

const fs_entry_t *fs_listing_get(const fs_listing_t *l, uint32_t index) {
    return (l && index < l->n) ? &l->e[index] : NULL;
}

uint32_t fs_listing_find_letter(const fs_listing_t *l, uint32_t letter) {
    if (!l) return 0;
    for (uint32_t i = 0; i < l->n; i++)
        if (fake_index_letter(l->e[i].name) >= letter) return i;
    return l->n;
}

uint32_t fs_listing_audio_paths(const fs_listing_t *l, const char *dir, char (*out)[CORE_PATH_MAX], uint32_t max) {
    uint32_t n = 0;
    if (!l) return 0;
    for (uint32_t i = 0; i < l->n; i++) {
        if (l->e[i].type != FS_ENTRY_AUDIO) continue;
        if (n < max && out) core_path_join(out[n], CORE_PATH_MAX, dir, l->e[i].name);
        n++;
    }
    return n;
}

void fs_listing_free(fs_listing_t *l) {
    if (!l) return;
    free(l->e);
    free(l);
}

// ===========================================================================
// Playlists
// ===========================================================================
#define STORE_MAX 32

struct playlist {
    uint32_t n, cap;
    playlist_entry_t *e;
};

static struct {
    char path[CORE_PATH_MAX];
    playlist_t *pl;
} s_store[STORE_MAX];
static uint32_t s_nstore;

playlist_t *playlist_new(void) { return calloc(1, sizeof(playlist_t)); }

int playlist_add(playlist_t *p, const playlist_entry_t *e) {
    if (!p || !e) return CORE_EINVAL;
    if (p->n == p->cap) {
        uint32_t cap = p->cap ? p->cap * 2 : 16;
        playlist_entry_t *ne = realloc(p->e, cap * sizeof *ne);
        if (!ne) return CORE_ENOMEM;
        p->e = ne;
        p->cap = cap;
    }
    p->e[p->n++] = *e;
    return CORE_OK;
}

uint32_t playlist_count(const playlist_t *p) { return p ? p->n : 0; }

const playlist_entry_t *playlist_get(const playlist_t *p, uint32_t index) {
    return (p && index < p->n) ? &p->e[index] : NULL;
}

void playlist_free(playlist_t *p) {
    if (!p) return;
    free(p->e);
    free(p);
}

static playlist_t *copy_of(const playlist_t *src) {
    playlist_t *p = playlist_new();
    if (!p) return NULL;
    for (uint32_t i = 0; i < src->n; i++) playlist_add(p, &src->e[i]);
    return p;
}

static void add_track(playlist_t *p, uint32_t id) {
    const fake_track_t *t = fake_track(id);
    if (!t) return;
    playlist_entry_t e;
    memset(&e, 0, sizeof e);
    core_strlcpy(e.path, t->path, sizeof e.path);
    core_strlcpy(e.title, t->title, sizeof e.title);
    core_strlcpy(e.artist, t->artist, sizeof e.artist);
    playlist_add(p, &e);
}

int playlist_save_m3u8(const playlist_t *p, const char *path) {
    if (!p || !path) return CORE_EINVAL;
    for (uint32_t i = 0; i < s_nstore; i++) {
        if (strcmp(s_store[i].path, path) == 0) {
            playlist_t *c = copy_of(p);
            if (!c) return CORE_ENOMEM;
            playlist_free(s_store[i].pl);
            s_store[i].pl = c;
            return CORE_OK;
        }
    }
    if (s_nstore >= STORE_MAX) return CORE_ENOMEM;
    s_store[s_nstore].pl = copy_of(p);
    if (!s_store[s_nstore].pl) return CORE_ENOMEM;
    core_strlcpy(s_store[s_nstore].path, path, sizeof s_store[0].path);
    s_nstore++;
    fake_fs_add_file(path);
    return CORE_OK;
}

playlist_t *playlist_load_m3u(const char *path) {
    if (!path) return NULL;
    for (uint32_t i = 0; i < s_nstore; i++)
        if (strcmp(s_store[i].path, path) == 0) return copy_of(s_store[i].pl);
    return NULL;
}

playlist_t *playlist_load_cue(const char *path) {
    if (!path || !core_str_ends_with_ci(path, ".cue")) return NULL;
    for (uint32_t i = 0; i < s_nextra; i++) {
        if (strcmp(s_extra[i], path) != 0) continue;
        // Virtual tracks of one image file next to the sheet.
        playlist_t *p = playlist_new();
        if (!p) return NULL;
        static const char *const names[] = {"So What", "Freddie Freeloader", "Blue in Green", "All Blues",
                                            "Flamenco Sketches"};
        static const uint32_t starts[] = {0, 562000, 1148000, 1485000, 2175000};
        char dir[CORE_PATH_MAX];
        core_path_dirname(path, dir, sizeof dir);
        for (uint32_t k = 0; k < 5; k++) {
            playlist_entry_t e;
            memset(&e, 0, sizeof e);
            core_path_join(e.path, sizeof e.path, dir, "Kind of Blue.dsf");
            core_strlcpy(e.title, names[k], sizeof e.title);
            core_strlcpy(e.artist, "Miles Davis", sizeof e.artist);
            e.start_ms = starts[k];
            e.end_ms = k + 1 < 5 ? starts[k + 1] : 0;
            playlist_add(p, &e);
        }
        return p;
    }
    return NULL;
}

// Demo playlists on the card and in the state folder.
void fake_playlists_seed(void) {
    static bool done;
    if (done) return;
    done = true;
    playlist_t *p = playlist_new();
    uint32_t n = fake_track_count();
    for (uint32_t i = 0; i < 15 && n; i++) add_track(p, (i * 97u + 13u) % n);
    playlist_save_m3u8(p, "/sdcard/Playlists/Дорога.m3u8");
    playlist_free(p);
    p = playlist_new();
    for (uint32_t i = 0; i < 12 && n; i++) add_track(p, (i * 61u + 5u) % n);
    playlist_save_m3u8(p, "/sdcard/Playlists/Workout.m3u");
    playlist_free(p);
    p = playlist_new();
    for (uint32_t i = 0; i < 20 && n; i++) add_track(p, (i * 29u + 40u) % n);
    playlist_save_m3u8(p, "/sdcard/Лучшее 90-х.m3u8");
    playlist_free(p);
    p = playlist_new();
    for (uint32_t i = 0; i < 8 && n; i++) add_track(p, (i * 43u + 7u) % n);
    playlist_save_m3u8(p, "/sdcard/.player/favorites.m3u8");
    playlist_free(p);
    p = playlist_new();
    for (uint32_t i = 0; i < 6 && n; i++) add_track(p, (i * 17u + 300u) % n);
    playlist_save_m3u8(p, "/sdcard/.player/Вечер.m3u8");
    playlist_free(p);
    fake_fs_add_file("/sdcard/Music/Miles Davis/1959 - Kind of Blue/Kind of Blue.cue");
}
