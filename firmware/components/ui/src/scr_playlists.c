// SPDX-License-Identifier: Apache-2.0
// Playlists: Favourites and saved queues (UTF-8 .m3u8 in the state folder) and the
// .m3u/.m3u8 files found on the card (root and "Playlists" folder). A playlist
// screen plays from any entry; entries of our own playlists can be removed.
#include "ui_priv.h"

#define PL_MAX 128
#define PL_SAVE_MAX 1000
#define FAVORITES_FILE "favorites.m3u8"
#define PLAYER_QUEUE_FILE "queue.m3u8"  // the player's own state, not a user playlist

typedef struct {
    char path[CORE_PATH_MAX];
    char name[96];
    bool own;       // in the state folder (editable)
    bool favorites;
} pl_ref_t;

// ---------------------------------------------------------------------------
// Helpers shared with other screens
// ---------------------------------------------------------------------------
static const char *state_dir(void) {
    const ui_model_t *m = ui_model();
    return (m && m->state_dir) ? m->state_dir : "/sdcard/.player";
}

void ui_playlist_dir(char *out, size_t n) { core_strlcpy(out, state_dir(), n); }

void ui_playlist_favorites_path(char *out, size_t n) {
    if (core_path_join(out, n, state_dir(), FAVORITES_FILE) != CORE_OK) out[0] = '\0';
}

static bool is_playlist_name(const char *name) {
    return core_str_ends_with_ci(name, ".m3u") || core_str_ends_with_ci(name, ".m3u8");
}

static void strip_ext(char *s) {
    char *dot = strrchr(s, '.');
    if (dot && dot != s) *dot = '\0';
}

// Collect playlists: favourites first, then saved ones, then the card's.
static uint32_t collect(pl_ref_t *out, uint32_t max) {
    uint32_t n = 0;
    if (max == 0) return 0;
    ui_playlist_favorites_path(out[n].path, sizeof out[n].path);
    core_strlcpy(out[n].name, tr(TR_FAVORITES), sizeof out[n].name);
    out[n].own = true;
    out[n].favorites = true;
    n++;
    const char *dirs[3];
    char card_pl[CORE_PATH_MAX];
    const char *root = ui_model()->music_root ? ui_model()->music_root : "/sdcard";
    core_path_join(card_pl, sizeof card_pl, root, "Playlists");
    dirs[0] = state_dir();
    dirs[1] = root;
    dirs[2] = card_pl;
    for (int d = 0; d < 3 && n < max; d++) {
        fs_listing_t *l = fs_list_dir(dirs[d], 1000);
        if (!l) continue;
        uint32_t c = fs_listing_count(l);
        for (uint32_t i = 0; i < c && n < max; i++) {
            const fs_entry_t *e = fs_listing_get(l, i);
            if (!e || e->type != FS_ENTRY_PLAYLIST || !is_playlist_name(e->name)) continue;
            if (d == 0 && (strcmp(e->name, FAVORITES_FILE) == 0 || strcmp(e->name, PLAYER_QUEUE_FILE) == 0)) continue;
            if (core_path_join(out[n].path, sizeof out[n].path, dirs[d], e->name) != CORE_OK) continue;
            core_strlcpy(out[n].name, e->name, sizeof out[n].name);
            strip_ext(out[n].name);
            out[n].own = d == 0;
            out[n].favorites = false;
            n++;
        }
        fs_listing_free(l);
    }
    return n;
}

int ui_playlist_append(const char *playlist_path, const char *track_path, const char *title, const char *artist) {
    if (!playlist_path || !track_path || !*track_path) return CORE_EINVAL;
    playlist_t *pl = playlist_load_m3u(playlist_path);
    if (!pl) pl = playlist_new();
    if (!pl) return CORE_ENOMEM;
    uint32_t n = playlist_count(pl);
    for (uint32_t i = 0; i < n; i++) {
        const playlist_entry_t *e = playlist_get(pl, i);
        if (e && strcmp(e->path, track_path) == 0) {
            playlist_free(pl);
            return CORE_EAGAIN;  // already there
        }
    }
    playlist_entry_t *e = core_calloc(1, sizeof *e);
    if (!e) {
        playlist_free(pl);
        return CORE_ENOMEM;
    }
    core_strlcpy(e->path, track_path, sizeof e->path);
    core_strlcpy(e->title, title ? title : "", sizeof e->title);
    core_strlcpy(e->artist, artist ? artist : "", sizeof e->artist);
    int err = playlist_add(pl, e);
    core_free(e);
    if (err == CORE_OK) err = playlist_save_m3u8(pl, playlist_path);
    playlist_free(pl);
    return err;
}

