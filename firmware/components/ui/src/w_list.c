// SPDX-License-Identifier: Apache-2.0
// Virtual list: a fixed pool of row objects (one per visible row) filled from a
// provider callback. Moving the selection inside the window only restyles two rows;
// scrolling refills the window. Labels are updated only when their text changes.
#include "ui_priv.h"

#define SLOT_EMPTY UINT32_MAX
#define SEL_INSET 4
#define SEL_RADIUS 6
#define SWITCH_W 30
#define SWITCH_H 16

static void style_plain(lv_obj_t *o) {
    lv_obj_remove_style_all(o);
    lv_obj_set_scrollable(o, false);
    lv_obj_set_clickable(o, false);
}

static lv_obj_t *make_label(lv_obj_t *parent, const lv_font_t *font) {
    lv_obj_t *l = lv_label_create(parent);
    style_plain(l);
    lv_obj_set_style_text_font(l, font, 0);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_CLIP);
    lv_label_set_text_static(l, "");
    return l;
}

void ui_list_init(ui_list_t *l, ui_list_fill_fn fill, void *user, uint8_t rows, bool icons) {
    memset(l, 0, sizeof *l);
    l->fill = fill;
    l->user = user;
    l->rows = rows > UI_LIST_MAX_ROWS ? UI_LIST_MAX_ROWS : (rows ? rows : 1);
    l->icons = icons;
    for (int i = 0; i < UI_LIST_MAX_ROWS; i++) l->slot[i].index = SLOT_EMPTY;
}

