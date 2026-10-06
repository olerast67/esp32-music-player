// SPDX-License-Identifier: Apache-2.0
// Library views: artists -> albums -> tracks, all albums, all tracks, genres, recently
// added and audiobooks. Rows come straight from the index (library_view_item) for the
// visible window only. Sorted views support jump-to-letter (Prev/Next and fast
// rotation shows the big letter).
//
// Ids are valid for one library snapshot. A screen keeps the path of one track of its
// parent (artist, album, genre) and finds the parent again through it after a scan or a
// card change; covered screens re-read their counts before they are shown again.
#include <stdlib.h>

#include "ui_priv.h"

#define ALBUM_SUM_MAX 400  // tracks summed for the album header (duration)
#define RESELECT_SCAN 256   // rows compared to find the selected title again after a rescan
#define NAME_SCAN_MAX 5000  // artists or genres compared by name when the anchor track is gone

enum { HDR_NONE = 0, HDR_PLAY_ALL, HDR_SHUFFLE, HDR_ARTIST_TRACKS, HDR_CONTINUE };

typedef struct {
    ui_lib_arg_t a;
    uint8_t hdr[3];
    uint32_t header;
    uint32_t data_count;
    bool letters;
    bool icons;
    uint32_t album_ms;       // ALBUM_TRACKS: total duration
    lib_id_t resume_track;   // book: track with the latest saved position
    uint32_t resume_index;
    uint32_t resume_pos_ms;
    // Survival across library snapshots.
    uint32_t gen;                   // library generation of a.parent and the counts
    bool stale;                     // counts must be re-read before the list is used
    bool gone;                      // the parent no longer exists: the screen is removed
    char anchor[CORE_PATH_MAX];     // a track of the parent (views with a parent)
    bool sel_valid;                 // sel_title/sel_letter describe the selected data row
    uint8_t sel_hdr;                // selected header row kind (HDR_NONE: a data row)
    uint32_t sel_letter;
    char sel_title[TAG_TEXT_MAX];
    ui_title_t title;
    ui_list_t list;
    lv_obj_t *empty;
} lib_st_t;

static bool view_is_tracks(lib_view_t v) {
    return v == LIB_VIEW_ALBUM_TRACKS || v == LIB_VIEW_ARTIST_TRACKS || v == LIB_VIEW_TRACKS || v == LIB_VIEW_RECENT;
}

static bool view_sorted(lib_view_t v) {
    return v == LIB_VIEW_ARTISTS || v == LIB_VIEW_ALBUMS || v == LIB_VIEW_TRACKS || v == LIB_VIEW_GENRES;
}

static bool get_item(lib_st_t *st, uint32_t data_index, lib_item_t *it) {
    library_t *lib = ui_library();
    memset(it, 0, sizeof *it);
    it->id = LIB_ID_NONE;
    if (!lib || data_index >= st->data_count) return false;
    return library_view_item(lib, st->a.view, st->a.parent, data_index, it) == CORE_OK;
}

// ---------------------------------------------------------------------------
// Queue helpers
// ---------------------------------------------------------------------------
void ui_enqueue_ids(const lib_id_t *ids, uint32_t n, bool play_next) {
    player_t *p = ui_player();
    if (!p || !ids || n == 0) return;
    const uint32_t chunk = 64;
    queue_item_t *items = core_calloc(chunk, sizeof(queue_item_t));
    if (!items) return;
    // "Play next" inserts in front: feed chunks from the end so the order is kept.
    if (play_next) {
        uint32_t end = n;
        while (end > 0) {
            uint32_t start = end > chunk ? end - chunk : 0;
            for (uint32_t i = start; i < end; i++) {
                memset(&items[i - start], 0, sizeof(queue_item_t));
                items[i - start].track_id = ids[i];
            }
            player_cmd_enqueue(p, items, end - start, true);
            end = start;
        }
    } else {
        for (uint32_t off = 0; off < n; off += chunk) {
            uint32_t m = n - off < chunk ? n - off : chunk;
            for (uint32_t i = 0; i < m; i++) {
                memset(&items[i], 0, sizeof(queue_item_t));
                items[i].track_id = ids[off + i];
            }
            player_cmd_enqueue(p, items, m, false);
        }
    }
    core_free(items);
    ui_toast(tr(play_next ? TR_WILL_PLAY_NEXT : TR_ADDED_TO_QUEUE));
}