static struct {
    char track[CORE_PATH_MAX];
    char title[TAG_TEXT_MAX];
    char artist[TAG_TEXT_MAX];
    pl_ref_t *refs;
    uint32_t n;
} s_pick;

static void pick_cb(void *user, int id, ui_sheet_item_t *item) {
    (void)user;
    (void)item;
    if (s_pick.refs && id >= 0 && (uint32_t)id < s_pick.n) {
        const pl_ref_t *r = &s_pick.refs[id];
        int err = ui_playlist_append(r->path, s_pick.track, s_pick.title, s_pick.artist);
        if (err == CORE_OK)
            ui_toastf(tr(TR_ADDED_TO_FMT), r->name);
        else if (err == CORE_EAGAIN)
            ui_toastf(tr(TR_ALREADY_IN_FMT), r->name);
        else
            ui_toast(tr(TR_SAVE_FAILED));
    }
    core_free(s_pick.refs);
    s_pick.refs = NULL;
    s_pick.n = 0;
}

void ui_playlist_pick_and_add(const char *track_path, const char *title, const char *artist) {
    if (!track_path || !*track_path) return;
    core_free(s_pick.refs);
    s_pick.refs = core_calloc(PL_MAX, sizeof(pl_ref_t));
    if (!s_pick.refs) return;
    core_strlcpy(s_pick.track, track_path, sizeof s_pick.track);
    core_strlcpy(s_pick.title, title ? title : "", sizeof s_pick.title);
    core_strlcpy(s_pick.artist, artist ? artist : "", sizeof s_pick.artist);
    // Only our own playlists are offered: files elsewhere on the card belong to the user.
    pl_ref_t *all = core_calloc(PL_MAX, sizeof(pl_ref_t));
    if (!all) return;
    uint32_t n = collect(all, PL_MAX);
    s_pick.n = 0;
    for (uint32_t i = 0; i < n; i++)
        if (all[i].own) s_pick.refs[s_pick.n++] = all[i];
    core_free(all);
    ui_sheet_item_t *items = core_calloc(s_pick.n ? s_pick.n : 1, sizeof *items);
    if (!items) return;
    for (uint32_t i = 0; i < s_pick.n; i++) {
        items[i].icon = s_pick.refs[i].favorites ? ICON_HEART : ICON_LIST;
        core_strlcpy(items[i].text, s_pick.refs[i].name, sizeof items[i].text);
        items[i].id = (int)i;
    }
    ui_sheet_open(tr(TR_ADD_TO_PLAYLIST), items, s_pick.n, 0, pick_cb, NULL);
    core_free(items);
}

