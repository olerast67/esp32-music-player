// SPDX-License-Identifier: Apache-2.0
// Transient overlays on lv_layer_top(): volume, toast, hold and jump-to-letter.
// They never take input and hide themselves after a timeout (checked in ui_tick).
#include "ui_priv.h"

#define VOL_MIN_DB (-60.0f)
#define VOL_W 208
#define VOL_H 64
#define VOL_BAR_W (VOL_W - 32)
#define LETTER_SIDE 92
#define HOLD_W 176
#define HOLD_H 104

typedef struct {
    lv_obj_t *vol, *vol_icon, *vol_text, *vol_note, *vol_track, *vol_fill;
    lv_obj_t *toast, *toast_text;
    lv_obj_t *hold, *hold_icon, *hold_text;
    lv_obj_t *letter, *letter_text;
    uint32_t vol_until, toast_until, hold_until, letter_until;
} overlay_t;

static overlay_t O;

static lv_obj_t *panel(lv_obj_t *parent) {
    lv_obj_t *p = lv_obj_create(parent);
    lv_obj_remove_style_all(p);
    lv_obj_set_scrollable(p, false);
    lv_obj_set_clickable(p, false);
    lv_obj_set_style_bg_opa(p, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(p, 12, 0);
    lv_obj_set_style_border_width(p, 1, 0);
    lv_obj_set_hidden(p, true);
    return p;
}

static lv_obj_t *label(lv_obj_t *parent, const lv_font_t *font) {
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_remove_style_all(l);
    lv_obj_set_style_text_font(l, font, 0);
    lv_label_set_text_static(l, "");
    return l;
}

void overlay_create(void) {
    memset(&O, 0, sizeof O);
    lv_obj_t *top = lv_layer_top();

    O.vol = panel(top);
    lv_obj_set_size(O.vol, VOL_W, VOL_H);
    lv_obj_align(O.vol, LV_ALIGN_CENTER, 0, 0);
    O.vol_icon = label(O.vol, UI_FONT_TITLE);
    lv_obj_set_pos(O.vol_icon, 16, 10);
    O.vol_text = label(O.vol, UI_FONT_TITLE);
    lv_obj_set_pos(O.vol_text, 48, 10);
    O.vol_note = label(O.vol, UI_FONT_SMALL);
    O.vol_track = lv_obj_create(O.vol);
    lv_obj_remove_style_all(O.vol_track);
    lv_obj_set_style_bg_opa(O.vol_track, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(O.vol_track, 3, 0);
    lv_obj_set_pos(O.vol_track, 16, VOL_H - 20);
    lv_obj_set_size(O.vol_track, VOL_BAR_W, 6);
    O.vol_fill = lv_obj_create(O.vol_track);
    lv_obj_remove_style_all(O.vol_fill);
    lv_obj_set_style_bg_opa(O.vol_fill, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(O.vol_fill, 3, 0);
    lv_obj_set_pos(O.vol_fill, 0, 0);
    lv_obj_set_size(O.vol_fill, 0, 6);

    O.toast = panel(top);
    lv_obj_set_style_radius(O.toast, 10, 0);
    lv_obj_set_style_pad_hor(O.toast, 14, 0);
    lv_obj_set_style_pad_ver(O.toast, 8, 0);
    O.toast_text = label(O.toast, UI_FONT_SMALL);
    lv_obj_set_style_text_align(O.toast_text, LV_TEXT_ALIGN_CENTER, 0);

    O.hold = panel(top);
    lv_obj_set_size(O.hold, HOLD_W, HOLD_H);
    lv_obj_align(O.hold, LV_ALIGN_CENTER, 0, 0);
    O.hold_icon = label(O.hold, UI_FONT_ICON_BIG);
    lv_label_set_text_static(O.hold_icon, ICON_LOCK);
    lv_obj_align(O.hold_icon, LV_ALIGN_TOP_MID, 0, 14);
    O.hold_text = label(O.hold, UI_FONT_BODY);
    lv_obj_align(O.hold_text, LV_ALIGN_BOTTOM_MID, 0, -14);

    O.letter = panel(top);
    lv_obj_set_size(O.letter, LETTER_SIDE, LETTER_SIDE);
    lv_obj_set_style_radius(O.letter, 18, 0);
    lv_obj_set_style_border_width(O.letter, 0, 0);
    lv_obj_align(O.letter, LV_ALIGN_CENTER, 0, UI_STATUS_H / 2);
    O.letter_text = label(O.letter, UI_FONT_LETTER);
    lv_obj_align(O.letter_text, LV_ALIGN_CENTER, 0, 0);

    overlay_restyle();
}

void overlay_restyle(void) {
    if (!O.vol) return;
    const ui_theme_colors_t *t = theme();
    lv_obj_t *panels[] = {O.vol, O.toast, O.hold};
    for (size_t i = 0; i < CORE_ARRAY_SIZE(panels); i++) {
        lv_obj_set_style_bg_color(panels[i], t->surface, 0);
        lv_obj_set_style_border_color(panels[i], t->id == THEME_CONTRAST ? t->text : t->divider, 0);
    }
    lv_obj_set_style_text_color(O.vol_icon, t->text, 0);
    lv_obj_set_style_text_color(O.vol_text, t->text, 0);
    lv_obj_set_style_text_color(O.vol_note, t->warn, 0);
    lv_obj_set_style_bg_color(O.vol_track, t->track, 0);
    lv_obj_set_style_bg_color(O.vol_fill, t->accent, 0);
    lv_obj_set_style_text_color(O.toast_text, t->text, 0);
    lv_obj_set_style_text_color(O.hold_icon, t->accent, 0);
    lv_obj_set_style_text_color(O.hold_text, t->text, 0);
    lv_obj_set_style_bg_color(O.letter, t->accent, 0);
    lv_obj_set_style_text_color(O.letter_text, t->on_accent, 0);
}

static void show(lv_obj_t *o, uint32_t *until, uint32_t ms) {
    lv_obj_set_hidden(o, false);
    lv_obj_move_foreground(o);
    *until = ui_now() + ms;
    if (*until == 0) *until = 1;
}

void overlay_volume(float db, float max_db) {
    if (!O.vol) return;
    char buf[32];
    ui_fmt_db(db, buf, sizeof buf);
    ui_set_text(O.vol_text, buf);
    float lo = VOL_MIN_DB, hi = max_db > lo + 1.0f ? max_db : 0.0f;
    float f = (db - lo) / (hi - lo);
    if (f < 0.0f) f = 0.0f;
    if (f > 1.0f) f = 1.0f;
    lv_obj_set_width(O.vol_fill, (int32_t)(f * (float)VOL_BAR_W + 0.5f));
    const char *icon = db <= lo ? ICON_VOL_OFF : (f < 0.5f ? ICON_VOL_DOWN : ICON_VOL_UP);
    ui_set_text(O.vol_icon, icon);
    bool at_limit = db >= max_db - 0.05f;
    ui_set_text(O.vol_note, at_limit ? tr(TR_VOLUME_AT_LIMIT) : "");
    int32_t nw = ui_text_width(UI_FONT_SMALL, lv_label_get_text(O.vol_note));
    int32_t base = 10 + lv_font_get_line_height(UI_FONT_TITLE) - UI_FONT_TITLE->base_line;
    int32_t note_top = base - (lv_font_get_line_height(UI_FONT_SMALL) - UI_FONT_SMALL->base_line);
    lv_obj_set_pos(O.vol_note, VOL_W - 16 - nw, note_top);
    show(O.vol, &O.vol_until, UI_VOLUME_OVERLAY_MS);
    lv_obj_set_hidden(O.letter, true);
    O.letter_until = 0;
}

void overlay_toast(const char *text) {
    if (!O.toast || !text || !*text) return;
    int32_t max_w = UI_WIDTH - 2 * 20 - 28;
    char wrapped[256];
    ui_text_wrap(UI_FONT_SMALL, text, max_w, 2, wrapped, sizeof wrapped);
    ui_set_text(O.toast_text, wrapped);
    lv_point_t sz;
    lv_text_get_size(&sz, wrapped, UI_FONT_SMALL, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    lv_obj_set_size(O.toast_text, sz.x + 1, sz.y);
    lv_obj_set_size(O.toast, sz.x + 28 + 1, sz.y + 16);
    lv_obj_align(O.toast, LV_ALIGN_BOTTOM_MID, 0, -12);
    show(O.toast, &O.toast_until, UI_TOAST_MS + (uint32_t)strlen(text) * 20u);
}

void overlay_hold(bool on) {
    if (!O.hold) return;
    const char *text = on ? tr(TR_HOLD_HINT) : tr(TR_HOLD_OFF_HINT);
    ui_set_text(O.hold_text, text);
    lv_label_set_text_static(O.hold_icon, on ? ICON_LOCK : ICON_LOCK_OPEN);
    int32_t w = ui_text_width(UI_FONT_BODY, text) + 48;
    lv_obj_set_width(O.hold, w < HOLD_W ? HOLD_W : (w > UI_WIDTH - 24 ? UI_WIDTH - 24 : w));
    lv_obj_align(O.hold, LV_ALIGN_CENTER, 0, UI_STATUS_H / 2);
    lv_obj_align(O.hold_icon, LV_ALIGN_TOP_MID, 0, 14);
    lv_obj_align(O.hold_text, LV_ALIGN_BOTTOM_MID, 0, -14);
    lv_obj_set_style_text_color(O.hold_icon, on ? theme()->accent : theme()->text_dim, 0);
    show(O.hold, &O.hold_until, UI_HOLD_OVERLAY_MS);
}

void overlay_letter(uint32_t letter) {
    if (!O.letter) return;
    char buf[5];
    ui_letter_utf8(letter, buf);
    ui_set_text(O.letter_text, buf);
    lv_obj_align(O.letter_text, LV_ALIGN_CENTER, 0, 0);
    show(O.letter, &O.letter_until, UI_LETTER_OVERLAY_MS);
}

void overlay_letter_hide(void) {
    if (!O.letter) return;
    lv_obj_set_hidden(O.letter, true);
    O.letter_until = 0;
}

bool overlay_letter_visible(void) { return O.letter && !lv_obj_is_hidden(O.letter); }
bool overlay_hold_visible(void) { return O.hold && !lv_obj_is_hidden(O.hold); }

const char *overlay_toast_text(void) {
    return (O.toast && !lv_obj_is_hidden(O.toast)) ? lv_label_get_text(O.toast_text) : NULL;
}

static void expire(lv_obj_t *o, uint32_t *until, uint32_t now) {
    if (*until && (int32_t)(now - *until) >= 0) {
        lv_obj_set_hidden(o, true);
        *until = 0;
    }
}

void overlay_tick(uint32_t now_ms) {
    if (!O.vol) return;
    expire(O.vol, &O.vol_until, now_ms);
    expire(O.toast, &O.toast_until, now_ms);
    expire(O.hold, &O.hold_until, now_ms);
    expire(O.letter, &O.letter_until, now_ms);
}

void overlay_hide_all(void) {
    if (!O.vol) return;
    lv_obj_set_hidden(O.vol, true);
    lv_obj_set_hidden(O.toast, true);
    lv_obj_set_hidden(O.hold, true);
    lv_obj_set_hidden(O.letter, true);
    O.vol_until = O.toast_until = O.hold_until = O.letter_until = 0;
}