// Track ids of a track view, at most PLAYER_QUEUE_MAX. A longer view gives the window
// around center (*first_out = the view index of ids[0]), or with sample a random pick
// over the whole view. The whole view is read first (4 bytes per track, PSRAM).
static lib_id_t *view_ids(lib_view_t view, lib_id_t parent, uint32_t center, bool sample, uint32_t *n_out,
                          uint32_t *first_out) {
    *n_out = 0;
    if (first_out) *first_out = 0;
    library_t *lib = ui_library();
    if (!lib) return NULL;
    uint32_t total = library_view_count(lib, view, parent);  // callers pass track views only
    if (total == 0) return NULL;
    uint32_t cap = total;
    lib_id_t *ids = core_malloc(cap * sizeof(lib_id_t));
    if (!ids && total > PLAYER_QUEUE_MAX) {  // no room for the whole view: its head only
        cap = PLAYER_QUEUE_MAX;
        ids = core_malloc(cap * sizeof(lib_id_t));
    }
    if (!ids) return NULL;
    uint32_t got = library_view_track_ids(lib, view, parent, ids, cap);
    uint32_t n = got < cap ? got : cap;
    if (n > PLAYER_QUEUE_MAX) {
        if (sample) {
            ui_sample_ids(ids, n, PLAYER_QUEUE_MAX, (ui_now() * 2654435761u) ^ center);
        } else {
            uint32_t first = ui_window_start(n, center, PLAYER_QUEUE_MAX);
            memmove(ids, ids + first, PLAYER_QUEUE_MAX * sizeof(lib_id_t));
            if (first_out) *first_out = first;
        }
        n = PLAYER_QUEUE_MAX;
    }
    *n_out = n;
    return ids;
}

// ---------------------------------------------------------------------------
// Context sheet for tracks, albums, artists
// ---------------------------------------------------------------------------
enum { ACT_PLAY = 1, ACT_NEXT, ACT_QUEUE, ACT_PLAYLIST, ACT_ARTIST, ACT_ALBUM, ACT_SHUFFLE };

static struct {
    lib_view_t view;
    lib_id_t parent, track, artist, album;
    uint32_t gen;  // library generation of these ids
    char artist_name[TAG_TEXT_MAX];
} s_ctx;

static void open_artist(lib_id_t artist, const char *name) {
    if (!ui_library() || artist == LIB_ID_NONE) return;
    ui_open_library(LIB_VIEW_ARTIST_ALBUMS, artist, name && name[0] ? name : tr(TR_UNKNOWN_ARTIST), LIB_ID_NONE);
}

// Album artist of a track, falling back to the track artist.
static const char *artist_of(const lib_track_t *t) {
    return t->tags.album_artist[0] ? t->tags.album_artist : t->tags.artist;
}

static void open_album_of_track(lib_id_t track) {
    library_t *lib = ui_library();
    lib_track_t *t = core_malloc(sizeof *t);
    if (!lib || !t) {
        core_free(t);
        return;
    }
    if (library_get_track(lib, track, t) == CORE_OK && t->album_id != LIB_ID_NONE)
        ui_open_library(LIB_VIEW_ALBUM_TRACKS, t->album_id, t->tags.album[0] ? t->tags.album : tr(TR_UNKNOWN_ALBUM),
                        track);
    core_free(t);
}

static void ctx_cb(void *user, int id, ui_sheet_item_t *item) {
    (void)user;
    (void)item;
    if (s_ctx.gen != ui_library_gen()) {
        // A scan finished while the sheet was open: its ids now name other music.
        ui_toast(tr(TR_SCAN_DONE));
        return;
    }
    uint32_t n = 0;
    lib_id_t *ids = NULL;
    lib_id_t single = s_ctx.track;
    if (id == ACT_PLAY || id == ACT_NEXT || id == ACT_QUEUE || id == ACT_SHUFFLE) {
        if (single != LIB_ID_NONE) {
            ids = &single;
            n = 1;
        } else {
            ids = view_ids(s_ctx.view, s_ctx.parent, 0, id == ACT_SHUFFLE, &n, NULL);
        }
    }
    switch (id) {
    case ACT_PLAY:
    case ACT_SHUFFLE:
        if (n) ui_play_ids(ids, n, 0, id == ACT_SHUFFLE);
        break;
    case ACT_NEXT:
    case ACT_QUEUE:
        if (n) ui_enqueue_ids(ids, n, id == ACT_NEXT);
        break;
    case ACT_PLAYLIST: {
        library_t *lib = ui_library();
        lib_track_t *t = core_malloc(sizeof *t);
        if (lib && t && library_get_track(lib, single, t) == CORE_OK)
            ui_playlist_pick_and_add(t->path, t->tags.title, t->tags.artist);
        core_free(t);
        break;
    }
    case ACT_ARTIST:
        open_artist(s_ctx.artist, s_ctx.artist_name);
        break;
    case ACT_ALBUM:
        if (s_ctx.track != LIB_ID_NONE) open_album_of_track(s_ctx.track);
        break;
    default:
        break;
    }
    if (ids && ids != &single) core_free(ids);
}

