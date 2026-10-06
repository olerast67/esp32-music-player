// SPDX-License-Identifier: Apache-2.0
// UI core: screen stack, input routing, events from the core, periodic work and
// the screen timeout. Everything runs in the UI task (see ui.h).
#include <stdlib.h>

#include "ui_priv.h"

#define TAG "ui"
#define SPLASH_MS 900u
#define STORAGE_WAIT_MS 10000u    // the splash waits this long for the first card report at most
#define BATTERY_POLL_MS 5000u
#define LOW_BATTERY_SHUTDOWN_PCT 2u
#define LOW_BATTERY_HYST_PCT 2u   // the low-battery screen goes away above SHUTDOWN + HYST
#define LOW_BATTERY_WARN_PCT 10u
#define BOOK_SAVE_MS 30000u
#define BOOK_END_MS 5000u         // a chapter left this close to its end counts as finished
#define HOLD_PEEK_MS 1500u        // a key blocked by HOLD lights a dark screen this long
#define HOLD_PEEK_REST_MS 10000u  // and not again within this time (keys pressed in a bag)

typedef struct {
    const ui_model_t *model;
    lv_display_t *disp;
    lv_obj_t *scr, *content;
    ui_screen_t stack[UI_STACK_MAX];
    int depth;
    player_status_t status;
    battery_status_t battery;
    uint32_t now, last_input, last_progress, last_battery, splash_until, storage_deadline;
    uint32_t peek_until, peek_rest_until;  // screen lit by a key that HOLD blocked
    bool screen_on, hold, scanning, inited, warned_low, splash_pending, ticked;
    bool storage_pending;                  // boot: the first card report has not come yet
    uint32_t scan_seen, scan_total;
    uint32_t lib_gen;
    struct {
        char path[CORE_PATH_MAX];  // track the book state below refers to
        bool active;               // that track is an audiobook chapter
        lib_id_t album;            // its album (the book)
        uint32_t gen;              // library generation of that id
        uint32_t pos_ms, dur_ms;   // last position and duration seen while it played
        uint32_t saved_at;
    } book;
} ui_ctx_t;

static ui_ctx_t U;

// ---------------------------------------------------------------------------
// Shared state
// ---------------------------------------------------------------------------
const ui_model_t *ui_model(void) { return U.model; }
player_t *ui_player(void) { return (U.model && U.model->player) ? U.model->player() : NULL; }
library_t *ui_library(void) { return (U.model && U.model->library) ? U.model->library() : NULL; }
settings_t *ui_settings(void) { return (U.model && U.model->settings) ? U.model->settings() : NULL; }
uint32_t ui_now(void) { return U.now; }
bool ui_hold_active(void) { return U.hold; }
const battery_status_t *ui_battery(void) { return &U.battery; }
bool ui_scanning(void) { return U.scanning; }
uint32_t ui_library_gen(void) { return U.lib_gen; }

void ui_scan_progress(uint32_t *seen, uint32_t *total) {
    if (seen) *seen = U.scan_seen;
    if (total) *total = U.scan_total;
}

void ui_settings_save(void) {
    if (U.model && U.model->settings_changed) U.model->settings_changed();
    // DSP and output changes show up in the status bar and Now Playing right away.
    ui_status_refresh();
    status_update(false);
}

void ui_status_refresh(void) {
    player_t *p = ui_player();
    if (p)
        player_get_status(p, &U.status);
    else
        memset(&U.status, 0, sizeof U.status);
    // Where the audiobook chapter got to: needed after the player has moved on.
    if (U.book.active && U.status.path[0] && strcmp(U.status.path, U.book.path) == 0) {
        U.book.pos_ms = U.status.position_ms;
        U.book.dur_ms = U.status.duration_ms;
    }
}

const player_status_t *ui_status(void) { return &U.status; }

void ui_toast(const char *text) {
    if (U.inited) overlay_toast(text);
}

void ui_toastf(const char *fmt, ...) {
    char buf[192];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    ui_toast(buf);
}

// ---------------------------------------------------------------------------
// Screen stack
// ---------------------------------------------------------------------------
static int top_opaque_index(void) {
    for (int i = U.depth - 1; i >= 0; i--)
        if (!(U.stack[i].ops->flags & UI_SCR_MODAL)) return i;
    return 0;
}

static void apply_status_visibility(void) {
    if (U.depth == 0) return;
    const ui_screen_t *base = &U.stack[top_opaque_index()];
    status_set_visible(!(base->ops->flags & UI_SCR_FULL));
}