int ui_queue_save_as_playlist(char *name_out, size_t n) {
    player_t *p = ui_player();
    if (!p || player_queue_count(p) == 0) return CORE_EINVAL;
    // First free "Очередь N".
    pl_ref_t *refs = core_calloc(PL_MAX, sizeof(pl_ref_t));
    if (!refs) return CORE_ENOMEM;
    uint32_t have = collect(refs, PL_MAX);
    char name[64];
    for (unsigned k = 1; k < 1000; k++) {
        snprintf(name, sizeof name, tr(TR_QUEUE_NAME_FMT), k);
        bool used = false;
        for (uint32_t i = 0; i < have && !used; i++) used = refs[i].own && strcmp(refs[i].name, name) == 0;
        if (!used) break;
    }
    core_free(refs);
    char file[80], path[CORE_PATH_MAX];
    snprintf(file, sizeof file, "%s.m3u8", name);
    if (core_path_join(path, sizeof path, state_dir(), file) != CORE_OK) return CORE_EINVAL;

    playlist_t *pl = playlist_new();
    queue_item_t *qi = core_malloc(sizeof *qi);
    lib_track_t *t = core_malloc(sizeof *t);
    playlist_entry_t *e = core_malloc(sizeof *e);
    int err = (pl && qi && t && e) ? CORE_OK : CORE_ENOMEM;
    uint32_t count = player_queue_count(p);
    uint32_t limit = count < PL_SAVE_MAX ? count : PL_SAVE_MAX;
    library_t *lib = ui_library();
    for (uint32_t i = 0; err == CORE_OK && i < limit; i++) {
        if (player_queue_get(p, i, qi) != CORE_OK) continue;
        memset(e, 0, sizeof *e);
        if (qi->path[0]) {
            core_strlcpy(e->path, qi->path, sizeof e->path);
        } else if (lib && qi->track_id != LIB_ID_NONE && library_get_track(lib, qi->track_id, t) == CORE_OK) {
            core_strlcpy(e->path, t->path, sizeof e->path);
            core_strlcpy(e->title, t->tags.title, sizeof e->title);
            core_strlcpy(e->artist, t->tags.artist, sizeof e->artist);
        } else {
            continue;
        }
        e->start_ms = qi->start_ms;
        e->end_ms = qi->end_ms;
        err = playlist_add(pl, e);
    }
    if (err == CORE_OK) err = playlist_save_m3u8(pl, path);
    if (pl) playlist_free(pl);
    core_free(qi);
    core_free(t);
    core_free(e);
    if (err == CORE_OK) {
        core_strlcpy(name_out, name, n);
        if (count > PL_SAVE_MAX) ui_toastf(tr(TR_PLAYLIST_TRUNCATED_FMT), (unsigned)PL_SAVE_MAX);
    }
    return err;
}

// ---------------------------------------------------------------------------
// Playlists screen
// ---------------------------------------------------------------------------
typedef struct {
    pl_ref_t *refs;
    uint32_t n;
    ui_title_t title;
    ui_list_t list;
} pls_st_t;

static void pls_fill(void *user, uint32_t index, ui_row_t *row) {
    pls_st_t *st = user;
    if (index >= st->n) return;
    const pl_ref_t *r = &st->refs[index];
    row->icon = r->favorites ? ICON_HEART : (r->own ? ICON_LIST : ICON_FILE_AUDIO);
    core_strlcpy(row->text, r->name, sizeof row->text);
    row->kind = UI_ROW_SUBMENU;
    if (!r->own) core_strlcpy(row->value, tr(TR_ON_CARD), sizeof row->value);
    row->letter = ui_text_letter(r->name);
}

static void pls_open(ui_screen_t *s, const void *arg) {
    (void)arg;
    pls_st_t *st = s->st;
    ui_list_init(&st->list, pls_fill, st, UI_ROWS, true);
}

static void pls_build(ui_screen_t *s, lv_obj_t *root) {
    pls_st_t *st = s->st;
    if (!st->refs) st->refs = core_calloc(PL_MAX, sizeof(pl_ref_t));
    st->n = st->refs ? collect(st->refs, PL_MAX) : 0;
    ui_title_build(&st->title, root, tr(TR_PLAYLISTS));
    st->list.count = st->n;
    ui_list_build(&st->list, root, 0, UI_TITLE_H, UI_WIDTH);
}

static void pls_unbuild(ui_screen_t *s) {
    pls_st_t *st = s->st;
    ui_list_unbuild(&st->list);
    core_free(st->refs);
    st->refs = NULL;
}

static void pls_close(ui_screen_t *s) {
    pls_st_t *st = s->st;
    core_free(st->refs);
    st->refs = NULL;
}

static bool pls_input(ui_screen_t *s, const ui_input_t *in) {
    pls_st_t *st = s->st;
    switch (in->type) {
    case UI_IN_ROTATE:
        ui_list_rotate(&st->list, in->steps);
        return true;
    case UI_IN_SELECT:
        if (st->list.sel < st->n) {
            // Copy first: pushing a screen unbuilds this one, which frees refs.
            char path[CORE_PATH_MAX];
            core_strlcpy(path, st->refs[st->list.sel].path, sizeof path);
            ui_push(&scr_playlist_ops, path);
        }
        return true;
    default:
        return false;
    }
}