void ui_track_actions_sheet(const char *title, lib_view_t view, lib_id_t parent, lib_id_t single_track,
                            lib_id_t artist_id, const char *artist_name, lib_id_t album_id) {
    s_ctx.view = view;
    s_ctx.parent = parent;
    s_ctx.track = single_track;
    s_ctx.artist = artist_id;
    s_ctx.album = album_id;
    s_ctx.gen = ui_library_gen();
    core_strlcpy(s_ctx.artist_name, artist_name ? artist_name : "", sizeof s_ctx.artist_name);
    ui_sheet_item_t items[7];
    memset(items, 0, sizeof items);
    uint32_t n = 0;
#define ADD(ic, t, i)                                                        \
    do {                                                                     \
        items[n].icon = ic;                                                  \
        core_strlcpy(items[n].text, tr(t), sizeof items[n].text);            \
        items[n].id = i;                                                     \
        n++;                                                                 \
    } while (0)
    ADD(ICON_PLAY, TR_PLAY, ACT_PLAY);
    if (single_track == LIB_ID_NONE) ADD(ICON_SHUFFLE, TR_SHUFFLE, ACT_SHUFFLE);
    ADD(ICON_ARROW_RIGHT, TR_PLAY_NEXT, ACT_NEXT);
    ADD(ICON_LIST_OL, TR_ADD_TO_QUEUE, ACT_QUEUE);
    if (single_track != LIB_ID_NONE) ADD(ICON_PLUS, TR_ADD_TO_PLAYLIST, ACT_PLAYLIST);
    if (artist_id != LIB_ID_NONE) ADD(ICON_USER, TR_GO_TO_ARTIST, ACT_ARTIST);
    if (album_id != LIB_ID_NONE && single_track != LIB_ID_NONE) ADD(ICON_DISC, TR_GO_TO_ALBUM, ACT_ALBUM);
#undef ADD
    ui_sheet_open(title, items, n, 0, ctx_cb, NULL);
}

// ---------------------------------------------------------------------------
// Screen
// ---------------------------------------------------------------------------
static void compute_header(lib_st_t *st) {
    memset(st->hdr, 0, sizeof st->hdr);
    st->header = 0;
    switch (st->a.view) {
    case LIB_VIEW_ARTIST_ALBUMS:
        st->hdr[st->header++] = HDR_ARTIST_TRACKS;
        st->hdr[st->header++] = HDR_SHUFFLE;
        break;
    case LIB_VIEW_ALBUM_TRACKS:
        if (st->a.book && st->resume_track != LIB_ID_NONE) st->hdr[st->header++] = HDR_CONTINUE;
        st->hdr[st->header++] = HDR_PLAY_ALL;
        if (!st->a.book) st->hdr[st->header++] = HDR_SHUFFLE;
        break;
    case LIB_VIEW_ARTIST_TRACKS:
        st->hdr[st->header++] = HDR_PLAY_ALL;
        st->hdr[st->header++] = HDR_SHUFFLE;
        break;
    default:
        break;
    }
}

// Audiobooks: the chapter with a saved position that comes last in the book.
static void find_resume(lib_st_t *st) {
    st->resume_track = LIB_ID_NONE;
    st->resume_pos_ms = 0;
    library_t *lib = ui_library();
    if (!st->a.book || !lib) return;
    lib_track_t *t = core_malloc(sizeof *t);
    if (!t) return;
    uint32_t n = st->data_count < ALBUM_SUM_MAX ? st->data_count : ALBUM_SUM_MAX;
    for (uint32_t i = 0; i < n; i++) {
        lib_item_t it;
        if (!get_item(st, i, &it)) continue;
        if (library_get_track(lib, it.id, t) != CORE_OK) continue;
        uint32_t pos = library_load_position(lib, t->path);
        if (pos > 0) {
            st->resume_track = it.id;
            st->resume_index = i;
            st->resume_pos_ms = pos;
        }
    }
    core_free(t);
}

static void recount(lib_st_t *st) {
    library_t *lib = ui_library();
    st->data_count = lib ? library_view_count(lib, st->a.view, st->a.parent) : 0;
    st->album_ms = 0;
    if (st->a.view == LIB_VIEW_ALBUM_TRACKS) {
        uint32_t n = st->data_count < ALBUM_SUM_MAX ? st->data_count : ALBUM_SUM_MAX;
        for (uint32_t i = 0; i < n; i++) {
            lib_item_t it;
            if (get_item(st, i, &it)) st->album_ms += it.duration_ms;
        }
        find_resume(st);
    }
    compute_header(st);
}

// ---------------------------------------------------------------------------
// Library snapshots: parents by path, selection by title
// ---------------------------------------------------------------------------
static bool view_has_parent(lib_view_t v) {
    return v == LIB_VIEW_ARTIST_ALBUMS || v == LIB_VIEW_ALBUM_TRACKS || v == LIB_VIEW_ARTIST_TRACKS ||
           v == LIB_VIEW_GENRE_ALBUMS;
}

