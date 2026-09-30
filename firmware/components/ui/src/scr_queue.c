// SPDX-License-Identifier: Apache-2.0
// Play queue: jump to a track, remove it, save the queue as a playlist or clear it.
#include "ui_priv.h"

typedef struct {
    ui_title_t title;
    ui_list_t list;
    lv_obj_t *empty;
    uint32_t count;
    bool had_items;
} queue_st_t;

enum { Q_PLAY = 1, Q_REMOVE, Q_SAVE, Q_CLEAR };

// Title and artist of a queue entry: from the index when possible, else the file name.
static void describe(const queue_item_t *qi, char *title, size_t tn, char *artist, size_t an) {
    title[0] = artist[0] = '\0';
    library_t *lib = ui_library();
    if (qi->track_id != LIB_ID_NONE && lib) {
        lib_track_t *t = core_malloc(sizeof *t);
        if (t && library_get_track(lib, qi->track_id, t) == CORE_OK) {
            core_strlcpy(title, t->tags.title[0] ? t->tags.title : core_path_basename(t->path), tn);
            core_strlcpy(artist, t->tags.artist, an);
        }
        core_free(t);
        if (title[0]) return;
    }
    const char *base = core_path_basename(qi->path);
    core_strlcpy(title, base[0] ? base : tr(TR_UNKNOWN_TITLE), tn);
    char *dot = strrchr(title, '.');
    if (dot && dot != title) *dot = '\0';
}

static void q_fill(void *user, uint32_t index, ui_row_t *row) {
    (void)user;
    player_t *p = ui_player();
    queue_item_t *qi = core_malloc(sizeof *qi);
    if (!p || !qi || player_queue_get(p, index, qi) != CORE_OK) {
        core_free(qi);
        core_strlcpy(row->text, "…", sizeof row->text);
        return;
    }
    char artist[TAG_TEXT_MAX];
    describe(qi, row->text, sizeof row->text, artist, sizeof artist);
    core_strlcpy(row->value, artist, sizeof row->value);
    core_free(qi);
    const player_status_t *ps = ui_status();
    if (index == ps->queue_index) {
        row->icon = ps->state == PLAYER_PAUSED ? ICON_PAUSE : ICON_VOL_UP;
        row->flags |= UI_ROWF_MARK;
    } else if (index < ps->queue_index) {
        row->flags |= UI_ROWF_DIM;  // already played
    }
}

static uint32_t queue_count(void) {
    player_t *p = ui_player();
    return p ? player_queue_count(p) : 0;
}

static void q_title_right(queue_st_t *st) {
    char buf[40] = "";
    const player_status_t *ps = ui_status();
    if (st->count) {
        char a[16], b[16];
        snprintf(a, sizeof a, "%u", (unsigned)(ps->queue_index + 1));
        tr_number(st->count, b, sizeof b);
        snprintf(buf, sizeof buf, tr(TR_TRACK_OF_FMT), a, b);
    }
    ui_title_set_right(&st->title, buf);
}

static void q_open(ui_screen_t *s, const void *arg) {
    (void)arg;
    queue_st_t *st = s->st;
    st->count = queue_count();
    ui_list_init(&st->list, q_fill, st, UI_ROWS, true);
    st->list.count = st->count;
    st->list.sel = ui_status()->queue_index < st->count ? ui_status()->queue_index : 0;
    // Show the current track with some history above it.
    st->list.top = st->list.sel > 2 ? st->list.sel - 2 : 0;
}

static void q_build(ui_screen_t *s, lv_obj_t *root) {
    queue_st_t *st = s->st;
    st->count = queue_count();
    st->had_items = st->count > 0;
    ui_title_build(&st->title, root, tr(TR_QUEUE));
    if (st->count == 0) {
        st->empty = ui_empty_build(root, UI_TITLE_H, UI_CONTENT_H - UI_TITLE_H, ICON_LIST_OL, tr(TR_QUEUE_EMPTY),
                                   tr(TR_QUEUE_EMPTY_HINT));
        return;
    }
    st->empty = NULL;
    st->list.count = st->count;
    ui_list_build(&st->list, root, 0, UI_TITLE_H, UI_WIDTH);
    q_title_right(st);
}

