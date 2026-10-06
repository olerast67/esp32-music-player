// SPDX-License-Identifier: Apache-2.0
// Table-driven menus: the home screen, the Music menu and every settings page.
// A page is a static array of items; values and visibility come from callbacks,
// so the same engine draws submenus, toggles, choices, numbers and info rows.
#include "ui_priv.h"

#define MENU_MAX_ITEMS 24
#define MENU_LIVE_MS 1000u         // refresh period of pages with live values (About, Card)
#define MENU_PROGRESS_MS 500u      // scan progress redraws at most this often

typedef struct {
    const ui_menu_page_t *page;
    uint8_t map[MENU_MAX_ITEMS];
    uint8_t n;
    uint32_t refreshed_at;
    ui_title_t title;
    ui_list_t list;
} menu_st_t;

static void menu_remap(menu_st_t *st) {
    st->n = 0;
    for (uint8_t i = 0; i < st->page->count && st->n < MENU_MAX_ITEMS; i++) {
        const ui_menu_item_t *it = &st->page->items[i];
        if (it->visible && !it->visible()) continue;
        st->map[st->n++] = i;
    }
}

const char *ui_menu_choice_label(const ui_choice_def_t *def, uint32_t i, char *buf, size_t n) {
    if (!def->label) {
        snprintf(buf, n, "%u", (unsigned)i);
        return buf;
    }
    return def->label(i, buf, n);
}

static void menu_fill(void *user, uint32_t index, ui_row_t *row) {
    menu_st_t *st = user;
    if (index >= st->n) return;
    const ui_menu_item_t *it = &st->page->items[st->map[index]];
    row->icon = it->icon;
    core_strlcpy(row->text, tr(it->text), sizeof row->text);
    row->flags = it->row_flags;
    switch (it->kind) {
    case MI_SUBMENU:
    case MI_SCREEN:
    case MI_OPEN:
        row->kind = UI_ROW_SUBMENU;
        break;
    case MI_TOGGLE:
        row->kind = UI_ROW_TOGGLE;
        row->on = it->get ? it->get() : false;
        break;
    case MI_CHOICE:
        if (!it->value && it->target) {
            const ui_choice_def_t *d = it->target;
            char buf[64];
            core_strlcpy(row->value, ui_menu_choice_label(d, d->get ? d->get() : 0, buf, sizeof buf),
                         sizeof row->value);
        }
        break;
    case MI_NUMBER:
        if (!it->value && it->target) {
            const ui_menu_number_t *d = it->target;
            float v = d->get ? d->get() : 0.0f;
            if (d->format)
                d->format(v, row->value, sizeof row->value);
            else
                ui_fmt_float1(v, row->value, sizeof row->value);
        }
        break;
    case MI_INFO:
        row->flags |= UI_ROWF_VALUE_STRONG | UI_ROWF_VALUE_FIRST;
        break;
    default:
        break;
    }
    if (it->value) it->value(row->value, sizeof row->value);
}

static void menu_open(ui_screen_t *s, const void *arg) {
    menu_st_t *st = s->st;
    st->page = arg ? (const ui_menu_page_t *)arg : &ui_page_home;
    menu_remap(st);
    ui_list_init(&st->list, menu_fill, st, UI_ROWS, st->page->icons);
    st->list.count = st->n;
}

static void menu_build(ui_screen_t *s, lv_obj_t *root) {
    menu_st_t *st = s->st;
    menu_remap(st);
    ui_title_build(&st->title, root, tr(st->page->title));
    st->list.count = st->n;
    ui_list_build(&st->list, root, 0, UI_TITLE_H, UI_WIDTH);
}

static void menu_unbuild(ui_screen_t *s) {
    menu_st_t *st = s->st;
    ui_list_unbuild(&st->list);
    memset(&st->title, 0, sizeof st->title);
}

static void menu_refresh(menu_st_t *st) {
    st->refreshed_at = ui_now();
    // Keep the selected item selected when rows appear or disappear.
    uint8_t sel_item = st->list.sel < st->n ? st->map[st->list.sel] : 0xFF;
    menu_remap(st);
    for (uint8_t i = 0; i < st->n; i++) {
        if (st->map[i] == sel_item) {
            st->list.sel = i;
            break;
        }
    }
    ui_list_set_count(&st->list, st->n);
}

static void number_apply(void *user, float v) {
    const ui_menu_number_t *d = user;
    if (d->set) d->set(v);
}

void ui_menu_number_open(const ui_menu_number_t *d) {
    ui_number_def_t def;
    memset(&def, 0, sizeof def);
    def.title = tr(d->title);
    def.min = d->min;
    def.max = d->max;
    def.step = d->step;
    def.value = d->get ? d->get() : d->min;
    def.format = d->format;
    def.apply = number_apply;
    def.user = (void *)d;
    ui_number_open(&def);
}