// Remember the selected row by what it shows: its index and id change with the snapshot.
static void remember_sel(lib_st_t *st) {
    st->sel_valid = false;
    st->sel_hdr = st->list.sel < st->header ? st->hdr[st->list.sel] : HDR_NONE;
    lib_item_t it;
    if (st->sel_hdr != HDR_NONE || !get_item(st, st->list.sel - st->header, &it)) return;
    core_strlcpy(st->sel_title, it.title, sizeof st->sel_title);
    st->sel_letter = it.sort_letter;
    st->sel_valid = true;
}

// After a recount: select the remembered row again (same header kind, or the same title
// near its letter), else stay at the same data position.
static void reselect(lib_st_t *st, uint32_t old_data_index) {
    if (st->sel_hdr != HDR_NONE) {
        st->list.sel = 0;
        for (uint32_t i = 0; i < st->header; i++)
            if (st->hdr[i] == st->sel_hdr) st->list.sel = i;
        return;
    }
    library_t *lib = ui_library();
    if (st->sel_valid && lib && st->data_count) {
        uint32_t from = st->letters ? library_view_find_letter(lib, st->a.view, st->a.parent, st->sel_letter) : 0;
        uint32_t to = from + RESELECT_SCAN < st->data_count ? from + RESELECT_SCAN : st->data_count;
        for (uint32_t i = from; i < to; i++) {
            lib_item_t it;
            if (!get_item(st, i, &it)) continue;
            if (st->letters && it.sort_letter != st->sel_letter) break;
            if (strcmp(it.title, st->sel_title) == 0) {
                st->list.sel = st->header + i;
                return;
            }
        }
    }
    if (old_data_index != UINT32_MAX) st->list.sel = st->header + old_data_index;  // clamped by the list
}

// Path of one track of the parent: paths survive a rescan, ids do not.
static void capture_anchor(lib_st_t *st) {
    st->anchor[0] = '\0';
    library_t *lib = ui_library();
    if (!lib || !view_has_parent(st->a.view) || st->a.parent == LIB_ID_NONE) return;
    lib_track_t *t = core_malloc(sizeof *t);
    if (!t) return;
    lib_item_t it;
    if (st->a.view == LIB_VIEW_GENRE_ALBUMS) {
        // A track with this genre from the first album of the list (albums may mix genres);
        // only its first tracks are tried.
        if (library_view_item(lib, LIB_VIEW_GENRE_ALBUMS, st->a.parent, 0, &it) == CORE_OK) {
            lib_id_t album = it.id;
            for (uint32_t i = 0; i < 64; i++) {
                if (library_view_item(lib, LIB_VIEW_ALBUM_TRACKS, album, i, &it) != CORE_OK) break;
                if (library_get_track(lib, it.id, t) == CORE_OK && t->genre_id == st->a.parent) {
                    core_strlcpy(st->anchor, t->path, sizeof st->anchor);
                    break;
                }
            }
        }
    } else {
        lib_view_t tv = st->a.view == LIB_VIEW_ALBUM_TRACKS ? LIB_VIEW_ALBUM_TRACKS : LIB_VIEW_ARTIST_TRACKS;
        if (library_view_item(lib, tv, st->a.parent, 0, &it) == CORE_OK && library_get_track(lib, it.id, t) == CORE_OK)
            core_strlcpy(st->anchor, t->path, sizeof st->anchor);
    }
    core_free(t);
}

// The parent id in the current snapshot, LIB_ID_NONE when it is gone.
static lib_id_t resolve_parent(lib_st_t *st, library_t *lib) {
    lib_id_t parent = LIB_ID_NONE;
    lib_id_t tid = st->anchor[0] ? library_find_path(lib, st->anchor) : LIB_ID_NONE;
    lib_track_t *t = tid != LIB_ID_NONE ? core_malloc(sizeof *t) : NULL;
    if (t && library_get_track(lib, tid, t) == CORE_OK) {
        if (st->a.view == LIB_VIEW_ALBUM_TRACKS)
            parent = t->album_id;
        else if (st->a.view == LIB_VIEW_GENRE_ALBUMS)
            parent = t->genre_id;
        else
            parent = t->artist_id;
    }
    core_free(t);
    if (parent != LIB_ID_NONE && library_view_count(lib, st->a.view, parent) > 0) return parent;
    // The anchor track is gone. Artist and genre names are unique: find the name again.
    if (st->a.view == LIB_VIEW_ALBUM_TRACKS) return LIB_ID_NONE;
    bool genre = st->a.view == LIB_VIEW_GENRE_ALBUMS;
    lib_view_t list = genre ? LIB_VIEW_GENRES : LIB_VIEW_ARTISTS;
    const char *unknown = tr(genre ? TR_UNKNOWN_GENRE : TR_UNKNOWN_ARTIST);
    uint32_t n = library_view_count(lib, list, LIB_ID_NONE);
    if (n > NAME_SCAN_MAX) n = NAME_SCAN_MAX;
    for (uint32_t i = 0; i < n; i++) {
        lib_item_t it;
        if (library_view_item(lib, list, LIB_ID_NONE, i, &it) != CORE_OK) continue;
        if (strcmp(it.title[0] ? it.title : unknown, st->a.title) == 0) return it.id;
    }
    return LIB_ID_NONE;
}