static void build_screen(ui_screen_t *s) {
    if (s->built) return;
    const ui_theme_colors_t *t = theme();
    bool modal = (s->ops->flags & UI_SCR_MODAL) != 0;
    bool full = (s->ops->flags & UI_SCR_FULL) != 0;
    lv_obj_t *parent = (modal || full) ? U.scr : U.content;
    s->root = lv_obj_create(parent);
    lv_obj_remove_style_all(s->root);
    lv_obj_set_scrollable(s->root, false);
    lv_obj_set_clickable(s->root, false);
    if (modal || full) {
        lv_obj_set_pos(s->root, 0, 0);
        lv_obj_set_size(s->root, UI_WIDTH, UI_HEIGHT);
    } else {
        lv_obj_set_pos(s->root, 0, 0);
        lv_obj_set_size(s->root, UI_WIDTH, UI_CONTENT_H);
    }
    if (!modal) {
        lv_obj_set_style_bg_color(s->root, t->bg, 0);
        lv_obj_set_style_bg_opa(s->root, LV_OPA_COVER, 0);
    }
    s->built = true;
    if (s->ops->build) s->ops->build(s, s->root);
}

static void unbuild_screen(ui_screen_t *s) {
    if (!s->built) return;
    if (s->ops->unbuild) s->ops->unbuild(s);
    if (s->root) lv_obj_delete(s->root);
    s->root = NULL;
    s->built = false;
}

static void build_visible(void) {
    for (int i = top_opaque_index(); i < U.depth; i++) build_screen(&U.stack[i]);
    apply_status_visibility();
    overlay_letter_hide();  // the letter belongs to the list that was on screen
}

// Remove the entry at index i (not the home screen), keeping the ones above it.
static void remove_at(int i) {
    ui_screen_t *s = &U.stack[i];
    unbuild_screen(s);
    if (s->ops->close) s->ops->close(s);
    core_free(s->st);
    memmove(&U.stack[i], &U.stack[i + 1], (size_t)(U.depth - i - 1) * sizeof(ui_screen_t));
    U.depth--;
    memset(&U.stack[U.depth], 0, sizeof(ui_screen_t));
}

// A system screen must appear even in a full stack: drop the oldest ordinary screen.
static bool evict_oldest(void) {
    for (int i = 1; i < U.depth; i++) {
        if (U.stack[i].ops->flags & UI_SCR_SYSTEM) continue;
        CORE_LOGW(TAG, "screen stack full, %s dropped", U.stack[i].ops->name);
        remove_at(i);
        return true;
    }
    return false;
}

bool ui_push(const ui_screen_ops_t *ops, const void *arg) {
    if (!ops) return false;
    // System screens and the dialogs opened over them (format, power menu) may use the
    // reserve; everything else stops short of it.
    bool system = (ops->flags & UI_SCR_SYSTEM) != 0;
    bool over_system = U.depth > 0 && (U.stack[top_opaque_index()].ops->flags & UI_SCR_SYSTEM);
    int limit = (system || over_system) ? UI_STACK_MAX : UI_STACK_MAX - UI_STACK_RESERVE;
    if (system && U.depth >= limit) evict_oldest();
    if (U.depth >= limit) {
        CORE_LOGW(TAG, "screen stack full, %s not opened", ops->name);
        return false;
    }
    void *st = core_calloc(1, ops->state_size ? ops->state_size : 1);
    if (!st) {
        CORE_LOGE(TAG, "no memory for screen %s", ops->name);
        return false;
    }
    ui_screen_t *s = &U.stack[U.depth++];
    memset(s, 0, sizeof *s);
    s->ops = ops;
    s->st = st;
    // open() runs first: arg may point into the state of the screen below, which
    // frees such buffers when it is unbuilt.
    if (ops->open) ops->open(s, arg);
    if (!(ops->flags & UI_SCR_MODAL)) {
        for (int i = U.depth - 2; i >= 0; i--) unbuild_screen(&U.stack[i]);
    }
    build_visible();
    return true;
}

static void destroy_top(void) {
    ui_screen_t *s = &U.stack[U.depth - 1];
    unbuild_screen(s);
    if (s->ops->close) s->ops->close(s);
    core_free(s->st);
    memset(s, 0, sizeof *s);
    U.depth--;
}

void ui_pop(void) {
    if (U.depth <= 1) return;
    destroy_top();
    build_visible();
}

void ui_pop_to_home(void) {
    if (U.depth <= 1) return;
    while (U.depth > 1) {
        const ui_screen_t *s = &U.stack[U.depth - 1];
        if (s->ops->flags & UI_SCR_SYSTEM) break;  // system screens stay until resolved
        destroy_top();
    }
    build_visible();
}

void ui_remove_if(ui_screen_pred_t pred, const void *user) {
    bool changed = false;
    for (int i = U.depth - 1; i >= 1; i--) {
        if (!pred(&U.stack[i], user)) continue;
        // Unbuild everything from here to the top, remove the entry, keep the rest.
        for (int j = U.depth - 1; j >= i; j--) unbuild_screen(&U.stack[j]);
        remove_at(i);
        changed = true;
    }
    if (changed) {
        for (int i = 0; i < U.depth; i++) unbuild_screen(&U.stack[i]);
        build_visible();
    }
}

void ui_each(void (*fn)(ui_screen_t *s, void *user), void *user) {
    for (int i = 0; i < U.depth; i++) fn(&U.stack[i], user);
}