const ui_screen_ops_t scr_playlists_ops = {
    .name = "playlists",
    .state_size = sizeof(pls_st_t),
    .open = pls_open,
    .build = pls_build,
    .unbuild = pls_unbuild,
    .input = pls_input,
    .close = pls_close,
};

// ---------------------------------------------------------------------------
// One playlist
// ---------------------------------------------------------------------------
enum { PH_PLAY = 0, PH_SHUFFLE, PH_COUNT };
enum { PM_PLAY = 1, PM_NEXT, PM_QUEUE, PM_REMOVE };

typedef struct {
    char path[CORE_PATH_MAX];
    char name[96];
    bool own, favorites;
    playlist_t *pl;
    uint32_t n;
    // CUE range of the playing queue entry, cached for the status it was read for.
    uint32_t cur_sig;
    bool cur_valid;
    uint32_t cur_start_ms;
    ui_title_t title;
    ui_list_t list;
    lv_obj_t *empty;
} pl_st_t;

// Start of the playing queue entry. The tracks of a CUE sheet share one audio file and
// differ only in their range, so the path alone would mark all of them as playing.
static uint32_t playing_start_ms(pl_st_t *st, const player_status_t *ps) {
    uint32_t sig = (ui_hash(ps->path) ^ ui_hash(ps->title) * 31u) + ps->queue_index * 7u + ps->queue_length;
    if (st->cur_valid && st->cur_sig == sig) return st->cur_start_ms;
    st->cur_sig = sig;
    st->cur_valid = true;
    st->cur_start_ms = UINT32_MAX;
    player_t *p = ui_player();
    queue_item_t *qi = core_malloc(sizeof *qi);
    if (p && qi && player_queue_get(p, ps->queue_index, qi) == CORE_OK && strcmp(qi->path, ps->path) == 0)
        st->cur_start_ms = qi->start_ms;
    core_free(qi);
    return st->cur_start_ms;
}

static void pl_fill(void *user, uint32_t index, ui_row_t *row) {
    pl_st_t *st = user;
    if (index < PH_COUNT) {
        row->flags = UI_ROWF_ACCENT_TEXT;
        row->icon = index == PH_PLAY ? ICON_PLAY : ICON_SHUFFLE;
        core_strlcpy(row->text, tr(index == PH_PLAY ? TR_PLAY_ALL : TR_SHUFFLE), sizeof row->text);
        if (index == PH_PLAY) tr_count(TR_TRACKS_FMT, st->n, row->value, sizeof row->value);
        return;
    }
    const playlist_entry_t *e = st->pl ? playlist_get(st->pl, index - PH_COUNT) : NULL;
    if (!e) return;
    snprintf(row->lead, sizeof row->lead, "%u", (unsigned)(index - PH_COUNT + 1));
    if (e->title[0]) {
        core_strlcpy(row->text, e->title, sizeof row->text);
    } else {
        core_strlcpy(row->text, core_path_basename(e->path), sizeof row->text);
        strip_ext(row->text);
    }
    core_strlcpy(row->value, e->artist, sizeof row->value);
    const player_status_t *ps = ui_status();
    bool cue = e->start_ms || e->end_ms;
    if (ps->queue_length && strcmp(ps->path, e->path) == 0 && ps->title[0] &&
        (!cue || playing_start_ms(st, ps) == e->start_ms)) {
        row->icon = ps->state == PLAYER_PAUSED ? ICON_PAUSE : ICON_VOL_UP;
        row->lead[0] = '\0';
        row->flags |= UI_ROWF_MARK;
    }
}

static void pl_load(pl_st_t *st) {
    if (st->pl) playlist_free(st->pl);
    st->pl = core_str_ends_with_ci(st->path, ".cue") ? playlist_load_cue(st->path) : playlist_load_m3u(st->path);
    st->n = st->pl ? playlist_count(st->pl) : 0;
}