// Re-read the counts (after a new snapshot) and keep the selection on the same row.
static void refresh_counts(lib_st_t *st) {
    uint32_t old_data_index = st->list.sel >= st->header ? st->list.sel - st->header : UINT32_MAX;
    recount(st);
    st->stale = false;
    st->list.count = st->header + st->data_count;
    reselect(st, old_data_index);
    remember_sel(st);
}

static void header_row(lib_st_t *st, uint8_t kind, ui_row_t *row) {
    row->flags = UI_ROWF_ACCENT_TEXT;
    switch (kind) {
    case HDR_PLAY_ALL:
        row->icon = ICON_PLAY;
        core_strlcpy(row->text, tr(TR_PLAY_ALL), sizeof row->text);
        if (st->a.view == LIB_VIEW_ALBUM_TRACKS && st->data_count) {
            char c[32], d[32];
            tr_count(st->a.book ? TR_CHAPTERS_FMT : TR_TRACKS_FMT, st->data_count, c, sizeof c);
            tr_duration_words(st->album_ms / 1000u, d, sizeof d);
            snprintf(row->value, sizeof row->value, "%s " UI_MIDDOT " %s", c, d);
        } else if (st->data_count) {
            tr_count(TR_TRACKS_FMT, st->data_count, row->value, sizeof row->value);
        }
        break;
    case HDR_SHUFFLE:
        row->icon = ICON_SHUFFLE;
        core_strlcpy(row->text, tr(TR_SHUFFLE), sizeof row->text);
        break;
    case HDR_ARTIST_TRACKS: {
        row->icon = ICON_MUSIC;
        core_strlcpy(row->text, tr(TR_ALL_TRACKS), sizeof row->text);
        library_t *lib = ui_library();
        uint32_t n = lib ? library_view_count(lib, LIB_VIEW_ARTIST_TRACKS, st->a.parent) : 0;
        if (n) tr_number(n, row->value, sizeof row->value);
        row->kind = UI_ROW_SUBMENU;
        break;
    }
    case HDR_CONTINUE: {
        row->icon = ICON_BOOKMARK;
        core_strlcpy(row->text, tr(TR_CONTINUE), sizeof row->text);
        char pos[24];
        tr_duration(st->resume_pos_ms, pos, sizeof pos);
        snprintf(row->value, sizeof row->value, "%u " UI_MIDDOT " %s", (unsigned)(st->resume_index + 1), pos);
        break;
    }
    default:
        break;
    }
}

static void lib_fill(void *user, uint32_t index, ui_row_t *row) {
    lib_st_t *st = user;
    if (index < st->header) {
        header_row(st, st->hdr[index], row);
        return;
    }
    uint32_t di = index - st->header;
    lib_item_t it;
    if (!get_item(st, di, &it)) {
        core_strlcpy(row->text, "…", sizeof row->text);
        row->flags |= UI_ROWF_DIM;
        return;
    }
    row->letter = it.sort_letter;
    const char *title = it.title;
    const player_status_t *ps = ui_status();
    switch (st->a.view) {
    case LIB_VIEW_ARTISTS:
        if (!title[0]) title = tr(TR_UNKNOWN_ARTIST);
        tr_count(TR_ALBUMS_FMT, it.count, row->value, sizeof row->value);
        row->kind = UI_ROW_PLAIN;
        break;
    case LIB_VIEW_GENRES:
        if (!title[0]) title = tr(TR_UNKNOWN_GENRE);
        tr_count(TR_ALBUMS_FMT, it.count, row->value, sizeof row->value);
        break;
    case LIB_VIEW_ALBUMS:
    case LIB_VIEW_GENRE_ALBUMS:
        if (!title[0]) title = tr(TR_UNKNOWN_ALBUM);
        core_strlcpy(row->value, it.subtitle, sizeof row->value);
        break;
    case LIB_VIEW_AUDIOBOOKS:
        if (!title[0]) title = tr(TR_UNKNOWN_ALBUM);
        core_strlcpy(row->value, it.subtitle, sizeof row->value);
        break;
    case LIB_VIEW_ARTIST_ALBUMS:
        if (!title[0]) title = tr(TR_UNKNOWN_ALBUM);
        row->icon = ICON_DISC;
        if (it.year)
            snprintf(row->value, sizeof row->value, "%u", (unsigned)it.year);
        else
            tr_count(TR_TRACKS_FMT, it.count, row->value, sizeof row->value);
        break;
    case LIB_VIEW_ALBUM_TRACKS:
    case LIB_VIEW_ARTIST_TRACKS:
        if (!title[0]) title = tr(TR_UNKNOWN_TITLE);
        snprintf(row->lead, sizeof row->lead, "%u", (unsigned)(di + 1));
        tr_duration(it.duration_ms, row->value, sizeof row->value);
        if (st->a.book && st->resume_track == it.id && st->resume_pos_ms) {
            char pos[16], dur[16];
            tr_duration(st->resume_pos_ms, pos, sizeof pos);
            tr_duration(it.duration_ms, dur, sizeof dur);
            snprintf(row->value, sizeof row->value, "%s / %s", pos, dur);
        }
        break;
    case LIB_VIEW_TRACKS:
    case LIB_VIEW_RECENT:
        if (!title[0]) title = tr(TR_UNKNOWN_TITLE);
        core_strlcpy(row->value, it.subtitle, sizeof row->value);
        break;
    default:
        break;
    }
    core_strlcpy(row->text, title, sizeof row->text);
    if (view_is_tracks(st->a.view) && ps->queue_length && it.id == ps->track_id && it.id != LIB_ID_NONE) {
        row->flags |= UI_ROWF_MARK;
        if (st->icons) {
            row->icon = ps->state == PLAYER_PAUSED ? ICON_PAUSE : ICON_VOL_UP;
            row->lead[0] = '\0';
        } else {
            row->flags |= UI_ROWF_ACCENT_TEXT;
        }
    }
}