bool ui_any(ui_screen_pred_t pred, const void *user) {
    for (int i = 0; i < U.depth; i++)
        if (pred(&U.stack[i], user)) return true;
    return false;
}

static bool match_ops(const ui_screen_t *s, const void *user) { return s->ops == user; }

void ui_pop_all_of(const ui_screen_ops_t *ops) { ui_remove_if(match_ops, ops); }

ui_screen_t *ui_top(void) { return U.depth ? &U.stack[U.depth - 1] : NULL; }

bool ui_is_top(const ui_screen_ops_t *ops) { return U.depth && U.stack[U.depth - 1].ops == ops; }

bool ui_in_stack(const ui_screen_ops_t *ops) {
    for (int i = 0; i < U.depth; i++)
        if (U.stack[i].ops == ops) return true;
    return false;
}

void ui_rebuild_visible(void) {
    for (int i = U.depth - 1; i >= 0; i--) unbuild_screen(&U.stack[i]);
    build_visible();
}

void ui_refresh_visible(void) {
    core_event_t ev;
    memset(&ev, 0, sizeof ev);
    ev.type = EV_NONE;
    for (int i = 0; i < U.depth; i++) {
        ui_screen_t *s = &U.stack[i];
        if (s->built && s->ops->event) s->ops->event(s, &ev);
    }
}

// ---------------------------------------------------------------------------
// Playback helpers
// ---------------------------------------------------------------------------
void ui_open_now_playing(void) {
    if (ui_is_top(&scr_now_ops)) return;
    if (ui_in_stack(&scr_now_ops)) {
        while (U.depth > 1 && !ui_is_top(&scr_now_ops)) destroy_top();
        build_visible();
        return;
    }
    ui_push(&scr_now_ops, NULL);
}

void ui_play_ids(const lib_id_t *ids, uint32_t n, uint32_t start, bool shuffle) {
    player_t *p = ui_player();
    if (!p || !ids || n == 0) return;
    player_cmd_play_tracks(p, ids, n, start < n ? start : 0, shuffle);
    ui_status_refresh();
    ui_open_now_playing();
}

void ui_play_items(const queue_item_t *items, uint32_t n, uint32_t start, bool shuffle) {
    player_t *p = ui_player();
    if (!p || !items || n == 0) return;
    player_cmd_play_items(p, items, n, start < n ? start : 0, shuffle);
    ui_status_refresh();
    ui_open_now_playing();
}

uint32_t ui_window_start(uint32_t total, uint32_t center, uint32_t max) {
    if (max == 0 || total <= max) return 0;
    if (center >= total) center = total - 1;
    uint32_t first = center > max / 2 ? center - max / 2 : 0;
    return first < total - max ? first : total - max;
}

void ui_sample_ids(lib_id_t *ids, uint32_t total, uint32_t want, uint32_t seed) {
    if (!ids || want >= total) return;
    uint32_t x = seed ? seed : 0x9E3779B9u;
    for (uint32_t i = 0; i < want; i++) {
        x ^= x << 13;  // xorshift32
        x ^= x >> 17;
        x ^= x << 5;
        uint32_t j = i + x % (total - i);
        lib_id_t t = ids[i];
        ids[i] = ids[j];
        ids[j] = t;
    }
}

void ui_shuffle_all(void) {
    library_t *lib = ui_library();
    uint32_t total = lib ? library_view_count(lib, LIB_VIEW_TRACKS, LIB_ID_NONE) : 0;
    if (total == 0) {
        ui_toast(tr(lib ? TR_LIBRARY_EMPTY_HINT : TR_NO_LIBRARY));
        return;
    }
    // The whole library (4 bytes per track in PSRAM), so a library longer than the queue
    // is sampled over all its tracks rather than its first titles A-Z.
    uint32_t cap = total;
    lib_id_t *ids = core_malloc(cap * sizeof(lib_id_t));
    if (!ids && total > PLAYER_QUEUE_MAX) {
        cap = PLAYER_QUEUE_MAX;
        ids = core_malloc(cap * sizeof(lib_id_t));
    }
    if (!ids) return;
    uint32_t n = library_view_track_ids(lib, LIB_VIEW_TRACKS, LIB_ID_NONE, ids, cap);
    if (n > cap) n = cap;
    uint32_t seed = ui_hash(U.status.path) ^ U.now * 2654435761u;
    if (n > PLAYER_QUEUE_MAX) {
        ui_sample_ids(ids, n, PLAYER_QUEUE_MAX, seed);
        n = PLAYER_QUEUE_MAX;
    }
    ui_play_ids(ids, n, n ? seed % n : 0, true);
    core_free(ids);
}

void ui_add_current_to_playlist(void) {
    const player_status_t *st = &U.status;
    if (st->queue_length == 0 || !st->path[0]) {
        ui_toast(tr(TR_NOTHING_PLAYING));
        return;
    }
    ui_playlist_pick_and_add(st->path, st->title, st->artist);
}

