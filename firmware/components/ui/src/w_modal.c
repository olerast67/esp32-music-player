// SPDX-License-Identifier: Apache-2.0
// Modal widgets drawn over the current screen: bottom sheet (context and quick
// menus, choice lists), confirmation dialog and the number editor.
#include "ui_priv.h"

#define SHEET_MAX_ROWS 5
#define SHEET_HEADER_H 34
#define SHEET_RADIUS 14
#define SHEET_ITEMS_MAX 256

static void plain(lv_obj_t *o) {
    lv_obj_remove_style_all(o);
    lv_obj_set_scrollable(o, false);
    lv_obj_set_clickable(o, false);
}

static lv_obj_t *mk_label(lv_obj_t *parent, const lv_font_t *font, lv_color_t color) {
    lv_obj_t *l = lv_label_create(parent);
    plain(l);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, color, 0);
    lv_label_set_text_static(l, "");
    return l;
}

static void scrim(lv_obj_t *root) {
    const ui_theme_colors_t *t = theme();
    lv_obj_set_style_bg_color(root, t->scrim, 0);
    lv_obj_set_style_bg_opa(root, t->scrim_opa, 0);
}

static lv_obj_t *mk_panel(lv_obj_t *root) {
    const ui_theme_colors_t *t = theme();
    lv_obj_t *p = lv_obj_create(root);
    plain(p);
    lv_obj_set_style_bg_color(p, t->surface, 0);
    lv_obj_set_style_bg_opa(p, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(p, SHEET_RADIUS, 0);
    if (t->id == THEME_CONTRAST || !t->dark) {
        lv_obj_set_style_border_width(p, 1, 0);
        lv_obj_set_style_border_color(p, t->id == THEME_CONTRAST ? t->text : t->divider, 0);
    }
    return p;
}

// ---------------------------------------------------------------------------
// Bottom sheet
// ---------------------------------------------------------------------------
typedef struct {
    char title[128];
    ui_sheet_item_t *items;
    uint32_t n, sel;
    ui_sheet_cb_t cb;
    void *user;
    ui_choice_cb_t choice_cb;
    void *choice_user;
} sheet_arg_t;

typedef struct {
    sheet_arg_t a;
    ui_list_t list;
    lv_obj_t *panel;
} sheet_st_t;

static void sheet_fill(void *user, uint32_t index, ui_row_t *row) {
    sheet_st_t *st = user;
    const ui_sheet_item_t *it = &st->a.items[index];
    row->icon = it->icon;
    core_strlcpy(row->text, it->text, sizeof row->text);
    core_strlcpy(row->value, it->value, sizeof row->value);
    row->kind = it->kind;
    row->on = it->on;
    if (it->disabled) row->flags |= UI_ROWF_DIM;
}

static bool sheet_has_icons(const sheet_st_t *st) {
    for (uint32_t i = 0; i < st->a.n; i++)
        if (st->a.items[i].icon) return true;
    return false;
}

static void sheet_open(ui_screen_t *s, const void *arg) {
    sheet_st_t *st = s->st;
    st->a = *(const sheet_arg_t *)arg;  // takes ownership of the items array
    uint8_t rows = (uint8_t)(st->a.n < SHEET_MAX_ROWS ? st->a.n : SHEET_MAX_ROWS);
    ui_list_init(&st->list, sheet_fill, st, rows ? rows : 1, sheet_has_icons(st));
    st->list.count = st->a.n;
    st->list.sel = st->a.sel < st->a.n ? st->a.sel : 0;
}

static void sheet_build(ui_screen_t *s, lv_obj_t *root) {
    sheet_st_t *st = s->st;
    const ui_theme_colors_t *t = theme();
    scrim(root);
    int32_t header = st->a.title[0] ? SHEET_HEADER_H : 6;
    int32_t h = header + st->list.rows * UI_ROW_H + 8;
    st->panel = mk_panel(root);
    lv_obj_set_pos(st->panel, 0, UI_HEIGHT - h);
    lv_obj_set_size(st->panel, UI_WIDTH, h + SHEET_RADIUS);  // hide the bottom corners
    if (st->a.title[0]) {
        lv_obj_t *tl = mk_label(st->panel, UI_FONT_BODY, t->text);
        char buf[sizeof st->a.title + 8];
        ui_text_fit(UI_FONT_BODY, st->a.title, UI_WIDTH - 2 * UI_PAD - 8, buf, sizeof buf);
        lv_label_set_text(tl, buf);
        lv_obj_set_pos(tl, UI_PAD + 4, (SHEET_HEADER_H - lv_font_get_line_height(UI_FONT_BODY)) / 2 + 1);
        lv_obj_t *line = lv_obj_create(st->panel);
        plain(line);
        lv_obj_set_style_bg_color(line, t->divider, 0);
        lv_obj_set_style_bg_opa(line, LV_OPA_COVER, 0);
        lv_obj_set_pos(line, UI_PAD, SHEET_HEADER_H - 3);
        lv_obj_set_size(line, UI_WIDTH - 2 * UI_PAD, 1);
    }
    ui_list_build(&st->list, st->panel, 0, header, UI_WIDTH);
}

static void sheet_unbuild(ui_screen_t *s) {
    sheet_st_t *st = s->st;
    ui_list_unbuild(&st->list);
    st->panel = NULL;
}

static void sheet_close(ui_screen_t *s) {
    sheet_st_t *st = s->st;
    core_free(st->a.items);
    st->a.items = NULL;
}

static bool sheet_input(ui_screen_t *s, const ui_input_t *in) {
    sheet_st_t *st = s->st;
    switch (in->type) {
    case UI_IN_ROTATE:
        ui_list_rotate(&st->list, in->steps);
        return true;
    case UI_IN_SELECT: {
        if (st->a.n == 0) return true;
        uint32_t idx = st->list.sel;
        ui_sheet_item_t *it = &st->a.items[idx];
        if (it->disabled) return true;
        if (it->keep_open) {
            if (st->a.cb) st->a.cb(st->a.user, it->id, it);
            if (ui_top() == s) ui_list_refresh_row(&st->list, idx);
            return true;
        }
        // Copy what the callback needs, close the sheet, then call it (it may push screens).
        ui_sheet_item_t copy = *it;
        ui_sheet_cb_t cb = st->a.cb;
        void *user = st->a.user;
        ui_choice_cb_t ccb = st->a.choice_cb;
        void *cuser = st->a.choice_user;
        ui_pop();
        if (ccb) ccb(cuser, (uint32_t)copy.id);
        if (cb) cb(user, copy.id, &copy);
        return true;
    }
    case UI_IN_BACK:
    case UI_IN_SELECT_LONG:
        ui_pop();
        return true;
    case UI_IN_BACK_LONG:
        return false;  // home: handled globally
    default:
        return false;  // media keys keep working
    }
}

static const ui_screen_ops_t scr_sheet_ops = {
    .name = "sheet",
    .state_size = sizeof(sheet_st_t),
    .flags = UI_SCR_MODAL,
    .open = sheet_open,
    .build = sheet_build,
    .unbuild = sheet_unbuild,
    .input = sheet_input,
    .close = sheet_close,
};

static void sheet_push(const char *title, const ui_sheet_item_t *items, uint32_t n, uint32_t sel, ui_sheet_cb_t cb,
                       void *user, ui_choice_cb_t ccb, void *cuser) {
    sheet_arg_t a;
    memset(&a, 0, sizeof a);
    core_strlcpy(a.title, title ? title : "", sizeof a.title);
    if (n > SHEET_ITEMS_MAX) n = SHEET_ITEMS_MAX;
    a.items = core_calloc(n ? n : 1, sizeof(ui_sheet_item_t));
    if (!a.items) return;
    if (n) memcpy(a.items, items, n * sizeof(ui_sheet_item_t));
    a.n = n;
    a.sel = sel;
    a.cb = cb;
    a.user = user;
    a.choice_cb = ccb;
    a.choice_user = cuser;
    if (!ui_push(&scr_sheet_ops, &a)) core_free(a.items);  // stack full: the sheet never took the items
}

void ui_sheet_open(const char *title, const ui_sheet_item_t *items, uint32_t n, uint32_t sel, ui_sheet_cb_t cb,
                   void *user) {
    sheet_push(title, items, n, sel, cb, user, NULL, NULL);
}

void ui_choice_open(const char *title, const char *const *labels, uint32_t n, uint32_t current, ui_choice_cb_t cb,
                    void *user) {
    if (n > SHEET_ITEMS_MAX) n = SHEET_ITEMS_MAX;
    ui_sheet_item_t *items = core_calloc(n ? n : 1, sizeof(ui_sheet_item_t));
    if (!items) return;
    for (uint32_t i = 0; i < n; i++) {
        core_strlcpy(items[i].text, labels[i] ? labels[i] : "", sizeof items[i].text);
        items[i].kind = UI_ROW_CHECK;
        items[i].on = (i == current);
        items[i].id = (int)i;
    }
    sheet_push(title, items, n, current < n ? current : 0, NULL, NULL, cb, user);
    core_free(items);
}

// ---------------------------------------------------------------------------
// Confirmation dialog
// ---------------------------------------------------------------------------
typedef struct {
    char title[96];
    char text[320];
    char ok[48];
    bool danger;
    ui_dialog_cb_t cb;
    void *user;
} dialog_arg_t;

typedef struct {
    dialog_arg_t a;
    int focus;  // 0 = cancel, 1 = ok
    bool stacked;
    lv_obj_t *btn[2], *btn_text[2];
} dialog_st_t;

static void dialog_open_cb(ui_screen_t *s, const void *arg) {
    dialog_st_t *st = s->st;
    st->a = *(const dialog_arg_t *)arg;
    st->focus = st->a.danger ? 0 : 1;
}

static void dialog_style_buttons(dialog_st_t *st) {
    const ui_theme_colors_t *t = theme();
    for (int i = 0; i < 2; i++) {
        if (!st->btn[i]) continue;
        bool f = (i == st->focus);
        lv_color_t bg = f ? (i == 1 && st->a.danger ? t->warn : t->accent) : t->bg;
        lv_obj_set_style_bg_color(st->btn[i], bg, 0);
        lv_obj_set_style_border_width(st->btn[i], f ? 0 : 1, 0);
        lv_obj_set_style_border_color(st->btn[i], t->id == THEME_CONTRAST ? t->text : t->divider, 0);
        lv_obj_set_style_text_color(st->btn_text[i], f ? t->on_accent : t->text, 0);
    }
}

static void dialog_build(ui_screen_t *s, lv_obj_t *root) {
    dialog_st_t *st = s->st;
    const ui_theme_colors_t *t = theme();
    scrim(root);
    const int32_t w = 292, pad = 16, btn_h = 32, gap = 10;
    char title[sizeof st->a.title + 16], text[sizeof st->a.text + 16];
    int tl = ui_text_wrap(UI_FONT_TITLE, st->a.title, w - 2 * pad, 2, title, sizeof title);
    int xl = st->a.text[0] ? ui_text_wrap(UI_FONT_SMALL, st->a.text, w - 2 * pad, 5, text, sizeof text) : 0;
    int32_t th = tl * lv_font_get_line_height(UI_FONT_TITLE);
    int32_t xh = xl * lv_font_get_line_height(UI_FONT_SMALL);
    const char *labels[2] = {tr(TR_CANCEL), st->a.ok[0] ? st->a.ok : tr(TR_OK)};
    // Side by side when both labels fit, otherwise stacked full width (long words, English).
    int32_t half = (w - 2 * pad - gap) / 2;
    bool stacked = ui_text_width(UI_FONT_BODY, labels[0]) > half - 16 ||
                   ui_text_width(UI_FONT_BODY, labels[1]) > half - 16;
    int32_t buttons_h = stacked ? 2 * btn_h + 8 : btn_h;
    int32_t h = pad + th + (xl ? 6 + xh : 0) + 16 + buttons_h + pad;
    lv_obj_t *p = mk_panel(root);
    lv_obj_set_size(p, w, h);
    lv_obj_align(p, LV_ALIGN_CENTER, 0, 0);
    lv_obj_t *lt = mk_label(p, UI_FONT_TITLE, t->text);
    lv_label_set_text(lt, title);
    lv_obj_set_pos(lt, pad, pad);
    if (xl) {
        lv_obj_t *lx = mk_label(p, UI_FONT_SMALL, t->text_dim);
        lv_label_set_text(lx, text);
        lv_obj_set_pos(lx, pad, pad + th + 6);
    }
    for (int i = 0; i < 2; i++) {
        int32_t bw = stacked ? w - 2 * pad : half;
        int32_t bx = stacked ? pad : pad + i * (half + gap);
        // Stacked: the confirming action on top, "Cancel" below it.
        int32_t by = stacked ? h - pad - (i == 0 ? btn_h : 2 * btn_h + 8) : h - pad - btn_h;
        st->btn[i] = lv_obj_create(p);
        plain(st->btn[i]);
        lv_obj_set_style_bg_opa(st->btn[i], LV_OPA_COVER, 0);
        lv_obj_set_style_radius(st->btn[i], 8, 0);
        lv_obj_set_size(st->btn[i], bw, btn_h);
        lv_obj_set_pos(st->btn[i], bx, by);
        st->btn_text[i] = mk_label(st->btn[i], UI_FONT_BODY, t->text);
        char buf[64];
        ui_text_fit(UI_FONT_BODY, labels[i], bw - 12, buf, sizeof buf);
        lv_label_set_text(st->btn_text[i], buf);
        lv_obj_align(st->btn_text[i], LV_ALIGN_CENTER, 0, 0);
    }
    st->stacked = stacked;
    dialog_style_buttons(st);
}

static void dialog_unbuild(ui_screen_t *s) {
    dialog_st_t *st = s->st;
    st->btn[0] = st->btn[1] = st->btn_text[0] = st->btn_text[1] = NULL;
}

static bool dialog_input(ui_screen_t *s, const ui_input_t *in) {
    dialog_st_t *st = s->st;
    switch (in->type) {
    case UI_IN_ROTATE:
        if (in->steps) {
            // Side by side: clockwise moves right (OK). Stacked: clockwise moves down (Cancel).
            bool forward = in->steps > 0;
            st->focus = (forward != st->stacked) ? 1 : 0;
            dialog_style_buttons(st);
        }
        return true;
    case UI_IN_NEXT:
    case UI_IN_PREV:
        st->focus = in->type == UI_IN_NEXT ? 1 : 0;
        dialog_style_buttons(st);
        return true;
    case UI_IN_SELECT:
    case UI_IN_BACK: {
        bool ok = in->type == UI_IN_SELECT && st->focus == 1;
        ui_dialog_cb_t cb = st->a.cb;
        void *user = st->a.user;
        ui_pop();
        if (cb) cb(user, ok);
        return true;
    }
    case UI_IN_SELECT_LONG:
        return true;
    default:
        return false;
    }
}

static const ui_screen_ops_t scr_dialog_ops = {
    .name = "dialog",
    .state_size = sizeof(dialog_st_t),
    .flags = UI_SCR_MODAL,
    .open = dialog_open_cb,
    .build = dialog_build,
    .unbuild = dialog_unbuild,
    .input = dialog_input,
};

void ui_dialog_open(const char *title, const char *text, const char *ok_label, bool danger, ui_dialog_cb_t cb,
                    void *user) {
    dialog_arg_t a;
    memset(&a, 0, sizeof a);
    core_strlcpy(a.title, title ? title : "", sizeof a.title);
    core_strlcpy(a.text, text ? text : "", sizeof a.text);
    core_strlcpy(a.ok, ok_label ? ok_label : "", sizeof a.ok);
    a.danger = danger;
    a.cb = cb;
    a.user = user;
    ui_push(&scr_dialog_ops, &a);
}

// ---------------------------------------------------------------------------
// Number editor (bottom panel with a slider)
// ---------------------------------------------------------------------------
typedef struct {
    ui_number_def_t d;
    char title[96];
    lv_obj_t *value, *fill, *knob;
} number_st_t;

#define NUM_BAR_W (UI_WIDTH - 2 * 24)
#define NUM_H 118

static void number_open_cb(ui_screen_t *s, const void *arg) {
    number_st_t *st = s->st;
    st->d = *(const ui_number_def_t *)arg;
    core_strlcpy(st->title, st->d.title ? st->d.title : "", sizeof st->title);
    st->d.title = st->title;
    if (st->d.step <= 0.0f) st->d.step = 1.0f;
    if (st->d.max < st->d.min) st->d.max = st->d.min;
}

static void number_show(number_st_t *st) {
    if (!st->value) return;
    char buf[48];
    if (st->d.format)
        st->d.format(st->d.value, buf, sizeof buf);
    else
        ui_fmt_float1(st->d.value, buf, sizeof buf);
    ui_set_text(st->value, buf);
    lv_obj_align(st->value, LV_ALIGN_TOP_MID, 0, 40);
    float range = st->d.max - st->d.min;
    float f = range > 0.0f ? (st->d.value - st->d.min) / range : 0.0f;
    int32_t px = (int32_t)(f * (float)NUM_BAR_W + 0.5f);
    lv_obj_set_width(st->fill, px);
    lv_obj_set_x(st->knob, 24 + px - 7);
}

static void number_build(ui_screen_t *s, lv_obj_t *root) {
    number_st_t *st = s->st;
    const ui_theme_colors_t *t = theme();
    scrim(root);
    lv_obj_t *p = mk_panel(root);
    lv_obj_set_pos(p, 0, UI_HEIGHT - NUM_H);
    lv_obj_set_size(p, UI_WIDTH, NUM_H + SHEET_RADIUS);
    lv_obj_t *tl = mk_label(p, UI_FONT_BODY, t->text);
    char buf[128];
    ui_text_fit(UI_FONT_BODY, st->title, UI_WIDTH - 2 * UI_PAD - 8, buf, sizeof buf);
    lv_label_set_text(tl, buf);
    lv_obj_set_pos(tl, UI_PAD + 4, (SHEET_HEADER_H - lv_font_get_line_height(UI_FONT_BODY)) / 2 + 1);
    lv_obj_t *line = lv_obj_create(p);
    plain(line);
    lv_obj_set_style_bg_color(line, t->divider, 0);
    lv_obj_set_style_bg_opa(line, LV_OPA_COVER, 0);
    lv_obj_set_pos(line, UI_PAD, SHEET_HEADER_H - 3);
    lv_obj_set_size(line, UI_WIDTH - 2 * UI_PAD, 1);

    st->value = mk_label(p, UI_FONT_TITLE, t->text);
    lv_obj_t *track = lv_obj_create(p);
    plain(track);
    lv_obj_set_style_bg_color(track, t->track, 0);
    lv_obj_set_style_bg_opa(track, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(track, 3, 0);
    lv_obj_set_pos(track, 24, 78);
    lv_obj_set_size(track, NUM_BAR_W, 6);
    st->fill = lv_obj_create(track);
    plain(st->fill);
    lv_obj_set_style_bg_color(st->fill, t->accent, 0);
    lv_obj_set_style_bg_opa(st->fill, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(st->fill, 3, 0);
    lv_obj_set_size(st->fill, 0, 6);
    st->knob = lv_obj_create(p);
    plain(st->knob);
    lv_obj_set_style_bg_color(st->knob, t->accent, 0);
    lv_obj_set_style_bg_opa(st->knob, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(st->knob, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(st->knob, 3, 0);
    lv_obj_set_style_border_color(st->knob, t->surface, 0);
    lv_obj_set_size(st->knob, 14, 14);
    lv_obj_set_y(st->knob, 78 - 4);

    char lo[48], hi[48];
    if (st->d.format) {
        st->d.format(st->d.min, lo, sizeof lo);
        st->d.format(st->d.max, hi, sizeof hi);
    } else {
        ui_fmt_float1(st->d.min, lo, sizeof lo);
        ui_fmt_float1(st->d.max, hi, sizeof hi);
    }
    lv_obj_t *llo = mk_label(p, UI_FONT_STATUS, t->text_dim);
    lv_label_set_text(llo, lo);
    lv_obj_set_pos(llo, 24, 90);
    lv_obj_t *lhi = mk_label(p, UI_FONT_STATUS, t->text_dim);
    lv_label_set_text(lhi, hi);
    lv_obj_set_pos(lhi, UI_WIDTH - 24 - ui_text_width(UI_FONT_STATUS, hi), 90);
    number_show(st);
}

static void number_unbuild(ui_screen_t *s) {
    number_st_t *st = s->st;
    st->value = st->fill = st->knob = NULL;
}

static bool number_input(ui_screen_t *s, const ui_input_t *in) {
    number_st_t *st = s->st;
    switch (in->type) {
    case UI_IN_ROTATE: {
        // Values apply live (gains, brightness): two steps per event at most, not the list speed.
        float v = st->d.value + (float)ui_value_steps(in->steps, 2) * st->d.step;
        if (v < st->d.min) v = st->d.min;
        if (v > st->d.max) v = st->d.max;
        // Snap to the step grid to avoid float drift ("-5.9999").
        float k = (v - st->d.min) / st->d.step;
        v = st->d.min + (float)(int32_t)(k + (k >= 0.0f ? 0.5f : -0.5f)) * st->d.step;
        if (v > st->d.max) v = st->d.max;
        if (v != st->d.value) {
            st->d.value = v;
            if (st->d.apply) st->d.apply(st->d.user, v);
            number_show(st);
        }
        return true;
    }
    case UI_IN_SELECT:
    case UI_IN_BACK:
        ui_pop();
        return true;
    case UI_IN_SELECT_LONG:
        return true;
    default:
        return false;
    }
}

static const ui_screen_ops_t scr_number_ops = {
    .name = "number",
    .state_size = sizeof(number_st_t),
    .flags = UI_SCR_MODAL,
    .open = number_open_cb,
    .build = number_build,
    .unbuild = number_unbuild,
    .input = number_input,
};

void ui_number_open(const ui_number_def_t *def) { ui_push(&scr_number_ops, def); }