static uint32_t lib_letter_find(void *user, uint32_t letter) {
    lib_st_t *st = user;
    library_t *lib = ui_library();
    if (!lib) return st->list.count;
    return st->header + library_view_find_letter(lib, st->a.view, st->a.parent, letter);
}

static uint32_t lib_letter_at(void *user, uint32_t index) {
    lib_st_t *st = user;
    if (index < st->header) return 0;
    lib_item_t it;
    if (!get_item(st, index - st->header, &it)) return 0;
    return it.sort_letter;
}

static void lib_open(ui_screen_t *s, const void *arg) {
    lib_st_t *st = s->st;
    st->a = *(const ui_lib_arg_t *)arg;
    st->letters = view_sorted(st->a.view);
    st->gen = ui_library_gen();
    capture_anchor(st);
    recount(st);
    st->icons = st->header > 0;
    ui_list_init(&st->list, lib_fill, st, UI_ROWS, st->icons);
    st->list.count = st->header + st->data_count;
    // Preselect a given row (e.g. the playing track when coming from Now Playing).
    if (st->a.select_id != LIB_ID_NONE) {
        uint32_t n = st->data_count < 5000 ? st->data_count : 5000;
        for (uint32_t i = 0; i < n; i++) {
            lib_item_t it;
            if (get_item(st, i, &it) && it.id == st->a.select_id) {
                st->list.sel = st->header + i;
                break;
            }
        }
    }
    remember_sel(st);
}

static void update_title_count(lib_st_t *st) {
    char buf[24] = "";
    if (st->data_count > UI_ROWS - 1 && st->letters) tr_number(st->data_count, buf, sizeof buf);
    ui_title_set_right(&st->title, buf);
}

// Hint under "Empty": why this view has nothing in it.
static const char *empty_hint(const lib_st_t *st, library_t *lib) {
    if (ui_scanning()) return tr(TR_NO_LIBRARY_HINT);
    if (st->a.view == LIB_VIEW_AUDIOBOOKS) return tr(TR_AUDIOBOOKS_EMPTY_HINT);
    if (library_track_count(lib) == 0) return tr(TR_LIBRARY_EMPTY_HINT);
    return NULL;  // there is music, this list just has none
}

static void lib_build(ui_screen_t *s, lv_obj_t *root) {
    lib_st_t *st = s->st;
    library_t *lib = ui_library();
    if (st->stale && lib) refresh_counts(st);  // covered while a scan finished
    st->list.count = st->header + st->data_count;
    ui_title_build(&st->title, root, st->a.title);
    update_title_count(st);
    st->empty = NULL;
    if (!lib) {
        st->empty = ui_empty_build(root, UI_TITLE_H, UI_CONTENT_H - UI_TITLE_H, ICON_SD_CARD, tr(TR_NO_LIBRARY),
                                   tr(TR_NO_LIBRARY_HINT));
        return;
    }
    if (st->data_count == 0) {
        st->empty = ui_empty_build(root, UI_TITLE_H, UI_CONTENT_H - UI_TITLE_H,
                                   st->a.view == LIB_VIEW_AUDIOBOOKS ? ICON_BOOK : ICON_MUSIC, tr(TR_EMPTY),
                                   empty_hint(st, lib));
        return;
    }
    ui_list_build(&st->list, root, 0, UI_TITLE_H, UI_WIDTH);
}