// ---------------------------------------------------------------------------
// Power menu (long Play)
// ---------------------------------------------------------------------------
enum { PWR_OFF = 1, PWR_REBOOT, PWR_SLEEP };

static void power_cb(void *user, int id, ui_sheet_item_t *item) {
    (void)user;
    (void)item;
    if (id == PWR_OFF && U.model->power_off) {
        player_t *p = ui_player();
        if (p) player_save_state(p);
        U.model->power_off();
    } else if (id == PWR_REBOOT && U.model->reboot) {
        player_t *p = ui_player();
        if (p) player_save_state(p);
        U.model->reboot();
    }
}

static void open_power_menu(void) {
    ui_sheet_item_t items[2];
    memset(items, 0, sizeof items);
    items[0].icon = ICON_POWER;
    core_strlcpy(items[0].text, tr(TR_POWER_OFF), sizeof items[0].text);
    items[0].id = PWR_OFF;
    items[1].icon = ICON_SYNC;
    core_strlcpy(items[1].text, tr(TR_REBOOT), sizeof items[1].text);
    items[1].id = PWR_REBOOT;
    ui_sheet_open(NULL, items, 2, 0, power_cb, NULL);
}

// ---------------------------------------------------------------------------
// Screen power
// ---------------------------------------------------------------------------
static void set_backlight(uint8_t pct) {
    if (U.model && U.model->set_backlight) U.model->set_backlight(pct);
}

bool ui_screen_is_on(void) { return U.screen_on; }

static void screen_light(void) {
    if (U.screen_on) return;
    U.screen_on = true;
    settings_t *s = ui_settings();
    ui_status_refresh();
    status_update(true);
    ui_refresh_visible();  // screens skipped their updates while dark
    set_backlight(s ? (s->brightness ? s->brightness : 1) : 50);
}

void ui_screen_wake(void) {
    U.last_input = U.now;
    U.peek_until = 0;
    screen_light();
}

static void screen_off(void) {
    if (!U.screen_on) return;
    U.screen_on = false;
    U.peek_until = 0;
    overlay_hide_all();
    set_backlight(0);
}

static void end_splash(void) {
    U.splash_until = 0;
    U.splash_pending = false;
    ui_system_hide(UI_SYS_SPLASH);
}

// A key blocked by HOLD is not user activity: it neither holds the screen on nor (through
// ui_input's result) the auto power-off. On a dark screen it shows the lock sign briefly,
// at most once per HOLD_PEEK_REST_MS, so the player does not look dead in the hand.
static void hold_blocked(void) {
    if (!U.screen_on) {
        if (U.peek_rest_until && (int32_t)(U.now - U.peek_rest_until) < 0) return;
        screen_light();
        U.peek_until = U.now + HOLD_PEEK_MS;
        if (!U.peek_until) U.peek_until = 1;
        U.peek_rest_until = U.peek_until + HOLD_PEEK_REST_MS;
        if (!U.peek_rest_until) U.peek_rest_until = 1;
    }
    overlay_hold(true);
}

// ---------------------------------------------------------------------------
// Input
// ---------------------------------------------------------------------------
static bool is_media_key(ui_input_type_t t) {
    return t == UI_IN_PLAY || t == UI_IN_NEXT || t == UI_IN_PREV || t == UI_IN_VOL_UP || t == UI_IN_VOL_DOWN ||
           t == UI_IN_NEXT_LONG || t == UI_IN_PREV_LONG;
}

static bool global_input(const ui_input_t *in) {
    player_t *p = ui_player();
    switch (in->type) {
    case UI_IN_PLAY:
        if (p) {
            if (U.status.queue_length == 0) {
                ui_toast(tr(TR_NOTHING_PLAYING_HINT));
            } else {
                player_cmd_toggle_pause(p);
            }
        }
        return true;
    case UI_IN_PLAY_LONG:
        open_power_menu();
        return true;
    case UI_IN_NEXT:
        if (p) player_cmd_next(p);
        return true;
    case UI_IN_PREV:
        if (p) player_cmd_prev(p);
        return true;
    case UI_IN_NEXT_LONG:
        if (p) player_cmd_seek_relative_ms(p, 10000);
        return true;
    case UI_IN_PREV_LONG:
        if (p) player_cmd_seek_relative_ms(p, -10000);
        return true;
    case UI_IN_VOL_UP:
        if (p) player_cmd_volume_step(p, 1);
        return true;
    case UI_IN_VOL_DOWN:
        if (p) player_cmd_volume_step(p, -1);
        return true;
    case UI_IN_BACK: {
        const ui_screen_t *t = ui_top();
        if (t && !(t->ops->flags & UI_SCR_SYSTEM)) ui_pop();
        return true;
    }
    case UI_IN_BACK_LONG:
        ui_pop_to_home();
        return true;
    default:
        return false;
    }
}