static void pl_open(ui_screen_t *s, const void *arg) {
    pl_st_t *st = s->st;
    core_strlcpy(st->path, arg ? (const char *)arg : "", sizeof st->path);
    char fav[CORE_PATH_MAX];
    ui_playlist_favorites_path(fav, sizeof fav);
    st->favorites = strcmp(fav, st->path) == 0;
    char dir[CORE_PATH_MAX];
    core_path_dirname(st->path, dir, sizeof dir);
    st->own = strcmp(dir, state_dir()) == 0;
    if (st->favorites) {
        core_strlcpy(st->name, tr(TR_FAVORITES), sizeof st->name);
    } else {
        core_strlcpy(st->name, core_path_basename(st->path), sizeof st->name);
        strip_ext(st->name);
    }
    pl_load(st);
    ui_list_init(&st->list, pl_fill, st, UI_ROWS, true);
}

static void pl_build(ui_screen_t *s, lv_obj_t *root) {
    pl_st_t *st = s->st;
    ui_title_build(&st->title, root, st->name);
    if (st->n == 0) {
        st->empty = ui_empty_build(root, UI_TITLE_H, UI_CONTENT_H - UI_TITLE_H, st->favorites ? ICON_HEART : ICON_LIST,
                                   tr(TR_PLAYLIST_EMPTY), NULL);
        return;
    }
    st->empty = NULL;
    st->list.count = PH_COUNT + st->n;
    ui_list_build(&st->list, root, 0, UI_TITLE_H, UI_WIDTH);
}

static void pl_unbuild(ui_screen_t *s) {
    pl_st_t *st = s->st;
    ui_list_unbuild(&st->list);
    st->empty = NULL;
}

static void pl_close(ui_screen_t *s) {
    pl_st_t *st = s->st;
    if (st->pl) playlist_free(st->pl);
    st->pl = NULL;
}

// Queue entries for the playlist: all of it, or the PLAYER_QUEUE_MAX entries around
// center (*first_out = the playlist index of items[0]).
// Every entry is queued by its path. Looking each one up in the index would read the
// card through the block cache entry by entry, seconds for a 5 000-entry playlist; the
// player reads the tags of a path entry when it opens the file, and the quick menu of
// Now Playing finds the library track of the playing one when it is asked.
static queue_item_t *pl_items(pl_st_t *st, uint32_t center, uint32_t *n_out, uint32_t *first_out) {
    *n_out = 0;
    uint32_t n = st->n < PLAYER_QUEUE_MAX ? st->n : PLAYER_QUEUE_MAX;
    uint32_t first = ui_window_start(st->n, center, PLAYER_QUEUE_MAX);
    *first_out = first;
    queue_item_t *items = core_calloc(n ? n : 1, sizeof(queue_item_t));
    if (!items) return NULL;
    for (uint32_t i = 0; i < n; i++) {
        const playlist_entry_t *e = playlist_get(st->pl, first + i);
        items[i].track_id = LIB_ID_NONE;
        if (!e) continue;
        core_strlcpy(items[i].path, e->path, sizeof items[i].path);
        items[i].start_ms = e->start_ms;
        items[i].end_ms = e->end_ms;
    }
    *n_out = n;
    return items;
}

static void pl_play(pl_st_t *st, uint32_t start, bool shuffle) {
    uint32_t n, first;
    queue_item_t *items = pl_items(st, start, &n, &first);
    if (items && n) ui_play_items(items, n, shuffle ? (ui_now() * 2654435761u) % n : start - first, shuffle);
    core_free(items);
}

static void pl_remove(pl_st_t *st, uint32_t entry_index) {
    playlist_t *out = playlist_new();
    if (!out) return;
    int err = CORE_OK;
    for (uint32_t i = 0; i < st->n && err == CORE_OK; i++)
        if (i != entry_index) err = playlist_add(out, playlist_get(st->pl, i));
    if (err == CORE_OK) err = playlist_save_m3u8(out, st->path);
    playlist_free(out);
    if (err != CORE_OK) {
        ui_toast(tr(TR_SAVE_FAILED));
        return;
    }
    pl_load(st);
    ui_rebuild_visible();
}