static void q_unbuild(ui_screen_t *s) {
    queue_st_t *st = s->st;
    ui_list_unbuild(&st->list);
    st->empty = NULL;
}

static void clear_cb(void *user, bool ok) {
    (void)user;
    player_t *p = ui_player();
    if (ok && p) player_cmd_queue_clear(p);
}

static void q_menu_cb(void *user, int id, ui_sheet_item_t *item) {
    (void)item;
    queue_st_t *st = user;
    player_t *p = ui_player();
    if (!p) return;
    switch (id) {
    case Q_PLAY:
        player_cmd_queue_jump(p, st->list.sel);
        ui_open_now_playing();
        break;
    case Q_REMOVE:
        player_cmd_queue_remove(p, st->list.sel);
        break;
    case Q_SAVE: {
        char name[64];
        if (ui_queue_save_as_playlist(name, sizeof name) == CORE_OK)
            ui_toastf(tr(TR_QUEUE_SAVED_FMT), name);
        else
            ui_toast(tr(TR_SAVE_FAILED));
        break;
    }
    case Q_CLEAR:
        ui_dialog_open(tr(TR_CLEAR_QUEUE_CONFIRM), NULL, tr(TR_CLEAR_QUEUE), true, clear_cb, NULL);
        break;
    default:
        break;
    }
}

static void q_menu(queue_st_t *st) {
    ui_sheet_item_t it[4];
    memset(it, 0, sizeof it);
    it[0].icon = ICON_PLAY;
    core_strlcpy(it[0].text, tr(TR_PLAY), sizeof it[0].text);
    it[0].id = Q_PLAY;
    it[1].icon = ICON_XMARK;
    core_strlcpy(it[1].text, tr(TR_REMOVE), sizeof it[1].text);
    it[1].id = Q_REMOVE;
    it[2].icon = ICON_SAVE;
    core_strlcpy(it[2].text, tr(TR_SAVE_QUEUE), sizeof it[2].text);
    it[2].id = Q_SAVE;
    it[3].icon = ICON_TRASH;
    core_strlcpy(it[3].text, tr(TR_CLEAR_QUEUE), sizeof it[3].text);
    it[3].id = Q_CLEAR;
    char title[TAG_TEXT_MAX], artist[TAG_TEXT_MAX];
    title[0] = '\0';
    player_t *p = ui_player();
    queue_item_t *qi = core_malloc(sizeof *qi);
    if (p && qi && player_queue_get(p, st->list.sel, qi) == CORE_OK)
        describe(qi, title, sizeof title, artist, sizeof artist);
    core_free(qi);
    ui_sheet_open(title, it, 4, 0, q_menu_cb, st);
}

static bool q_input(ui_screen_t *s, const ui_input_t *in) {
    queue_st_t *st = s->st;
    if (st->count == 0) return false;
    switch (in->type) {
    case UI_IN_ROTATE:
        ui_list_rotate(&st->list, in->steps);
        return true;
    case UI_IN_SELECT: {
        player_t *p = ui_player();
        if (p) player_cmd_queue_jump(p, st->list.sel);
        ui_open_now_playing();
        return true;
    }
    case UI_IN_SELECT_LONG:
        q_menu(st);
        return true;
    default:
        return false;
    }
}

static void q_event(ui_screen_t *s, const core_event_t *ev) {
    queue_st_t *st = s->st;
    switch (ev->type) {
    case EV_NONE:
    case EV_QUEUE_CHANGED:
    case EV_TRACK_CHANGED:
    case EV_PLAYER_STATE: {
        uint32_t n = queue_count();
        if ((n > 0) != st->had_items) {
            st->count = n;
            ui_rebuild_visible();
            return;
        }
        st->count = n;
        ui_list_set_count(&st->list, n);
        q_title_right(st);
        break;
    }
    default:
        break;
    }
}

const ui_screen_ops_t scr_queue_ops = {
    .name = "queue",
    .state_size = sizeof(queue_st_t),
    .open = q_open,
    .build = q_build,
    .unbuild = q_unbuild,
    .input = q_input,
    .event = q_event,
};