bool ui_input(const ui_input_t *in) {
    if (!U.inited || !in) return false;
    const settings_t *set = ui_settings();
    bool hold_key = in->type == UI_IN_HOLD_ON || in->type == UI_IN_HOLD_OFF;
    bool vol = in->type == UI_IN_VOL_UP || in->type == UI_IN_VOL_DOWN;
    if (U.hold && !hold_key && !(vol && set && set->hold_allows_volume)) {
        hold_blocked();
        return false;
    }
    U.last_input = U.now;
    U.peek_until = 0;  // a real key: the normal screen timeout runs from now
    if (U.splash_until || U.splash_pending) end_splash();
    if (hold_key) {
        U.hold = (in->type == UI_IN_HOLD_ON);
        if (U.screen_on) overlay_hold(U.hold);
        status_update(false);
        return true;
    }
    if (!U.screen_on) {
        // Media keys work with the screen off; any other key only wakes it.
        if (is_media_key(in->type))
            global_input(in);
        else
            ui_screen_wake();
        return true;
    }
    if (in->type == UI_IN_WAKE) return true;
    ui_screen_t *t = ui_top();
    if (!t || !t->ops->input || !t->ops->input(t, in)) global_input(in);
    return true;
}

// ---------------------------------------------------------------------------
// Audiobooks: remember where the listener is, so "Continue" finds the chapter
// and the position. The current chapter is saved on pause, on chapter change and
// every 30 s while playing. When the player leaves it, a chapter that ended or was
// skipped inside the same book is cleared; leaving the book for other music (or
// another book) keeps its position.
// ---------------------------------------------------------------------------
static bool book_track(const player_status_t *st, lib_id_t *album) {
    *album = LIB_ID_NONE;
    library_t *lib = ui_library();
    if (!lib || st->track_id == LIB_ID_NONE) return false;
    lib_track_t *t = core_malloc(sizeof *t);
    bool book = t && library_get_track(lib, st->track_id, t) == CORE_OK && t->tags.is_audiobook_hint;
    if (book) *album = t->album_id;
    core_free(t);
    return book;
}

static bool same_dir(const char *a, const char *b) {
    const char *sa = strrchr(a, '/'), *sb = strrchr(b, '/');
    return sa && sb && sa - a == sb - b && strncmp(a, b, (size_t)(sa - a)) == 0;
}

static void book_update(bool state_changed) {
    library_t *lib = ui_library();
    const player_status_t *st = &U.status;
    if (!lib) return;
    if (strcmp(st->path, U.book.path) != 0) {
        lib_id_t album = LIB_ID_NONE;
        bool book = st->queue_length > 0 && st->path[0] && book_track(st, &album);
        if (U.book.active && U.book.path[0]) {
            bool finished = U.book.dur_ms && U.book.pos_ms + BOOK_END_MS >= U.book.dur_ms;
            bool same_book = book && ((album != LIB_ID_NONE && album == U.book.album &&
                                       U.book.gen == ui_library_gen()) ||
                                      same_dir(st->path, U.book.path));
            // 0 deletes the entry; 1 ms still marks the chapter as started.
            uint32_t keep = U.book.pos_ms ? U.book.pos_ms : 1u;
            library_save_position(lib, U.book.path, (finished || same_book) ? 0u : keep);
        }
        core_strlcpy(U.book.path, st->path, sizeof U.book.path);
        U.book.active = book;
        U.book.album = album;
        U.book.gen = ui_library_gen();
        U.book.pos_ms = st->position_ms;
        U.book.dur_ms = st->duration_ms;
        state_changed = true;
    }
    // A stopped player (end of the queue, rewound to its first item) has not started anything.
    if (!U.book.active || !state_changed || st->state == PLAYER_STOPPED) return;
    library_save_position(lib, st->path, st->position_ms ? st->position_ms : 1u);
    U.book.saved_at = U.now;
}

// ---------------------------------------------------------------------------
// Events
// ---------------------------------------------------------------------------
static void handle_battery(void) {
    const battery_status_t *b = &U.battery;
    if (!b->present) return;
    // External power stops the shutdown (the platform's rule: charging or USB power; on Pro
    // "charging" comes from an averaged gauge rate and lags behind the cable).
    if (b->charging || b->usb_power) {
        U.warned_low = false;
        if (ui_system_visible(UI_SYS_LOW_BATTERY)) ui_system_hide(UI_SYS_LOW_BATTERY);
        return;
    }
    if (b->percent <= LOW_BATTERY_SHUTDOWN_PCT) {
        if (!ui_system_visible(UI_SYS_LOW_BATTERY)) ui_system_show(UI_SYS_LOW_BATTERY);
        return;
    }
    if (b->percent > LOW_BATTERY_SHUTDOWN_PCT + LOW_BATTERY_HYST_PCT && ui_system_visible(UI_SYS_LOW_BATTERY))
        ui_system_hide(UI_SYS_LOW_BATTERY);
    if (b->percent <= LOW_BATTERY_WARN_PCT && !U.warned_low) {
        U.warned_low = true;
        ui_toast(tr(TR_BATTERY_LOW_TOAST));
    }
}

