// SPDX-License-Identifier: Apache-2.0
// Internal interfaces of the UI component: screen stack, shared state, widgets and
// helpers. Nothing here is visible outside components/ui.
#pragma once

#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "core/base.h"
#include "core/fsbrowse.h"
#include "core/library.h"
#include "core/player.h"
#include "core/playlist.h"
#include "core/settings.h"
#include "theme.h"
#include "ui/i18n.h"
#include "ui/ui.h"

#ifdef __cplusplus
extern "C" {
#endif

// ---------------------------------------------------------------------------
// Grid (docs/ARCHITECTURE.md): status bar 20 px, title 24 px, rows 28 px x 7,
// margins 8 px, 8 px between icon and text.
// ---------------------------------------------------------------------------
#define UI_STATUS_H 20
#define UI_TITLE_H 24
#define UI_ROW_H 28
#define UI_ROWS 7
#define UI_PAD 8
#define UI_GAP 8
#define UI_ICON_W 20
#define UI_CONTENT_H (UI_HEIGHT - UI_STATUS_H)
#define UI_LIST_MAX_ROWS 8

#define UI_TOAST_MS 2200u
#define UI_VOLUME_OVERLAY_MS 1400u
#define UI_LETTER_OVERLAY_MS 650u
#define UI_HOLD_OVERLAY_MS 1100u
#define UI_PROGRESS_PERIOD_MS 250u  // 4 Hz status and progress refresh
#define UI_FAST_STEPS 4             // |steps| at or above this show the letter overlay on sorted lists

// Screen stack. Ordinary screens stop UI_STACK_RESERVE entries short of the end, so a
// system screen (no card, low battery) and its dialogs can always be shown.
#define UI_STACK_MAX 20
#define UI_STACK_RESERVE 4

// Wheel steps for value editors. UI_IN_ROTATE carries steps accelerated for lists (up to
// 64 per event); a volume or a gain must not jump by tens of dB on a quick flick, so an
// editor takes at most max steps per event (one event is one or a few detents).
static inline int32_t ui_value_steps(int32_t steps, int32_t max) { return CORE_CLAMP(steps, -max, max); }

// ---------------------------------------------------------------------------
// Text helpers (ui_text.c)
// ---------------------------------------------------------------------------
#define UI_ELLIPSIS "\xE2\x80\xA6"  // U+2026
#define UI_MINUS "\xE2\x88\x92"     // U+2212
#define UI_MIDDOT "\xC2\xB7"        // U+00B7
#define UI_NBSP "\xC2\xA0"          // U+00A0

size_t ui_utf8_next(const char *s, uint32_t *cp);  // bytes consumed (0 at the terminator)
int32_t ui_text_width(const lv_font_t *font, const char *s);
// Replace broken UTF-8 sequences in place by '?' (length unchanged).
void ui_text_sanitize(char *s);
// Copy src to dst so it fits max_w pixels; cuts at a code point and appends "…".
// Returns true when the text was shortened.
bool ui_text_fit(const lv_font_t *font, const char *src, int32_t max_w, char *dst, size_t dst_size);
// Word-wrap src into at most max_lines lines ('\n' separated); the last line gets "…"
// when text remains. Returns the number of lines.
int ui_text_wrap(const lv_font_t *font, const char *src, int32_t max_w, int max_lines, char *dst, size_t dst_size);
// Index letter of a name for the jump overlay: '#', 'A'..'Z', 'А'..'Я' (Ё folds to Е).
uint32_t ui_text_letter(const char *s);
uint32_t ui_letter_normalize(uint32_t cp);  // any code point -> one of the overlay letters
void ui_letter_utf8(uint32_t letter, char out[5]);
uint32_t ui_hash(const char *s);
// Set a label's text only when it differs (avoids relayout and redraw).
void ui_set_text(lv_obj_t *label, const char *text);

// Formatting in the current language.
void ui_fmt_db(float db, char *out, size_t n);       // "−18 дБ", "0 дБ", "−6,5 дБ"
void ui_fmt_db_gain(float db, char *out, size_t n);  // "+2,5 дБ", "−3 дБ" (always signed)
void ui_fmt_rate(uint32_t hz, char *out, size_t n);  // "44,1 кГц"
void ui_fmt_rate_num(uint32_t hz, char *out, size_t n);  // "44.1", "96" (for "24/96")
void ui_fmt_format_short(codec_id_t codec, const audio_format_t *fmt, uint32_t kbps, char *out, size_t n);
void ui_fmt_bytes(uint64_t bytes, char *out, size_t n);  // "12,4 ГБ"
void ui_fmt_percent(unsigned p, char *out, size_t n);    // "87 %" / "87%"
void ui_fmt_float1(float v, char *out, size_t n);        // "4,5" / "4.5"
const char *ui_codec_name(codec_id_t c);

// ---------------------------------------------------------------------------
// Screen stack (ui.c)
// ---------------------------------------------------------------------------
enum {
    UI_SCR_MODAL = 1u << 0,      // drawn over the screen below (sheet, dialog, editor)
    UI_SCR_FULL = 1u << 1,       // hides the status bar (splash, system screens)
    UI_SCR_SYSTEM = 1u << 2,     // BACK and BACK_LONG do not close it
};

typedef struct ui_screen ui_screen_t;

typedef struct {
    const char *name;
    uint16_t state_size;  // zeroed per-instance state, freed on close
    uint8_t flags;
    void (*open)(ui_screen_t *s, const void *arg);   // once after push
    void (*build)(ui_screen_t *s, lv_obj_t *root);   // every time it becomes visible
    void (*unbuild)(ui_screen_t *s);                 // before its objects are deleted
    bool (*input)(ui_screen_t *s, const ui_input_t *in);
    void (*event)(ui_screen_t *s, const core_event_t *ev);
    void (*tick)(ui_screen_t *s, uint32_t now_ms);   // UI_PROGRESS_PERIOD_MS while visible
    void (*close)(ui_screen_t *s);                   // once before pop
} ui_screen_ops_t;

struct ui_screen {
    const ui_screen_ops_t *ops;
    lv_obj_t *root;
    void *st;
    bool built;
};

bool ui_push(const ui_screen_ops_t *ops, const void *arg);  // false when the stack is full
void ui_each(void (*fn)(ui_screen_t *s, void *user), void *user);  // every screen, built or not
void ui_pop(void);
void ui_pop_to_home(void);
void ui_pop_all_of(const ui_screen_ops_t *ops);    // remove every instance (e.g. a system screen)
typedef bool (*ui_screen_pred_t)(const ui_screen_t *s, const void *user);
void ui_remove_if(ui_screen_pred_t pred, const void *user);  // never removes the home screen
bool ui_any(ui_screen_pred_t pred, const void *user);
bool ui_is_top(const ui_screen_ops_t *ops);
bool ui_in_stack(const ui_screen_ops_t *ops);
ui_screen_t *ui_top(void);
int ui_debug_depth(void);                          // stack depth (tests)
void ui_rebuild_visible(void);                     // rebuild visible screens (language, theme)
void ui_refresh_visible(void);                     // send EV_NONE-like refresh to visible screens

// Shared state
const ui_model_t *ui_model(void);
player_t *ui_player(void);
library_t *ui_library(void);
settings_t *ui_settings(void);
void ui_settings_save(void);                       // model->settings_changed()
const player_status_t *ui_status(void);            // cached, refreshed at 4 Hz and on player events
void ui_status_refresh(void);
uint32_t ui_now(void);
bool ui_hold_active(void);
const battery_status_t *ui_battery(void);          // cached, refreshed every few seconds and on EV_BATTERY
bool ui_scanning(void);                            // library scan in progress (EV_SCAN_PROGRESS seen)
void ui_scan_progress(uint32_t *seen, uint32_t *total);
// Library generation: grows on EV_SCAN_DONE and EV_STORAGE. Library ids are valid for one
// snapshot only (core/library.h), so anything that keeps ids compares generations.
uint32_t ui_library_gen(void);
void ui_toast(const char *text);
void ui_toastf(const char *fmt, ...)
#if defined(__GNUC__)
    __attribute__((format(printf, 1, 2)))
#endif
    ;
// Queue windows. The player keeps at most PLAYER_QUEUE_MAX entries: a longer list is
// queued as a window of max entries around the chosen one. Returns the first index.
uint32_t ui_window_start(uint32_t total, uint32_t center, uint32_t max);
// Random sample for "shuffle all" on a list longer than the queue: moves want distinct
// entries picked uniformly from the whole array to its front (partial Fisher-Yates).
void ui_sample_ids(lib_id_t *ids, uint32_t total, uint32_t want, uint32_t seed);
// Common playback actions that also open Now Playing.
void ui_play_ids(const lib_id_t *ids, uint32_t n, uint32_t start, bool shuffle);
void ui_play_items(const queue_item_t *items, uint32_t n, uint32_t start, bool shuffle);
void ui_open_now_playing(void);
// Quick actions shared by several screens.
void ui_add_current_to_playlist(void);
void ui_shuffle_all(void);

// ---------------------------------------------------------------------------
// Status bar (w_status.c)
// ---------------------------------------------------------------------------
void status_create(lv_obj_t *parent);
void status_restyle(void);
void status_update(bool force);  // cheap; only changed labels are touched
void status_set_visible(bool visible);

// ---------------------------------------------------------------------------
// Title bar (w_title.c)
// ---------------------------------------------------------------------------
typedef struct {
    lv_obj_t *bar, *label, *right;
    char text[TAG_TEXT_MAX + 16];
} ui_title_t;

void ui_title_build(ui_title_t *t, lv_obj_t *root, const char *text);
void ui_title_set(ui_title_t *t, const char *text);
void ui_title_set_right(ui_title_t *t, const char *text);  // dim counter on the right ("12 из 148")

// ---------------------------------------------------------------------------
// Virtual list (w_list.c). Only visible rows exist as objects; the provider fills
// rows on demand. State (count/top/sel) survives unbuild/build.
// ---------------------------------------------------------------------------
enum { UI_ROW_PLAIN = 0, UI_ROW_SUBMENU, UI_ROW_TOGGLE, UI_ROW_CHECK };

enum {
    UI_ROWF_DIM = 1u << 0,           // hint or disabled row
    UI_ROWF_MARK = 1u << 1,          // icon/lead in accent (now playing)
    UI_ROWF_VALUE_STRONG = 1u << 2,  // value in the body font and text colour (info rows)
    UI_ROWF_VALUE_FIRST = 1u << 3,   // value keeps its width, text is shortened first
    UI_ROWF_VALUE_GOOD = 1u << 4,    // value in the "good" colour
    UI_ROWF_VALUE_WARN = 1u << 5,    // value in the "warn" colour
    UI_ROWF_TEXT_GOOD = 1u << 6,     // text in the "good" colour
    UI_ROWF_INDENT = 1u << 7,        // indented sub-row (signal path stages)
    UI_ROWF_ACCENT_TEXT = 1u << 8,   // action row (text and icon in accent)
};

#define UI_ROW_TEXT_MAX 200
#define UI_ROW_VALUE_MAX 72

typedef struct {
    const char *icon;               // glyph string, NULL = none
    char lead[12];                  // short text in the icon column (track number) when icon == NULL
    char text[UI_ROW_TEXT_MAX];
    char value[UI_ROW_VALUE_MAX];
    uint8_t kind;                   // UI_ROW_*
    bool on;                        // toggle state, check mark visible
    uint16_t flags;                 // UI_ROWF_*
    uint32_t letter;                // sort letter for the jump overlay (0 = none)
} ui_row_t;

typedef void (*ui_list_fill_fn)(void *user, uint32_t index, ui_row_t *row);

typedef struct {
    lv_obj_t *bg, *icon, *lead, *text, *value, *sw, *knob;
    uint32_t index;   // shown row, UINT32_MAX when empty
    uint32_t letter;
    bool selected;
} ui_list_slot_t;

typedef struct {
    ui_list_fill_fn fill;
    void *user;
    uint8_t rows;
    bool icons;       // reserve the icon column
    bool readonly;    // no selection bar, rotation scrolls
    bool inset;       // rows inset for sheets
    uint32_t count, top, sel;
    lv_obj_t *cont, *thumb;
    int32_t width;
    ui_list_slot_t slot[UI_LIST_MAX_ROWS];
    bool built;
} ui_list_t;

void ui_list_init(ui_list_t *l, ui_list_fill_fn fill, void *user, uint8_t rows, bool icons);
void ui_list_build(ui_list_t *l, lv_obj_t *parent, int32_t x, int32_t y, int32_t w);
void ui_list_unbuild(ui_list_t *l);
void ui_list_set_count(ui_list_t *l, uint32_t count);   // clamps and refreshes
void ui_list_select(ui_list_t *l, uint32_t index);      // scrolls into view
bool ui_list_rotate(ui_list_t *l, int32_t steps);       // true when the selection moved
void ui_list_refresh(ui_list_t *l);                     // refill visible rows
void ui_list_refresh_row(ui_list_t *l, uint32_t index);
uint32_t ui_list_selected_letter(const ui_list_t *l);
void ui_list_restyle(ui_list_t *l);
// Jump to the previous/next letter group. find(user, letter) returns the first index
// whose letter is >= letter. Shows the letter overlay. Returns true when moved.
typedef uint32_t (*ui_letter_find_fn)(void *user, uint32_t letter);
typedef uint32_t (*ui_letter_at_fn)(void *user, uint32_t index);
bool ui_list_letter_jump(ui_list_t *l, int dir, ui_letter_find_fn find, ui_letter_at_fn at, void *user);

// Empty-state text centred in an area (icon + message + optional hint).
lv_obj_t *ui_empty_build(lv_obj_t *parent, int32_t y, int32_t h, const char *icon, const char *text,
                         const char *hint);

// ---------------------------------------------------------------------------
// Overlays on lv_layer_top (w_overlay.c)
// ---------------------------------------------------------------------------
void overlay_create(void);
void overlay_restyle(void);
void overlay_tick(uint32_t now_ms);
void overlay_volume(float db, float max_db);
void overlay_toast(const char *text);
void overlay_hold(bool on);
void overlay_letter(uint32_t letter);
void overlay_letter_hide(void);
void overlay_hide_all(void);
bool overlay_letter_visible(void);
bool overlay_hold_visible(void);
const char *overlay_toast_text(void);  // text of the toast on screen, NULL when none (tests)

// ---------------------------------------------------------------------------
// Modal widgets (w_sheet.c, w_dialog.c, w_editor.c)
// ---------------------------------------------------------------------------
#define UI_SHEET_MAX_ITEMS 24

typedef struct {
    const char *icon;
    char text[96];
    char value[48];
    uint8_t kind;      // UI_ROW_*
    bool on;
    bool keep_open;    // selecting keeps the sheet open (toggles in the quick menu)
    bool disabled;
    int id;
} ui_sheet_item_t;

// Called after the sheet closes (or with the sheet still open for keep_open items; the
// callback may then edit *item and the row is redrawn).
typedef void (*ui_sheet_cb_t)(void *user, int id, ui_sheet_item_t *item);
void ui_sheet_open(const char *title, const ui_sheet_item_t *items, uint32_t n, uint32_t sel, ui_sheet_cb_t cb,
                   void *user);

// Choice list with a check mark on the current option.
typedef void (*ui_choice_cb_t)(void *user, uint32_t index);
void ui_choice_open(const char *title, const char *const *labels, uint32_t n, uint32_t current, ui_choice_cb_t cb,
                    void *user);

typedef void (*ui_dialog_cb_t)(void *user, bool ok);
void ui_dialog_open(const char *title, const char *text, const char *ok_label, bool danger, ui_dialog_cb_t cb,
                    void *user);

typedef struct {
    const char *title;
    float min, max, step, value;
    void (*format)(float v, char *out, size_t n);
    void (*apply)(void *user, float v);  // called live on every change
    void *user;
} ui_number_def_t;
void ui_number_open(const ui_number_def_t *def);

// ---------------------------------------------------------------------------
// Screens
// ---------------------------------------------------------------------------
// Static menus (scr_menu.c): home, music, settings pages.
// MI_OPEN: an action that opens another screen (drawn with a chevron like a submenu).
enum { MI_ACTION = 0, MI_OPEN, MI_SUBMENU, MI_SCREEN, MI_TOGGLE, MI_CHOICE, MI_NUMBER, MI_INFO };

typedef struct {
    tr_id_t title;
    uint8_t count;
    const char *(*label)(uint32_t i, char *buf, size_t n);
    uint32_t (*get)(void);
    void (*set)(uint32_t i);
    uint32_t (*dyn_count)(void);   // optional: count known only at run time
} ui_choice_def_t;

typedef struct {
    tr_id_t title;
    float min, max, step;
    float (*get)(void);
    void (*set)(float v);
    void (*format)(float v, char *out, size_t n);
} ui_menu_number_t;

typedef struct ui_menu_item {
    const char *icon;
    tr_id_t text;
    uint8_t kind;
    const void *target;                    // page (SUBMENU), screen ops (SCREEN), choice/number def
    const void *arg;                       // screen argument (SCREEN)
    void (*action)(void);                  // ACTION
    bool (*get)(void);                     // TOGGLE
    void (*set)(bool on);                  // TOGGLE
    void (*value)(char *out, size_t n);    // right-hand text (any kind)
    bool (*visible)(void);                 // NULL = always
    uint16_t row_flags;                    // extra UI_ROWF_*
} ui_menu_item_t;

typedef struct {
    tr_id_t title;
    const ui_menu_item_t *items;
    uint8_t count;
    bool icons;
    bool live;  // values change on their own (uptime, scan progress): refreshed every second
} ui_menu_page_t;

extern const ui_screen_ops_t scr_menu_ops;  // arg: const ui_menu_page_t *
extern const ui_menu_page_t ui_page_home;
extern const ui_menu_page_t ui_page_music;
extern const ui_menu_page_t ui_page_settings;
extern const ui_menu_page_t ui_page_sound;
extern const ui_menu_page_t ui_page_display;
extern const ui_menu_page_t ui_page_controls;
extern const ui_menu_page_t ui_page_system;
extern const ui_menu_page_t ui_page_card;
extern const ui_menu_page_t ui_page_about;
extern const ui_choice_def_t ui_choice_sleep;      // shared with the quick menu
extern const ui_menu_number_t ui_num_brightness;
void ui_menu_choice_open(const ui_choice_def_t *def);
void ui_menu_number_open(const ui_menu_number_t *def);
const char *ui_menu_choice_label(const ui_choice_def_t *def, uint32_t i, char *buf, size_t n);

// Library views (scr_library.c)
typedef struct {
    lib_view_t view;
    lib_id_t parent;
    char title[TAG_TEXT_MAX];
    uint32_t select_id;  // preselect the row with this id (LIB_ID_NONE = first)
    bool book;           // album of an audiobook: "Continue" row and saved positions
} ui_lib_arg_t;
extern const ui_screen_ops_t scr_library_ops;
void ui_open_library(lib_view_t view, lib_id_t parent, const char *title, lib_id_t select_id);
// Queue helpers for library ids (track_id entries, the player resolves paths).
void ui_enqueue_ids(const lib_id_t *ids, uint32_t n, bool play_next);
// After a scan or a card change: re-find the parents of the library screens in the stack
// (ids change between snapshots), drop the ones whose parent is gone and let the others
// re-read their counts. Called by ui_on_event before the event reaches the screens.
void ui_library_revalidate(void);
// Context actions for a set of tracks ("Play", "Play next", "Add to queue", ...).
void ui_track_actions_sheet(const char *title, lib_view_t view, lib_id_t parent, lib_id_t single_track,
                            lib_id_t artist_id, const char *artist_name, lib_id_t album_id);

extern const ui_screen_ops_t scr_folders_ops;    // arg: const char *path (NULL = music root)
extern const ui_screen_ops_t scr_playlists_ops;  // arg: NULL
extern const ui_screen_ops_t scr_playlist_ops;   // arg: const char *path of .m3u/.m3u8/.cue
extern const ui_screen_ops_t scr_queue_ops;
extern const ui_screen_ops_t scr_now_ops;
// EV_COVER_READY for the cover cache of Now Playing (scr_now.c), whatever is on screen.
void ui_cover_ready(const core_event_t *ev);
void ui_cover_reset(void);  // card change: forget the cached picture
extern const ui_screen_ops_t scr_bt_ops;
extern const ui_screen_ops_t scr_wifi_ops;
extern const ui_screen_ops_t scr_signal_ops;
extern const ui_screen_ops_t scr_text_ops;       // arg: const ui_text_arg_t *
extern const ui_screen_ops_t scr_eq_ops;

typedef struct {
    char title[64];
    char path[CORE_PATH_MAX];
    const char *fallback;  // shown when the file cannot be read
} ui_text_arg_t;

// System screens (scr_system.c)
typedef enum {
    UI_SYS_SPLASH = 0,
    UI_SYS_NO_CARD,
    UI_SYS_CARD_ERROR,
    UI_SYS_USB,
    UI_SYS_LOW_BATTERY,
    UI_SYS_EFUSE,
} ui_sys_kind_t;
extern const ui_screen_ops_t scr_system_ops;  // arg: const ui_sys_kind_t *
void ui_system_show(ui_sys_kind_t kind);
void ui_system_hide(ui_sys_kind_t kind);
bool ui_system_visible(ui_sys_kind_t kind);

// Playlist helpers (scr_playlists.c)
void ui_playlist_favorites_path(char *out, size_t n);
void ui_playlist_dir(char *out, size_t n);
// Append a track to a playlist file; creates the file when missing.
int ui_playlist_append(const char *playlist_path, const char *track_path, const char *title, const char *artist);
// Show the "add to playlist" sheet for a track path.
void ui_playlist_pick_and_add(const char *track_path, const char *title, const char *artist);
int ui_queue_save_as_playlist(char *name_out, size_t n);
// Card formatting with a double confirmation (settings and the card error screen).
void ui_card_format_flow(void);
// Line breaking for long texts: length of the line starting at s that fits max_w
// (words kept whole when possible); *next receives the offset of the next line.
size_t ui_text_line_break(const lv_font_t *font, const char *s, int32_t max_w, size_t *next);

#ifdef __cplusplus
}
#endif