static void choice_apply(void *user, uint32_t index) {
    const ui_choice_def_t *d = user;
    if (d->set) d->set(index);
    ui_refresh_visible();
}

void ui_menu_choice_open(const ui_choice_def_t *d) {
    uint32_t n = d->dyn_count ? d->dyn_count() : d->count;
    if (n == 0) return;
    if (n > 64) n = 64;
    // Labels live only until ui_choice_open() copies them into the sheet.
    char (*bufs)[72] = core_malloc(n * sizeof *bufs);
    const char **labels = core_malloc(n * sizeof *labels);
    if (bufs && labels) {
        for (uint32_t i = 0; i < n; i++) labels[i] = ui_menu_choice_label(d, i, bufs[i], sizeof bufs[i]);
        ui_choice_open(tr(d->title), labels, n, d->get ? d->get() : 0, choice_apply, (void *)d);
    }
    core_free(labels);
    core_free(bufs);
}

static void menu_activate(menu_st_t *st) {
    if (st->list.sel >= st->n) return;
    const ui_menu_item_t *it = &st->page->items[st->map[st->list.sel]];
    switch (it->kind) {
    case MI_SUBMENU:
        ui_push(&scr_menu_ops, it->target);
        break;
    case MI_SCREEN:
        ui_push((const ui_screen_ops_t *)it->target, it->arg);
        break;
    case MI_ACTION:
    case MI_OPEN:
        if (it->action) it->action();
        break;
    case MI_TOGGLE:
        if (it->set && it->get) it->set(!it->get());
        menu_refresh(st);
        break;
    case MI_CHOICE:
        if (it->target) ui_menu_choice_open(it->target);
        break;
    case MI_NUMBER:
        if (it->target) ui_menu_number_open(it->target);
        break;
    default:
        break;
    }
}

static bool menu_input(ui_screen_t *s, const ui_input_t *in) {
    menu_st_t *st = s->st;
    switch (in->type) {
    case UI_IN_ROTATE:
        ui_list_rotate(&st->list, in->steps);
        return true;
    case UI_IN_SELECT:
        menu_activate(st);
        return true;
    default:
        return false;
    }
}

static void menu_event(ui_screen_t *s, const core_event_t *ev) {
    menu_st_t *st = s->st;
    switch (ev->type) {
    case EV_NONE:
    case EV_PLAYER_STATE:
    case EV_TRACK_CHANGED:
    case EV_QUEUE_CHANGED:
    case EV_SCAN_DONE:
    case EV_MODE_CHANGED:
    case EV_BT_STATE:
    case EV_WIFI_STATE:
    case EV_STORAGE:
    case EV_SLEEP_TIMER:
    case EV_BATTERY:
        menu_refresh(st);
        break;
    case EV_SCAN_PROGRESS:
        // "Library: 1200 of 5000" on the Card page, "Loading" on the home screen.
        if (ui_now() - st->refreshed_at >= MENU_PROGRESS_MS) menu_refresh(st);
        break;
    default:
        break;
    }
}

static void menu_tick(ui_screen_t *s, uint32_t now) {
    menu_st_t *st = s->st;
    if (st->page->live && now - st->refreshed_at >= MENU_LIVE_MS) menu_refresh(st);
}

const ui_screen_ops_t scr_menu_ops = {
    .name = "menu",
    .state_size = sizeof(menu_st_t),
    .open = menu_open,
    .build = menu_build,
    .unbuild = menu_unbuild,
    .input = menu_input,
    .event = menu_event,
    .tick = menu_tick,
};

// ---------------------------------------------------------------------------
// Home
// ---------------------------------------------------------------------------
static bool has_queue(void) { return ui_status()->queue_length > 0; }

static void v_music(char *out, size_t n) {
    library_t *lib = ui_library();
    if (lib && library_track_count(lib) > 0)
        tr_number(library_track_count(lib), out, n);
    else if (ui_scanning())
        core_strlcpy(out, tr(TR_LOADING), n);
}

static void v_queue(char *out, size_t n) {
    uint32_t q = ui_status()->queue_length;
    if (q) tr_number(q, out, n);
}

static void v_now(char *out, size_t n) {
    const player_status_t *st = ui_status();
    if (st->state == PLAYER_PAUSED) core_strlcpy(out, tr(TR_PAUSED), n);
}

static void v_bt(char *out, size_t n) {
    const settings_t *s = ui_settings();
    if (!s || s->mode != OUTPUT_MODE_BLUETOOTH) {
        core_strlcpy(out, tr(TR_OFF), n);
        return;
    }
    bt_status_t bt;
    memset(&bt, 0, sizeof bt);
    if (ui_model()->bt_status) ui_model()->bt_status(&bt);
    if (bt.state == BT_STATE_CONNECTED && bt.device_name[0])
        core_strlcpy(out, bt.device_name, n);
    else if (bt.state == BT_STATE_CONNECTING)
        core_strlcpy(out, tr(TR_BT_CONNECTING), n);
    else
        core_strlcpy(out, tr(TR_BT_DISCONNECTED), n);
}

