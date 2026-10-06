// SPDX-License-Identifier: Apache-2.0
// Folder browser (works without the index): folders first, then audio files,
// playlists and CUE sheets. "Play folder" queues the audio files of this folder.
#include "ui_priv.h"

#define FOLDER_MAX_ENTRIES 2000  // listing limit (RAM); a folder cut short gets a note row
#define FOLDER_PLAY_MAX 1000     // files queued at once: a window around the chosen one

typedef struct {
    char path[CORE_PATH_MAX];
    fs_listing_t *l;
    uint32_t header;  // 1 when the folder has audio files ("Play folder")
    uint32_t audio;
    bool failed;
    bool truncated;   // the folder has more entries than the listing holds (limit or memory)
    ui_title_t title;
    ui_list_t list;
    lv_obj_t *empty;
} folder_st_t;

static const char *root_path(void) {
    const ui_model_t *m = ui_model();
    return (m && m->music_root) ? m->music_root : "/sdcard";
}

static void load(folder_st_t *st) {
    if (st->l) return;
    st->l = fs_list_dir(st->path, FOLDER_MAX_ENTRIES);
    st->failed = st->l == NULL;
    st->audio = 0;
    uint32_t n = st->l ? fs_listing_count(st->l) : 0;
    st->truncated = fs_listing_truncated(st->l);
    for (uint32_t i = 0; i < n; i++) {
        const fs_entry_t *e = fs_listing_get(st->l, i);
        if (e && e->type == FS_ENTRY_AUDIO) st->audio++;
    }
    st->header = st->audio ? 1 : 0;
}

static void unload(folder_st_t *st) {
    if (st->l) fs_listing_free(st->l);
    st->l = NULL;
}

static uint32_t entry_count(const folder_st_t *st) { return st->l ? fs_listing_count(st->l) : 0; }

static const fs_entry_t *entry(const folder_st_t *st, uint32_t list_index) {
    if (!st->l || list_index < st->header) return NULL;
    return fs_listing_get(st->l, list_index - st->header);
}

static void f_fill(void *user, uint32_t index, ui_row_t *row) {
    folder_st_t *st = user;
    if (index < st->header) {
        row->icon = ICON_PLAY;
        row->flags = UI_ROWF_ACCENT_TEXT;
        core_strlcpy(row->text, tr(TR_PLAY_FOLDER), sizeof row->text);
        tr_count(TR_FILES_FMT, st->audio, row->value, sizeof row->value);
        return;
    }
    if (st->truncated && index == st->header + entry_count(st)) {
        // Say that files are missing rather than show an arbitrary part as the whole folder.
        // The count is the limit, or fewer when memory ran out while reading.
        row->icon = ICON_WARNING;
        row->flags = UI_ROWF_DIM;
        core_strlcpy(row->text, tr(TR_FOLDER_TRUNCATED), sizeof row->text);
        snprintf(row->value, sizeof row->value, "%u+", (unsigned)entry_count(st));
        return;
    }
    const fs_entry_t *e = entry(st, index);
    if (!e) return;
    core_strlcpy(row->text, e->name, sizeof row->text);
    row->letter = ui_text_letter(e->name);
    switch (e->type) {
    case FS_ENTRY_DIR:
        row->icon = ICON_FOLDER;
        row->kind = UI_ROW_SUBMENU;
        break;
    case FS_ENTRY_AUDIO: {
        row->icon = ICON_MUSIC;
        char *dot = strrchr(row->text, '.');
        if (dot && dot != row->text) *dot = '\0';
        char full[CORE_PATH_MAX];
        const player_status_t *ps = ui_status();
        if (ps->queue_length && core_path_join(full, sizeof full, st->path, e->name) == CORE_OK &&
            strcmp(full, ps->path) == 0) {
            row->icon = ps->state == PLAYER_PAUSED ? ICON_PAUSE : ICON_VOL_UP;
            row->flags |= UI_ROWF_MARK;
        }
        break;
    }
    case FS_ENTRY_PLAYLIST:
        row->icon = ICON_LIST;
        row->kind = UI_ROW_SUBMENU;
        break;
    case FS_ENTRY_CUE:
        row->icon = ICON_DISC;
        row->kind = UI_ROW_SUBMENU;
        break;
    }
}

static uint32_t f_letter_find(void *user, uint32_t letter) {
    folder_st_t *st = user;
    return st->l ? st->header + fs_listing_find_letter(st->l, letter) : 0;
}