static void lib_unbuild(ui_screen_t *s) {
    lib_st_t *st = s->st;
    ui_list_unbuild(&st->list);
    st->empty = NULL;
}

static void play_from(lib_st_t *st, uint32_t data_index, bool shuffle) {
    uint32_t n = 0, first = 0;
    lib_id_t *ids = view_ids(st->a.view, st->a.parent, data_index, shuffle, &n, &first);
    if (!ids) return;
    uint32_t start = shuffle ? (n ? (ui_now() * 2654435761u) % n : 0) : data_index - first;
    ui_play_ids(ids, n, start, shuffle);
    core_free(ids);
}

static void activate(lib_st_t *st) {
    uint32_t idx = st->list.sel;
    if (idx < st->header) {
        switch (st->hdr[idx]) {
        case HDR_PLAY_ALL:
            play_from(st, 0, false);
            break;
        case HDR_SHUFFLE:
            if (st->a.view == LIB_VIEW_ARTIST_ALBUMS) {
                uint32_t n = 0;
                lib_id_t *ids = view_ids(LIB_VIEW_ARTIST_TRACKS, st->a.parent, 0, true, &n, NULL);
                if (ids) ui_play_ids(ids, n, n ? (ui_now() * 2654435761u) % n : 0, true);
                core_free(ids);
            } else {
                play_from(st, 0, true);
            }
            break;
        case HDR_ARTIST_TRACKS:
            ui_open_library(LIB_VIEW_ARTIST_TRACKS, st->a.parent, st->a.title, LIB_ID_NONE);
            break;
        case HDR_CONTINUE: {
            play_from(st, st->resume_index, false);
            player_t *p = ui_player();
            if (p && st->resume_pos_ms > 2000u) player_cmd_seek_ms(p, st->resume_pos_ms - 2000u);
            break;
        }
        default:
            break;
        }
        return;
    }
    uint32_t di = idx - st->header;
    lib_item_t it;
    if (!get_item(st, di, &it)) return;
    const char *title = it.title;
    switch (st->a.view) {
    case LIB_VIEW_ARTISTS:
        ui_open_library(LIB_VIEW_ARTIST_ALBUMS, it.id, title[0] ? title : tr(TR_UNKNOWN_ARTIST), LIB_ID_NONE);
        break;
    case LIB_VIEW_GENRES:
        ui_open_library(LIB_VIEW_GENRE_ALBUMS, it.id, title[0] ? title : tr(TR_UNKNOWN_GENRE), LIB_ID_NONE);
        break;
    case LIB_VIEW_ALBUMS:
    case LIB_VIEW_GENRE_ALBUMS:
    case LIB_VIEW_ARTIST_ALBUMS:
        ui_open_library(LIB_VIEW_ALBUM_TRACKS, it.id, title[0] ? title : tr(TR_UNKNOWN_ALBUM), LIB_ID_NONE);
        break;
    case LIB_VIEW_AUDIOBOOKS: {
        ui_lib_arg_t a;
        memset(&a, 0, sizeof a);
        a.view = LIB_VIEW_ALBUM_TRACKS;
        a.parent = it.id;
        core_strlcpy(a.title, title[0] ? title : tr(TR_UNKNOWN_ALBUM), sizeof a.title);
        a.select_id = LIB_ID_NONE;
        a.book = true;
        ui_push(&scr_library_ops, &a);
        break;
    }
    default:
        if (view_is_tracks(st->a.view)) play_from(st, di, false);
        break;
    }
}

static void context(lib_st_t *st) {
    uint32_t idx = st->list.sel;
    if (idx < st->header) return;
    lib_item_t it;
    if (!get_item(st, idx - st->header, &it)) return;
    lib_view_t v = st->a.view;
    library_t *lib = ui_library();
    lib_id_t artist = LIB_ID_NONE, album = LIB_ID_NONE, track = LIB_ID_NONE;
    char artist_name[TAG_TEXT_MAX] = "";
    lib_view_t tracks_view = v;
    lib_id_t parent = it.id;
    if (view_is_tracks(v)) {
        track = it.id;
        lib_track_t *t = core_malloc(sizeof *t);
        if (t && lib && library_get_track(lib, it.id, t) == CORE_OK) {
            artist = v == LIB_VIEW_ARTIST_TRACKS ? LIB_ID_NONE : t->artist_id;
            album = v == LIB_VIEW_ALBUM_TRACKS ? LIB_ID_NONE : t->album_id;
            core_strlcpy(artist_name, artist_of(t), sizeof artist_name);
        }
        core_free(t);
    } else if (v == LIB_VIEW_ARTISTS) {
        tracks_view = LIB_VIEW_ARTIST_TRACKS;
    } else if (v == LIB_VIEW_ALBUMS || v == LIB_VIEW_GENRE_ALBUMS || v == LIB_VIEW_ARTIST_ALBUMS ||
               v == LIB_VIEW_AUDIOBOOKS) {
        tracks_view = LIB_VIEW_ALBUM_TRACKS;
        if (v != LIB_VIEW_ARTIST_ALBUMS && lib) {
            // Artist of the album = artist of its first track.
            lib_item_t first;
            lib_track_t *t = core_malloc(sizeof *t);
            if (t && library_view_item(lib, LIB_VIEW_ALBUM_TRACKS, it.id, 0, &first) == CORE_OK &&
                library_get_track(lib, first.id, t) == CORE_OK) {
                artist = t->artist_id;
                core_strlcpy(artist_name, artist_of(t), sizeof artist_name);
            }
            core_free(t);
        }
    } else {
        return;  // genres: no track list of their own
    }
    ui_track_actions_sheet(it.title[0] ? it.title : tr(TR_UNKNOWN_TITLE), tracks_view, parent, track, artist,
                           artist_name, album);
}