void ui_on_event(const core_event_t *ev) {
    if (!U.inited || !ev) return;
    char buf[160];
    switch (ev->type) {
    case EV_PLAYER_STATE:
    case EV_TRACK_CHANGED:
        ui_status_refresh();
        book_update(ev->type == EV_PLAYER_STATE);
        break;
    case EV_POSITION:
    case EV_QUEUE_CHANGED:
        ui_status_refresh();
        break;
    case EV_VOLUME:
        ui_status_refresh();
        if (U.screen_on) overlay_volume(ev->f, U.status.volume_max_db);
        break;
    case EV_PLAYBACK_ERROR:
        snprintf(buf, sizeof buf, tr(TR_PLAYBACK_ERROR_FMT), ev->text[0] ? ev->text : "?");
        ui_toast(buf);
        break;
    case EV_SLEEP_TIMER:
        ui_status_refresh();
        if (ev->a == 0) ui_toast(tr(TR_SLEEP_FIRED));
        break;
    case EV_SCAN_PROGRESS:
        U.scanning = true;
        U.scan_seen = (uint32_t)ev->a;
        U.scan_total = (uint32_t)ev->b;
        break;
    case EV_SCAN_DONE: {
        bool was = U.scanning;
        U.scanning = false;
        if (was) {
            char n[48];
            tr_count(TR_TRACKS_FMT, (uint32_t)(ev->a > 0 ? ev->a : 0), n, sizeof n);
            snprintf(buf, sizeof buf, "%s: %s", tr(TR_SCAN_DONE), n);
            ui_toast(buf);
        }
        // New snapshot: ids changed. Library screens re-find their parents first.
        U.lib_gen++;
        ui_library_revalidate();
        break;
    }
    case EV_BATTERY:
        U.battery.present = true;
        U.battery.percent = (uint8_t)CORE_CLAMP(ev->a, 0, 100);
        U.battery.charging = ev->b != 0;
        U.battery.volts = ev->f;
        if (U.model->battery) {  // USB power is not in the event: take it from the full status
            battery_status_t b;
            memset(&b, 0, sizeof b);
            U.model->battery(&b);
            U.battery.usb_power = b.usb_power;
        }
        handle_battery();
        break;
    case EV_STORAGE:
        U.storage_pending = false;  // the first mount attempt is over
        U.storage_deadline = 0;
        // Another session (maybe another card): library screens find their parents first,
        // before hiding the system screens builds them again.
        U.lib_gen++;
        ui_library_revalidate();
        ui_cover_reset();  // the picture and a decode in flight may belong to the old card
        if (ev->a) {
            ui_system_hide(UI_SYS_NO_CARD);
            ui_system_hide(UI_SYS_CARD_ERROR);
        } else {
            end_splash();
            ui_system_show(ev->b ? UI_SYS_CARD_ERROR : UI_SYS_NO_CARD);
        }
        break;
    case EV_HEADPHONES: {
        // The platform pauses only wired playback that was running (U.status is still the
        // state before its pause command); anything else would make the toast a lie.
        const settings_t *s = ui_settings();
        if (!ev->a && U.status.state == PLAYER_PLAYING && (!s || s->mode == OUTPUT_MODE_WIRED))
            ui_toast(tr(TR_HEADPHONES_OUT));
        break;
    }
    case EV_HOLD:
        U.hold = ev->a != 0;
        if (U.screen_on) overlay_hold(U.hold);
        break;
    case EV_USB:
        if (ev->a) {
            U.storage_pending = false;  // the card is known: it is with the computer
            U.storage_deadline = 0;
            end_splash();
            ui_system_show(UI_SYS_USB);
        } else {
            ui_system_hide(UI_SYS_USB);
        }
        break;
    case EV_TOAST:
        ui_toast(ev->text);
        break;
    case EV_COVER_READY:
        ui_cover_ready(ev);  // before the screens: Now Playing shows what the cache holds
        break;
    default:
        break;
    }
    for (int i = 0; i < U.depth; i++) {
        ui_screen_t *s = &U.stack[i];
        if (s->built && s->ops->event) s->ops->event(s, ev);
    }
    status_update(false);
}