static uint32_t f_letter_at(void *user, uint32_t index) {
    folder_st_t *st = user;
    const fs_entry_t *e = entry(st, index);
    return e ? ui_text_letter(e->name) : 0;
}

static void f_open(ui_screen_t *s, const void *arg) {
    folder_st_t *st = s->st;
    core_strlcpy(st->path, arg ? (const char *)arg : root_path(), sizeof st->path);
    ui_list_init(&st->list, f_fill, st, UI_ROWS, true);
}

static void f_build(ui_screen_t *s, lv_obj_t *root) {
    folder_st_t *st = s->st;
    load(st);
    bool is_root = strcmp(st->path, root_path()) == 0;
    ui_title_build(&st->title, root, is_root ? tr(TR_FOLDERS) : core_path_basename(st->path));
    uint32_t n = st->header + entry_count(st);
    if (n == 0) {
        st->empty = ui_empty_build(root, UI_TITLE_H, UI_CONTENT_H - UI_TITLE_H, st->failed ? ICON_WARNING : ICON_FOLDER,
                                   tr(st->failed ? TR_CARD_ERROR : TR_FOLDER_EMPTY), NULL);
        return;
    }
    st->empty = NULL;
    st->list.count = n + (st->truncated ? 1u : 0u);
    ui_list_build(&st->list, root, 0, UI_TITLE_H, UI_WIDTH);
}

static void f_unbuild(ui_screen_t *s) {
    folder_st_t *st = s->st;
    ui_list_unbuild(&st->list);
    st->empty = NULL;
    unload(st);  // a covered folder keeps only its path and selection
}

static void f_close(ui_screen_t *s) { unload(s->st); }

// Queue the audio files of this folder, starting with the given file (NULL = first). A
// folder with more than FOLDER_PLAY_MAX files queues the window around that file.
static void play_folder(folder_st_t *st, const char *start_name, bool enqueue, bool play_next) {
    if (!st->l || st->audio == 0) return;
    uint32_t count = fs_listing_count(st->l), chosen = 0, k = 0;
    for (uint32_t i = 0; start_name && i < count; i++) {
        const fs_entry_t *e = fs_listing_get(st->l, i);
        if (!e || e->type != FS_ENTRY_AUDIO) continue;
        if (strcmp(e->name, start_name) == 0) {
            chosen = k;
            break;
        }
        k++;
    }
    uint32_t max = st->audio < FOLDER_PLAY_MAX ? st->audio : FOLDER_PLAY_MAX;
    uint32_t first = ui_window_start(st->audio, chosen, max);
    queue_item_t *items = core_calloc(max, sizeof(queue_item_t));
    if (!items) return;
    uint32_t n = 0;
    k = 0;
    for (uint32_t i = 0; i < count && n < max; i++) {
        const fs_entry_t *e = fs_listing_get(st->l, i);
        if (!e || e->type != FS_ENTRY_AUDIO) continue;
        if (k++ < first) continue;
        items[n].track_id = LIB_ID_NONE;
        if (core_path_join(items[n].path, sizeof items[n].path, st->path, e->name) == CORE_OK) n++;
    }
    uint32_t start = chosen >= first ? chosen - first : 0;
    if (enqueue) {
        player_t *p = ui_player();
        if (p && n) {
            player_cmd_enqueue(p, items, n, play_next);
            ui_toast(tr(play_next ? TR_WILL_PLAY_NEXT : TR_ADDED_TO_QUEUE));
        }
    } else if (n) {
        ui_play_items(items, n, start, false);
    }
    core_free(items);
}

enum { F_PLAY = 1, F_NEXT, F_QUEUE, F_PLAYLIST };