static bool lib_input(ui_screen_t *s, const ui_input_t *in) {
    lib_st_t *st = s->st;
    if (st->list.count == 0 || !st->list.built) return false;
    switch (in->type) {
    case UI_IN_ROTATE:
        if (ui_list_rotate(&st->list, in->steps)) remember_sel(st);
        if (st->letters && (in->steps >= UI_FAST_STEPS || in->steps <= -UI_FAST_STEPS)) {
            uint32_t letter = ui_list_selected_letter(&st->list);
            if (letter) overlay_letter(letter);
        }
        return true;
    case UI_IN_NEXT:
    case UI_IN_PREV:
        if (!st->letters) return false;
        if (ui_list_letter_jump(&st->list, in->type == UI_IN_NEXT ? 1 : -1, lib_letter_find, lib_letter_at, st))
            remember_sel(st);
        return true;
    case UI_IN_SELECT:
        activate(st);
        return true;
    case UI_IN_SELECT_LONG:
        context(st);
        return true;
    default:
        return false;
    }
}

static void lib_event(ui_screen_t *s, const core_event_t *ev) {
    lib_st_t *st = s->st;
    switch (ev->type) {
    case EV_SCAN_DONE:
    case EV_STORAGE: {
        // ui_library_revalidate() has found the parent again and marked the counts stale.
        uint32_t old = st->header + st->data_count;
        bool had_list = st->list.built;
        library_t *lib = ui_library();
        if (st->stale) {
            if (lib)
                refresh_counts(st);
            else
                st->data_count = st->header = 0;  // card gone: the "no library" state
        }
        if (st->header + st->data_count != old || !had_list || !lib) {
            // Structure changed: rebuild through the stack so the empty state updates.
            st->list.count = st->header + st->data_count;
            ui_rebuild_visible();
            return;
        }
        update_title_count(st);
        ui_list_refresh(&st->list);
        break;
    }
    case EV_NONE:
    case EV_TRACK_CHANGED:
    case EV_PLAYER_STATE:
        if (view_is_tracks(st->a.view)) ui_list_refresh(&st->list);
        break;
    default:
        break;
    }
}

const ui_screen_ops_t scr_library_ops = {
    .name = "library",
    .state_size = sizeof(lib_st_t),
    .open = lib_open,
    .build = lib_build,
    .unbuild = lib_unbuild,
    .input = lib_input,
    .event = lib_event,
};

static void revalidate_one(ui_screen_t *s, void *user) {
    (void)user;
    if (s->ops != &scr_library_ops) return;
    lib_st_t *st = s->st;
    if (st->gen == ui_library_gen()) return;
    st->stale = true;
    library_t *lib = ui_library();
    if (!lib) return;  // no card: the parent is looked up when a library is back
    st->gen = ui_library_gen();
    if (!view_has_parent(st->a.view)) return;
    lib_id_t parent = resolve_parent(st, lib);
    if (parent == LIB_ID_NONE)
        st->gone = true;
    else
        st->a.parent = parent;
}

static bool is_gone(const ui_screen_t *s, const void *user) {
    (void)user;
    return s->ops == &scr_library_ops && ((const lib_st_t *)s->st)->gone;
}

void ui_library_revalidate(void) {
    ui_each(revalidate_one, NULL);
    if (ui_any(is_gone, NULL)) ui_remove_if(is_gone, NULL);
}

void ui_open_library(lib_view_t view, lib_id_t parent, const char *title, lib_id_t select_id) {
    ui_lib_arg_t a;
    memset(&a, 0, sizeof a);
    a.view = view;
    a.parent = parent;
    core_strlcpy(a.title, title ? title : "", sizeof a.title);
    a.select_id = select_id;
    ui_push(&scr_library_ops, &a);
}