// ---------------------------------------------------------------------------
// Tick
// ---------------------------------------------------------------------------
void ui_tick(uint32_t now_ms) {
    if (!U.inited) return;
    U.now = now_ms;
    if (!U.ticked) {  // the clock may start anywhere: measure timeouts from the first tick
        U.ticked = true;
        U.last_input = now_ms;
        U.last_battery = now_ms;
    }
    if (U.splash_pending) {
        U.splash_pending = false;
        U.splash_until = now_ms + SPLASH_MS;
        if (U.splash_until == 0) U.splash_until = 1;
    }
    if (U.storage_pending) {
        if (!U.storage_deadline) {
            U.storage_deadline = now_ms + STORAGE_WAIT_MS;
            if (!U.storage_deadline) U.storage_deadline = 1;
        } else if ((int32_t)(now_ms - U.storage_deadline) >= 0) {
            // No card report in time: trust the storage state as it is now.
            U.storage_pending = false;
            U.storage_deadline = 0;
            storage_status_t st;
            memset(&st, 0, sizeof st);
            if (U.model->storage) U.model->storage(&st);
            if (!st.mounted && !ui_system_visible(UI_SYS_USB)) {
                end_splash();
                ui_system_show(UI_SYS_NO_CARD);
            }
        }
    }
    // The splash stays at least SPLASH_MS and until the card is known.
    if (U.splash_until && (int32_t)(now_ms - U.splash_until) >= 0 && !U.storage_pending) end_splash();
    if (now_ms - U.last_battery >= BATTERY_POLL_MS) {
        U.last_battery = now_ms;
        if (U.model->battery) {
            battery_status_t b;
            memset(&b, 0, sizeof b);
            U.model->battery(&b);
            U.battery = b;
            handle_battery();
        }
    }
    if (U.book.active && U.status.state == PLAYER_PLAYING && now_ms - U.book.saved_at >= BOOK_SAVE_MS) {
        ui_status_refresh();
        book_update(true);
    }
    if (U.peek_until && (int32_t)(now_ms - U.peek_until) >= 0) screen_off();  // HOLD peek is over
    if (now_ms - U.last_progress >= UI_PROGRESS_PERIOD_MS) {
        U.last_progress = now_ms;
        if (U.screen_on) {
            ui_status_refresh();
            for (int i = 0; i < U.depth; i++) {
                ui_screen_t *s = &U.stack[i];
                if (s->built && s->ops->tick) s->ops->tick(s, now_ms);
            }
            status_update(false);
        }
    }
    overlay_tick(now_ms);
    const settings_t *set = ui_settings();
    if (U.screen_on && !U.peek_until && set && set->screen_timeout_s > 0 && !U.splash_until && !U.splash_pending &&
        now_ms - U.last_input >= (uint32_t)set->screen_timeout_s * 1000u) {
        screen_off();
    }
}

// ---------------------------------------------------------------------------
// Settings
// ---------------------------------------------------------------------------
static void apply_look(void) {
    const settings_t *s = ui_settings();
    i18n_set_lang(s ? s->lang : LANG_RU);
    theme_set(s ? s->theme : THEME_DARK);
    const ui_theme_colors_t *t = theme();
    lv_obj_set_style_bg_color(U.scr, t->bg, 0);
    lv_obj_set_style_bg_opa(U.scr, LV_OPA_COVER, 0);
}

void ui_apply_settings(void) {
    if (!U.inited) return;
    ui_status_refresh();
    apply_look();
    status_restyle();
    overlay_restyle();
    ui_rebuild_visible();
    const settings_t *s = ui_settings();
    if (U.screen_on && s) set_backlight(s->brightness ? s->brightness : 1);
}

// ---------------------------------------------------------------------------
// Init
// ---------------------------------------------------------------------------
// Boot screens over the home screen. The service task mounts the card after the UI
// started, so "not mounted" here only means "not yet": the splash waits for the first
// EV_STORAGE (at most STORAGE_WAIT_MS) and a missing card is reported after that, in the
// language of the settings that come with the card.
static void boot_screens(void) {
    U.storage_pending = false;
    U.storage_deadline = 0;
    if (U.model->storage) {
        storage_status_t st;
        memset(&st, 0, sizeof st);
        U.model->storage(&st);
        U.storage_pending = !st.mounted;
    }
    ui_system_show(UI_SYS_SPLASH);
    U.splash_pending = true;
    U.splash_until = 0;
}

void ui_init(lv_display_t *disp, const ui_model_t *model) {
    memset(&U, 0, sizeof U);
    U.model = model;
    U.disp = disp;
    U.scr = lv_display_get_screen_active(disp);
    lv_obj_set_scrollable(U.scr, false);
    lv_obj_set_style_pad_all(U.scr, 0, 0);
    lv_obj_set_style_border_width(U.scr, 0, 0);
    apply_look();

    status_create(U.scr);
    U.content = lv_obj_create(U.scr);
    lv_obj_remove_style_all(U.content);
    lv_obj_set_scrollable(U.content, false);
    lv_obj_set_clickable(U.content, false);
    lv_obj_set_pos(U.content, 0, UI_STATUS_H);
    lv_obj_set_size(U.content, UI_WIDTH, UI_CONTENT_H);
    overlay_create();

    U.screen_on = true;
    U.inited = true;
    if (model->battery) model->battery(&U.battery);
    ui_status_refresh();

    ui_push(&scr_menu_ops, &ui_page_home);
    boot_screens();
    status_update(true);
    const settings_t *s = ui_settings();
    set_backlight(s ? (s->brightness ? s->brightness : 1) : 50);
}