static void slot_colors(ui_list_t *l, ui_list_slot_t *s, uint16_t flags) {
    const ui_theme_colors_t *t = theme();
    bool sel = s->selected;
    lv_color_t fg = sel ? t->on_accent : t->text;
    lv_color_t dim = sel ? t->on_accent : t->text_dim;
    lv_obj_set_style_bg_opa(s->bg, sel ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_color(s->bg, t->accent, 0);

    lv_color_t text_c = (flags & UI_ROWF_DIM) ? dim : fg;
    if (!sel && (flags & UI_ROWF_TEXT_GOOD)) text_c = t->good;
    if (!sel && (flags & UI_ROWF_ACCENT_TEXT)) text_c = t->accent;
    lv_obj_set_style_text_color(s->text, text_c, 0);

    lv_color_t icon_c = dim;
    if (!sel && (flags & (UI_ROWF_MARK | UI_ROWF_ACCENT_TEXT))) icon_c = t->accent;
    if (sel) icon_c = t->on_accent;
    if (!sel && !(flags & (UI_ROWF_MARK | UI_ROWF_ACCENT_TEXT | UI_ROWF_DIM))) icon_c = t->text_dim;
    lv_obj_set_style_text_color(s->icon, icon_c, 0);
    lv_obj_set_style_text_color(s->lead, (flags & UI_ROWF_MARK) && !sel ? t->accent : dim, 0);

    lv_color_t val_c = (flags & UI_ROWF_VALUE_STRONG) ? fg : dim;
    if (!sel && (flags & UI_ROWF_VALUE_GOOD)) val_c = t->good;
    if (!sel && (flags & UI_ROWF_VALUE_WARN)) val_c = t->warn;
    lv_obj_set_style_text_color(s->value, val_c, 0);
    (void)l;
}

static void switch_style(ui_list_slot_t *s, bool on) {
    const ui_theme_colors_t *t = theme();
    bool sel = s->selected;
    lv_color_t track = on ? (sel ? t->on_accent : t->accent) : t->track;
    lv_color_t knob = on ? (sel ? t->accent : t->on_accent) : (sel ? t->on_accent : t->text);
    if (!on && sel) track = lv_color_mix(t->on_accent, t->accent, 90);
    lv_obj_set_style_bg_color(s->sw, track, 0);
    lv_obj_set_style_bg_color(s->knob, knob, 0);
    lv_obj_set_x(s->knob, on ? SWITCH_W - SWITCH_H + 2 : 2);
}

static void build_slot(ui_list_t *l, int i, int32_t y) {
    ui_list_slot_t *s = &l->slot[i];
    int32_t inset = SEL_INSET;
    s->bg = lv_obj_create(l->cont);
    style_plain(s->bg);
    lv_obj_set_pos(s->bg, inset, y);
    lv_obj_set_size(s->bg, l->width - 2 * inset, UI_ROW_H);
    lv_obj_set_style_radius(s->bg, SEL_RADIUS, 0);

    s->icon = make_label(s->bg, UI_FONT_BODY);
    lv_obj_set_width(s->icon, UI_ICON_W);
    lv_obj_set_style_text_align(s->icon, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(s->icon, UI_PAD - inset, (UI_ROW_H - lv_font_get_line_height(UI_FONT_BODY)) / 2);

    s->lead = make_label(s->bg, UI_FONT_SMALL);
    lv_obj_set_width(s->lead, UI_ICON_W + 2);
    lv_obj_set_style_text_align(s->lead, LV_TEXT_ALIGN_RIGHT, 0);
    // Baseline of the 14 px lead matches the 16 px text baseline.
    int32_t body_base = (UI_ROW_H - lv_font_get_line_height(UI_FONT_BODY)) / 2 + lv_font_get_line_height(UI_FONT_BODY) -
                        UI_FONT_BODY->base_line;
    lv_obj_set_pos(s->lead, UI_PAD - inset - 2, body_base - (lv_font_get_line_height(UI_FONT_SMALL) -
                                                              UI_FONT_SMALL->base_line));

    s->text = make_label(s->bg, UI_FONT_BODY);
    lv_obj_set_pos(s->text, 0, (UI_ROW_H - lv_font_get_line_height(UI_FONT_BODY)) / 2);

    s->value = make_label(s->bg, UI_FONT_SMALL);
    lv_obj_set_style_text_align(s->value, LV_TEXT_ALIGN_RIGHT, 0);

    s->sw = lv_obj_create(s->bg);
    style_plain(s->sw);
    lv_obj_set_size(s->sw, SWITCH_W, SWITCH_H);
    lv_obj_set_style_radius(s->sw, SWITCH_H / 2, 0);
    lv_obj_set_style_bg_opa(s->sw, LV_OPA_COVER, 0);
    lv_obj_set_pos(s->sw, l->width - 2 * inset - (UI_PAD - inset) - SWITCH_W, (UI_ROW_H - SWITCH_H) / 2);
    s->knob = lv_obj_create(s->sw);
    style_plain(s->knob);
    lv_obj_set_size(s->knob, SWITCH_H - 4, SWITCH_H - 4);
    lv_obj_set_style_radius(s->knob, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(s->knob, LV_OPA_COVER, 0);
    lv_obj_set_y(s->knob, 2);
    lv_obj_set_hidden(s->sw, true);

    s->index = SLOT_EMPTY;
    s->selected = false;
    s->letter = 0;
}

static void update_thumb(ui_list_t *l) {
    if (!l->thumb) return;
    if (l->count <= l->rows) {
        lv_obj_set_hidden(l->thumb, true);
        return;
    }
    int32_t track_h = (int32_t)l->rows * UI_ROW_H - 4;
    int32_t h = (int32_t)((int64_t)track_h * l->rows / l->count);
    if (h < 14) h = 14;
    uint32_t max_top = l->count - l->rows;
    int32_t y = 2 + (int32_t)((int64_t)(track_h - h) * (l->top > max_top ? max_top : l->top) / max_top);
    lv_obj_set_pos(l->thumb, l->width - 3, y);
    lv_obj_set_height(l->thumb, h);
    lv_obj_set_hidden(l->thumb, false);
}

// Lay out one slot with the row data. Texts are fitted with "…" to their space.
static void fill_slot(ui_list_t *l, int i, uint32_t index) {
    ui_list_slot_t *s = &l->slot[i];
    s->index = index;
    if (index >= l->count || !l->fill) {
        lv_obj_set_hidden(s->bg, true);
        s->index = SLOT_EMPTY;
        s->letter = 0;
        return;
    }
    lv_obj_set_hidden(s->bg, false);
    ui_row_t row;
    memset(&row, 0, sizeof row);
    l->fill(l->user, index, &row);
    s->letter = row.letter;
    s->selected = !l->readonly && index == l->sel;

    int32_t inset = SEL_INSET;
    int32_t left = UI_PAD - inset;
    if (row.flags & UI_ROWF_INDENT) left += UI_GAP + 4;
    if (l->icons) {
        ui_set_text(s->icon, row.icon ? row.icon : "");
        ui_set_text(s->lead, row.icon ? "" : row.lead);
        lv_obj_set_x(s->icon, left);
        left += UI_ICON_W + UI_GAP;
    } else {
        ui_set_text(s->icon, "");
        ui_set_text(s->lead, "");
    }
    int32_t right = l->width - 2 * inset - (UI_PAD - inset);  // right edge inside bg
    int32_t avail = right - left;

    // Right-hand side: switch, check mark, chevron or value.
    char value[UI_ROW_VALUE_MAX + 8];
    value[0] = '\0';
    bool strong = (row.flags & UI_ROWF_VALUE_STRONG) != 0;
    lv_obj_set_style_text_font(s->value, strong ? UI_FONT_BODY : UI_FONT_SMALL, 0);
    if (row.kind == UI_ROW_TOGGLE) {
        lv_obj_set_hidden(s->sw, false);
        avail -= SWITCH_W + UI_GAP;
    } else {
        lv_obj_set_hidden(s->sw, true);
    }
    if (row.kind == UI_ROW_CHECK && row.on) {
        snprintf(value, sizeof value, "%s", ICON_CHECK);
        lv_obj_set_style_text_font(s->value, UI_FONT_BODY, 0);
    } else if (row.kind == UI_ROW_SUBMENU) {
        if (row.value[0])
            snprintf(value, sizeof value, "%s  " ICON_CHEVRON_RIGHT, row.value);
        else
            snprintf(value, sizeof value, "%s", ICON_CHEVRON_RIGHT);
    } else if (row.kind != UI_ROW_TOGGLE) {
        snprintf(value, sizeof value, "%s", row.value);
    }

    const lv_font_t *vfont = lv_obj_get_style_text_font(s->value, 0);
    int32_t vw = ui_text_width(vfont, value);
    int32_t tw = ui_text_width(UI_FONT_BODY, row.text);
    int32_t gap = value[0] ? UI_GAP + 4 : 0;
    int32_t text_w, value_w;
    if (tw + gap + vw <= avail) {
        text_w = tw;
        value_w = vw;
    } else if (row.flags & UI_ROWF_VALUE_FIRST) {
        int32_t min_text = CORE_MIN(tw, avail * 2 / 5);
        value_w = CORE_MIN(vw, avail - gap - min_text);
        text_w = avail - gap - value_w;
    } else {
        int32_t min_value = CORE_MIN(vw, avail * 9 / 20);
        text_w = CORE_MIN(tw, avail - gap - min_value);
        value_w = avail - gap - text_w;
    }
    if (value_w < 0) value_w = 0;
    if (text_w < 0) text_w = 0;

    char buf[UI_ROW_TEXT_MAX + 8];
    ui_text_fit(UI_FONT_BODY, row.text, text_w, buf, sizeof buf);
    ui_set_text(s->text, buf);
    lv_obj_set_x(s->text, left);
    lv_obj_set_width(s->text, text_w + 2);

    if (value[0]) {
        char vbuf[UI_ROW_VALUE_MAX + 8];
        ui_text_fit(vfont, value, value_w, vbuf, sizeof vbuf);
        ui_set_text(s->value, vbuf);
        int32_t vx = right - value_w - (row.kind == UI_ROW_TOGGLE ? SWITCH_W + UI_GAP : 0);
        lv_obj_set_width(s->value, value_w + 1);
        // Baselines of the value and the text line up.
        int32_t lh = lv_font_get_line_height(vfont);
        int32_t body_top = (UI_ROW_H - lv_font_get_line_height(UI_FONT_BODY)) / 2;
        int32_t base = body_top + lv_font_get_line_height(UI_FONT_BODY) - UI_FONT_BODY->base_line;
        lv_obj_set_pos(s->value, vx, base - (lh - vfont->base_line));
        lv_obj_set_hidden(s->value, false);
    } else {
        ui_set_text(s->value, "");
        lv_obj_set_hidden(s->value, true);
    }
    slot_colors(l, s, row.flags);
    if (row.kind == UI_ROW_TOGGLE) switch_style(s, row.on);
    // Remember flags for restyling on selection change.
    lv_obj_set_user_data(s->bg, (void *)(uintptr_t)(row.flags | (row.kind == UI_ROW_TOGGLE ? 0x10000u : 0u) |
                                                    (row.on ? 0x20000u : 0u)));
}

static void restyle_slot(ui_list_t *l, int i) {
    ui_list_slot_t *s = &l->slot[i];
    if (s->index == SLOT_EMPTY) return;
    s->selected = !l->readonly && s->index == l->sel;
    uintptr_t ud = (uintptr_t)lv_obj_get_user_data(s->bg);
    slot_colors(l, s, (uint16_t)(ud & 0xFFFFu));
    if (ud & 0x10000u) switch_style(s, (ud & 0x20000u) != 0);
}

void ui_list_build(ui_list_t *l, lv_obj_t *parent, int32_t x, int32_t y, int32_t w) {
    l->width = w;
    l->cont = lv_obj_create(parent);
    style_plain(l->cont);
    lv_obj_set_pos(l->cont, x, y);
    lv_obj_set_size(l->cont, w, (int32_t)l->rows * UI_ROW_H);
    for (int i = 0; i < l->rows; i++) build_slot(l, i, i * UI_ROW_H);
    l->thumb = lv_obj_create(l->cont);
    style_plain(l->thumb);
    lv_obj_set_width(l->thumb, 3);
    lv_obj_set_style_radius(l->thumb, 2, 0);
    lv_obj_set_style_bg_opa(l->thumb, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(l->thumb, theme()->track, 0);
    lv_obj_set_hidden(l->thumb, true);
    l->built = true;
    ui_list_set_count(l, l->count);
}

void ui_list_unbuild(ui_list_t *l) {
    l->built = false;
    l->cont = NULL;
    l->thumb = NULL;
    for (int i = 0; i < UI_LIST_MAX_ROWS; i++) {
        memset(&l->slot[i], 0, sizeof l->slot[i]);
        l->slot[i].index = SLOT_EMPTY;
    }
}

static void clamp_window(ui_list_t *l) {
    if (l->count == 0) {
        l->sel = 0;
        l->top = 0;
        return;
    }
    if (l->sel >= l->count) l->sel = l->count - 1;
    if (l->readonly) {
        uint32_t max_top = l->count > l->rows ? l->count - l->rows : 0;
        if (l->top > max_top) l->top = max_top;
        l->sel = l->top;
        return;
    }
    if (l->sel < l->top) l->top = l->sel;
    if (l->sel >= l->top + l->rows) l->top = l->sel - l->rows + 1;
    uint32_t max_top = l->count > l->rows ? l->count - l->rows : 0;
    if (l->top > max_top) l->top = max_top;
}

void ui_list_refresh(ui_list_t *l) {
    if (!l->built) return;
    clamp_window(l);
    for (int i = 0; i < l->rows; i++) fill_slot(l, i, l->top + (uint32_t)i);
    update_thumb(l);
}

void ui_list_refresh_row(ui_list_t *l, uint32_t index) {
    if (!l->built || index < l->top || index >= l->top + l->rows) return;
    fill_slot(l, (int)(index - l->top), index);
}

void ui_list_set_count(ui_list_t *l, uint32_t count) {
    l->count = count;
    ui_list_refresh(l);
}

void ui_list_select(ui_list_t *l, uint32_t index) {
    if (l->count == 0) return;
    if (index >= l->count) index = l->count - 1;
    uint32_t old_top = l->top, old_sel = l->sel;
    l->sel = index;
    if (l->readonly) l->top = index;
    clamp_window(l);
    if (!l->built) return;
    if (l->top != old_top) {
        ui_list_refresh(l);
        return;
    }
    if (old_sel != l->sel) {
        for (int i = 0; i < l->rows; i++) {
            uint32_t idx = l->slot[i].index;
            if (idx == old_sel || idx == l->sel) restyle_slot(l, i);
        }
    }
}

bool ui_list_rotate(ui_list_t *l, int32_t steps) {
    if (l->count == 0 || steps == 0) return false;
    uint32_t cur = l->readonly ? l->top : l->sel;
    int64_t target = (int64_t)cur + steps;
    int64_t max = l->readonly ? (int64_t)(l->count > l->rows ? l->count - l->rows : 0) : (int64_t)l->count - 1;
    if (target < 0) target = 0;
    if (target > max) target = max;
    if ((uint32_t)target == cur) return false;
    ui_list_select(l, (uint32_t)target);
    return true;
}

uint32_t ui_list_selected_letter(const ui_list_t *l) {
    for (int i = 0; i < l->rows; i++) {
        if (l->slot[i].index == l->sel) return l->slot[i].letter;
    }
    return 0;
}

void ui_list_restyle(ui_list_t *l) {
    if (!l->built) return;
    lv_obj_set_style_bg_color(l->thumb, theme()->track, 0);
    ui_list_refresh(l);
}

bool ui_list_letter_jump(ui_list_t *l, int dir, ui_letter_find_fn find, ui_letter_at_fn at, void *user) {
    if (l->count == 0 || !find || !at) return false;
    uint32_t cur = at(user, l->sel);
    uint32_t target = l->sel;
    if (dir > 0) {
        uint32_t idx = find(user, cur + 1);
        if (idx < l->count && idx > l->sel) target = idx;
    } else {
        uint32_t first = find(user, cur);
        if (first < l->sel) {
            target = first;
        } else if (first > 0 && first <= l->sel) {
            uint32_t prev = at(user, first - 1);
            target = find(user, prev);
            if (target >= l->count) target = first - 1;
        }
    }
    if (target == l->sel) return false;
    ui_list_select(l, target);
    uint32_t letter = at(user, target);
    if (letter) overlay_letter(letter);
    return true;
}

lv_obj_t *ui_empty_build(lv_obj_t *parent, int32_t y, int32_t h, const char *icon, const char *text,
                         const char *hint) {
    const ui_theme_colors_t *t = theme();
    lv_obj_t *box = lv_obj_create(parent);
    style_plain(box);
    lv_obj_set_pos(box, 0, y);
    lv_obj_set_size(box, UI_WIDTH, h);
    lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(box, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(box, 6, 0);
    lv_obj_set_style_pad_hor(box, 24, 0);
    if (icon) {
        lv_obj_t *ic = lv_label_create(box);
        style_plain(ic);
        lv_obj_set_style_text_font(ic, UI_FONT_ICON_BIG, 0);
        lv_obj_set_style_text_color(ic, t->icon_off, 0);
        lv_label_set_text(ic, icon);
        lv_obj_set_style_pad_bottom(ic, 6, 0);
    }
    lv_obj_t *lt = lv_label_create(box);
    style_plain(lt);
    lv_obj_set_style_text_font(lt, UI_FONT_BODY, 0);
    lv_obj_set_style_text_color(lt, t->text, 0);
    lv_obj_set_style_text_align(lt, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(lt, UI_WIDTH - 48);
    lv_label_set_long_mode(lt, LV_LABEL_LONG_MODE_WRAP);
    lv_label_set_text(lt, text ? text : "");
    if (hint && *hint) {
        lv_obj_t *lh = lv_label_create(box);
        style_plain(lh);
        lv_obj_set_style_text_font(lh, UI_FONT_SMALL, 0);
        lv_obj_set_style_text_color(lh, t->text_dim, 0);
        lv_obj_set_style_text_align(lh, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_width(lh, UI_WIDTH - 48);
        lv_label_set_long_mode(lh, LV_LABEL_LONG_MODE_WRAP);
        lv_label_set_text(lh, hint);
    }
    return box;
}

// ---------------------------------------------------------------------------
// Title bar
// ---------------------------------------------------------------------------
void ui_title_build(ui_title_t *t, lv_obj_t *root, const char *text) {
    const ui_theme_colors_t *th = theme();
    t->bar = lv_obj_create(root);
    style_plain(t->bar);
    lv_obj_set_pos(t->bar, 0, 0);
    lv_obj_set_size(t->bar, UI_WIDTH, UI_TITLE_H);
    t->label = make_label(t->bar, UI_FONT_TITLE);
    lv_obj_set_style_text_color(t->label, th->text, 0);
    lv_obj_set_pos(t->label, UI_PAD, (UI_TITLE_H - lv_font_get_line_height(UI_FONT_TITLE)) / 2);
    t->right = make_label(t->bar, UI_FONT_SMALL);
    lv_obj_set_style_text_color(t->right, th->text_dim, 0);
    lv_obj_set_style_text_align(t->right, LV_TEXT_ALIGN_RIGHT, 0);
    int32_t title_base = (UI_TITLE_H - lv_font_get_line_height(UI_FONT_TITLE)) / 2 +
                         lv_font_get_line_height(UI_FONT_TITLE) - UI_FONT_TITLE->base_line;
    lv_obj_set_y(t->right, title_base - (lv_font_get_line_height(UI_FONT_SMALL) - UI_FONT_SMALL->base_line));
    t->text[0] = '\0';
    ui_title_set(t, text);
}

static void title_layout(ui_title_t *t) {
    if (!t->bar) return;
    const char *right = lv_label_get_text(t->right);
    int32_t rw = (right && *right) ? ui_text_width(UI_FONT_SMALL, right) : 0;
    int32_t avail = UI_WIDTH - 2 * UI_PAD - (rw ? rw + UI_GAP + 4 : 0);
    char buf[sizeof t->text + 8];
    ui_text_fit(UI_FONT_TITLE, t->text, avail, buf, sizeof buf);
    ui_set_text(t->label, buf);
    lv_obj_set_width(t->label, avail + 2);
    lv_obj_set_width(t->right, rw + 1);
    lv_obj_set_x(t->right, UI_WIDTH - UI_PAD - rw);
}

void ui_title_set(ui_title_t *t, const char *text) {
    core_strlcpy(t->text, text ? text : "", sizeof t->text);
    title_layout(t);
}

void ui_title_set_right(ui_title_t *t, const char *text) {
    if (!t->bar) return;
    const char *cur = lv_label_get_text(t->right);
    if (cur && strcmp(cur, text ? text : "") == 0) return;
    ui_set_text(t->right, text ? text : "");
    title_layout(t);
}