static void v_books(char *out, size_t n) {
    library_t *lib = ui_library();
    uint32_t c = lib ? library_view_count(lib, LIB_VIEW_AUDIOBOOKS, LIB_ID_NONE) : 0;
    if (c) tr_number(c, out, n);
}

static void open_now(void) { ui_open_now_playing(); }
static void open_books(void) { ui_open_library(LIB_VIEW_AUDIOBOOKS, LIB_ID_NONE, tr(TR_AUDIOBOOKS), LIB_ID_NONE); }

static const ui_menu_item_t home_items[] = {
    {.icon = ICON_PLAY_CIRCLE, .text = TR_NOW_PLAYING, .kind = MI_OPEN, .action = open_now, .value = v_now,
     .visible = has_queue},
    {.icon = ICON_MUSIC, .text = TR_MUSIC, .kind = MI_SUBMENU, .target = &ui_page_music, .value = v_music},
    {.icon = ICON_LIST, .text = TR_PLAYLISTS, .kind = MI_SCREEN, .target = &scr_playlists_ops},
    {.icon = ICON_BOOK, .text = TR_AUDIOBOOKS, .kind = MI_OPEN, .action = open_books, .value = v_books},
    {.icon = ICON_LIST_OL, .text = TR_QUEUE, .kind = MI_SCREEN, .target = &scr_queue_ops, .value = v_queue},
    {.icon = ICON_BLUETOOTH, .text = TR_BLUETOOTH, .kind = MI_SCREEN, .target = &scr_bt_ops, .value = v_bt},
    {.icon = ICON_COG, .text = TR_SETTINGS, .kind = MI_SUBMENU, .target = &ui_page_settings},
};

const ui_menu_page_t ui_page_home = {TR_APP_NAME, home_items, CORE_ARRAY_SIZE(home_items), true, false};

// ---------------------------------------------------------------------------
// Music
// ---------------------------------------------------------------------------
static void count_view(lib_view_t view, char *out, size_t n) {
    library_t *lib = ui_library();
    uint32_t c = lib ? library_view_count(lib, view, LIB_ID_NONE) : 0;
    if (c) tr_number(c, out, n);
}

static void v_artists(char *out, size_t n) { count_view(LIB_VIEW_ARTISTS, out, n); }
static void v_albums(char *out, size_t n) { count_view(LIB_VIEW_ALBUMS, out, n); }
static void v_tracks(char *out, size_t n) { count_view(LIB_VIEW_TRACKS, out, n); }
static void v_genres(char *out, size_t n) { count_view(LIB_VIEW_GENRES, out, n); }

static void open_artists(void) { ui_open_library(LIB_VIEW_ARTISTS, LIB_ID_NONE, tr(TR_ARTISTS), LIB_ID_NONE); }
static void open_albums(void) { ui_open_library(LIB_VIEW_ALBUMS, LIB_ID_NONE, tr(TR_ALBUMS), LIB_ID_NONE); }
static void open_tracks(void) { ui_open_library(LIB_VIEW_TRACKS, LIB_ID_NONE, tr(TR_ALL_TRACKS), LIB_ID_NONE); }
static void open_genres(void) { ui_open_library(LIB_VIEW_GENRES, LIB_ID_NONE, tr(TR_GENRES), LIB_ID_NONE); }
static void open_recent(void) { ui_open_library(LIB_VIEW_RECENT, LIB_ID_NONE, tr(TR_RECENT), LIB_ID_NONE); }

static const ui_menu_item_t music_items[] = {
    {.icon = ICON_SHUFFLE, .text = TR_SHUFFLE_ALL, .kind = MI_ACTION, .action = ui_shuffle_all},
    {.icon = ICON_USER, .text = TR_ARTISTS, .kind = MI_OPEN, .action = open_artists, .value = v_artists},
    {.icon = ICON_DISC, .text = TR_ALBUMS, .kind = MI_OPEN, .action = open_albums, .value = v_albums},
    {.icon = ICON_MUSIC, .text = TR_ALL_TRACKS, .kind = MI_OPEN, .action = open_tracks, .value = v_tracks},
    {.icon = ICON_GUITAR, .text = TR_GENRES, .kind = MI_OPEN, .action = open_genres, .value = v_genres},
    {.icon = ICON_FOLDER, .text = TR_FOLDERS, .kind = MI_SCREEN, .target = &scr_folders_ops},
    {.icon = ICON_HISTORY, .text = TR_RECENT, .kind = MI_OPEN, .action = open_recent},
};

const ui_menu_page_t ui_page_music = {TR_MUSIC, music_items, CORE_ARRAY_SIZE(music_items), true, false};