static void pl_menu_cb(void *user, int id, ui_sheet_item_t *item) {
    (void)item;
    pl_st_t *st = user;
    if (st->list.sel < PH_COUNT) return;
    uint32_t ei = st->list.sel - PH_COUNT;
    const playlist_entry_t *e = playlist_get(st->pl, ei);
    if (!e) return;
    player_t *p = ui_player();
    switch (id) {
    case PM_PLAY:
        pl_play(st, ei, false);
        break;
    case PM_NEXT:
    case PM_QUEUE: {
        queue_item_t *qi = core_calloc(1, sizeof *qi);
        if (!qi || !p) {
            core_free(qi);
            break;
        }
        core_strlcpy(qi->path, e->path, sizeof qi->path);
        qi->start_ms = e->start_ms;
        qi->end_ms = e->end_ms;
        qi->track_id = LIB_ID_NONE;
        player_cmd_enqueue(p, qi, 1, id == PM_NEXT);
        ui_toast(tr(id == PM_NEXT ? TR_WILL_PLAY_NEXT : TR_ADDED_TO_QUEUE));
        core_free(qi);
        break;
    }
    case PM_REMOVE:
        pl_remove(st, ei);
        break;
    default:
        break;
    }
}

static bool pl_input(ui_screen_t *s, const ui_input_t *in) {
    pl_st_t *st = s->st;
    if (st->n == 0) return false;
    switch (in->type) {
    case UI_IN_ROTATE:
        ui_list_rotate(&st->list, in->steps);
        return true;
    case UI_IN_SELECT:
        if (st->list.sel == PH_PLAY)
            pl_play(st, 0, false);
        else if (st->list.sel == PH_SHUFFLE)
            pl_play(st, 0, true);
        else
            pl_play(st, st->list.sel - PH_COUNT, false);
        return true;
    case UI_IN_SELECT_LONG: {
        if (st->list.sel < PH_COUNT) return true;
        const playlist_entry_t *e = playlist_get(st->pl, st->list.sel - PH_COUNT);
        ui_sheet_item_t it[4];
        memset(it, 0, sizeof it);
        uint32_t n = 0;
        it[n].icon = ICON_PLAY;
        core_strlcpy(it[n].text, tr(TR_PLAY), sizeof it[n].text);
        it[n++].id = PM_PLAY;
        it[n].icon = ICON_ARROW_RIGHT;
        core_strlcpy(it[n].text, tr(TR_PLAY_NEXT), sizeof it[n].text);
        it[n++].id = PM_NEXT;
        it[n].icon = ICON_LIST_OL;
        core_strlcpy(it[n].text, tr(TR_ADD_TO_QUEUE), sizeof it[n].text);
        it[n++].id = PM_QUEUE;
        if (st->own) {
            it[n].icon = ICON_XMARK;
            core_strlcpy(it[n].text, tr(TR_REMOVE_FROM_PLAYLIST), sizeof it[n].text);
            it[n++].id = PM_REMOVE;
        }
        char title[TAG_TEXT_MAX] = "";
        if (e) {
            core_strlcpy(title, e->title[0] ? e->title : core_path_basename(e->path), sizeof title);
            if (!e->title[0]) strip_ext(title);
        }
        ui_sheet_open(title, it, n, 0, pl_menu_cb, st);
        return true;
    }
    default:
        return false;
    }
}

static void pl_event(ui_screen_t *s, const core_event_t *ev) {
    pl_st_t *st = s->st;
    if (ev->type == EV_TRACK_CHANGED || ev->type == EV_PLAYER_STATE || ev->type == EV_NONE) ui_list_refresh(&st->list);
}

const ui_screen_ops_t scr_playlist_ops = {
    .name = "playlist",
    .state_size = sizeof(pl_st_t),
    .open = pl_open,
    .build = pl_build,
    .unbuild = pl_unbuild,
    .input = pl_input,
    .event = pl_event,
    .close = pl_close,
};