// ---------------------------------------------------------------------------
// Debug / simulator hook
// ---------------------------------------------------------------------------
typedef struct {
    const char *name;
    const ui_screen_ops_t *ops;
    const void *arg;
    const ui_menu_page_t *parent;  // pushed first (music menu for library views)
    int sys;                       // >= 0: system screen kind
    int lib_view;                  // >= 0: library view
    tr_id_t lib_title;
} debug_screen_t;

bool ui_debug_open(const char *name) {
    if (!U.inited || !name) return false;
    if (strcmp(name, "boot") == 0) {
        // The start-up sequence again: home, splash, waiting for the card report.
        while (U.depth > 1) destroy_top();
        build_visible();
        boot_screens();
        return true;
    }
    static const debug_screen_t map[] = {
        {"home", NULL, NULL, NULL, -1, -1, TR_APP_NAME},
        {"now_playing", &scr_now_ops, NULL, NULL, -1, -1, TR_APP_NAME},
        {"music", &scr_menu_ops, &ui_page_music, NULL, -1, -1, TR_APP_NAME},
        {"artists", NULL, NULL, &ui_page_music, -1, LIB_VIEW_ARTISTS, TR_ARTISTS},
        {"albums", NULL, NULL, &ui_page_music, -1, LIB_VIEW_ALBUMS, TR_ALBUMS},
        {"tracks", NULL, NULL, &ui_page_music, -1, LIB_VIEW_TRACKS, TR_ALL_TRACKS},
        {"genres", NULL, NULL, &ui_page_music, -1, LIB_VIEW_GENRES, TR_GENRES},
        {"recent", NULL, NULL, &ui_page_music, -1, LIB_VIEW_RECENT, TR_RECENT},
        {"audiobooks", NULL, NULL, NULL, -1, LIB_VIEW_AUDIOBOOKS, TR_AUDIOBOOKS},
        {"folders", &scr_folders_ops, NULL, &ui_page_music, -1, -1, TR_APP_NAME},
        {"playlists", &scr_playlists_ops, NULL, NULL, -1, -1, TR_APP_NAME},
        {"queue", &scr_queue_ops, NULL, NULL, -1, -1, TR_APP_NAME},
        {"bluetooth", &scr_bt_ops, NULL, NULL, -1, -1, TR_APP_NAME},
        {"settings", &scr_menu_ops, &ui_page_settings, NULL, -1, -1, TR_APP_NAME},
        {"sound", &scr_menu_ops, &ui_page_sound, &ui_page_settings, -1, -1, TR_APP_NAME},
        {"eq", &scr_eq_ops, NULL, &ui_page_settings, -1, -1, TR_APP_NAME},
        {"display", &scr_menu_ops, &ui_page_display, &ui_page_settings, -1, -1, TR_APP_NAME},
        {"signal_path", &scr_signal_ops, NULL, &ui_page_settings, -1, -1, TR_APP_NAME},
        {"about", &scr_menu_ops, &ui_page_about, &ui_page_settings, -1, -1, TR_APP_NAME},
        {"wifi", &scr_wifi_ops, NULL, &ui_page_settings, -1, -1, TR_APP_NAME},
        {"card", &scr_menu_ops, &ui_page_card, &ui_page_settings, -1, -1, TR_APP_NAME},
        {"controls", &scr_menu_ops, &ui_page_controls, &ui_page_settings, -1, -1, TR_APP_NAME},
        {"system", &scr_menu_ops, &ui_page_system, &ui_page_settings, -1, -1, TR_APP_NAME},
        {"splash", NULL, NULL, NULL, UI_SYS_SPLASH, -1, TR_APP_NAME},
        {"no_card", NULL, NULL, NULL, UI_SYS_NO_CARD, -1, TR_APP_NAME},
        {"card_error", NULL, NULL, NULL, UI_SYS_CARD_ERROR, -1, TR_APP_NAME},
        {"usb", NULL, NULL, NULL, UI_SYS_USB, -1, TR_APP_NAME},
        {"low_battery", NULL, NULL, NULL, UI_SYS_LOW_BATTERY, -1, TR_APP_NAME},
        {"efuse", NULL, NULL, NULL, UI_SYS_EFUSE, -1, TR_APP_NAME},
    };
    for (size_t i = 0; i < CORE_ARRAY_SIZE(map); i++) {
        const debug_screen_t *d = &map[i];
        if (strcmp(d->name, name) != 0) continue;
        U.last_input = U.now;
        if (U.splash_until || U.splash_pending) end_splash();
        if (d->sys >= 0) {
            ui_system_show((ui_sys_kind_t)d->sys);
            return true;
        }
        // Start from the home screen with system screens and modals closed.
        while (U.depth > 1) destroy_top();
        build_visible();
        if (d->parent) ui_push(&scr_menu_ops, d->parent);
        if (d->lib_view >= 0) {
            ui_open_library((lib_view_t)d->lib_view, LIB_ID_NONE, tr(d->lib_title), LIB_ID_NONE);
        } else if (d->ops) {
            ui_push(d->ops, d->arg);
        }
        return true;
    }
    return false;
}

int ui_debug_depth(void) { return U.depth; }