static void f_menu_cb(void *user, int id, ui_sheet_item_t *item) {
    (void)item;
    folder_st_t *st = user;
    const fs_entry_t *e = entry(st, st->list.sel);
    if (!e) return;
    char full[CORE_PATH_MAX];
    if (core_path_join(full, sizeof full, st->path, e->name) != CORE_OK) return;
    if (e->type == FS_ENTRY_AUDIO) {
        queue_item_t *qi = core_calloc(1, sizeof *qi);
        if (!qi) return;
        qi->track_id = LIB_ID_NONE;
        core_strlcpy(qi->path, full, sizeof qi->path);
        player_t *p = ui_player();
        if (id == F_PLAY) {
            play_folder(st, e->name, false, false);
        } else if ((id == F_NEXT || id == F_QUEUE) && p) {
            player_cmd_enqueue(p, qi, 1, id == F_NEXT);
            ui_toast(tr(id == F_NEXT ? TR_WILL_PLAY_NEXT : TR_ADDED_TO_QUEUE));
        } else if (id == F_PLAYLIST) {
            ui_playlist_pick_and_add(full, NULL, NULL);
        }
        core_free(qi);
    } else if (e->type == FS_ENTRY_DIR) {
        // Queue the folder's own files without opening it.
        folder_st_t *sub = core_calloc(1, sizeof *sub);
        if (!sub) return;
        core_strlcpy(sub->path, full, sizeof sub->path);
        load(sub);
        play_folder(sub, NULL, id != F_PLAY, id == F_NEXT);
        unload(sub);
        core_free(sub);
    }
}

static void f_menu(folder_st_t *st) {
    const fs_entry_t *e = entry(st, st->list.sel);
    if (!e || (e->type != FS_ENTRY_AUDIO && e->type != FS_ENTRY_DIR)) return;
    ui_sheet_item_t it[4];
    memset(it, 0, sizeof it);
    uint32_t n = 0;
    it[n].icon = ICON_PLAY;
    core_strlcpy(it[n].text, tr(TR_PLAY), sizeof it[n].text);
    it[n++].id = F_PLAY;
    it[n].icon = ICON_ARROW_RIGHT;
    core_strlcpy(it[n].text, tr(TR_PLAY_NEXT), sizeof it[n].text);
    it[n++].id = F_NEXT;
    it[n].icon = ICON_LIST_OL;
    core_strlcpy(it[n].text, tr(TR_ADD_TO_QUEUE), sizeof it[n].text);
    it[n++].id = F_QUEUE;
    if (e->type == FS_ENTRY_AUDIO) {
        it[n].icon = ICON_PLUS;
        core_strlcpy(it[n].text, tr(TR_ADD_TO_PLAYLIST), sizeof it[n].text);
        it[n++].id = F_PLAYLIST;
    }
    ui_sheet_open(e->name, it, n, 0, f_menu_cb, st);
}

static bool f_input(ui_screen_t *s, const ui_input_t *in) {
    folder_st_t *st = s->st;
    if (!st->list.built) return false;
    switch (in->type) {
    case UI_IN_ROTATE:
        ui_list_rotate(&st->list, in->steps);
        if (in->steps >= UI_FAST_STEPS || in->steps <= -UI_FAST_STEPS) {
            uint32_t letter = ui_list_selected_letter(&st->list);
            if (letter) overlay_letter(letter);
        }
        return true;
    case UI_IN_NEXT:
    case UI_IN_PREV:
        ui_list_letter_jump(&st->list, in->type == UI_IN_NEXT ? 1 : -1, f_letter_find, f_letter_at, st);
        return true;
    case UI_IN_SELECT: {
        if (st->list.sel < st->header) {
            play_folder(st, NULL, false, false);
            return true;
        }
        const fs_entry_t *e = entry(st, st->list.sel);
        if (!e) return true;
        char full[CORE_PATH_MAX];
        if (core_path_join(full, sizeof full, st->path, e->name) != CORE_OK) return true;
        if (e->type == FS_ENTRY_DIR)
            ui_push(&scr_folders_ops, full);
        else if (e->type == FS_ENTRY_AUDIO)
            play_folder(st, e->name, false, false);
        else
            ui_push(&scr_playlist_ops, full);
        return true;
    }
    case UI_IN_SELECT_LONG:
        f_menu(st);
        return true;
    default:
        return false;
    }
}

static void f_event(ui_screen_t *s, const core_event_t *ev) {
    folder_st_t *st = s->st;
    if (ev->type == EV_TRACK_CHANGED || ev->type == EV_PLAYER_STATE || ev->type == EV_NONE) ui_list_refresh(&st->list);
    if (ev->type == EV_STORAGE) {
        unload(st);
        ui_rebuild_visible();
    }
}

const ui_screen_ops_t scr_folders_ops = {
    .name = "folders",
    .state_size = sizeof(folder_st_t),
    .open = f_open,
    .build = f_build,
    .unbuild = f_unbuild,
    .input = f_input,
    .event = f_event,
    .close = f_close,
};
