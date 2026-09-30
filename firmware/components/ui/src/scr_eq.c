// SPDX-License-Identifier: Apache-2.0
// Equalizer: the frequency response of the current preset on top, then on/off,
// preset (built-in and AutoEQ profiles from the card) and preamp.
#include <math.h>
#include <stdlib.h>

#include "ui_priv.h"

#define EQ_POINTS 64
#define GRAPH_Y 2
#define GRAPH_H 80
#define GRAPH_X0 36
#define GRAPH_X1 (UI_WIDTH - UI_PAD - 2)
#define PRESET_LIST_MAX 48
#define GRAPH_FS 48000.0f

typedef struct {
    ui_title_t title;
    ui_list_t list;
    lv_obj_t *graph, *curve, *zero, *lbl_top, *lbl_bot;
    lv_point_precise_t pts[EQ_POINTS];
    lv_point_precise_t zero_pts[2];
    uint32_t eq_sig;
} eq_st_t;

enum { ROW_ENABLED = 0, ROW_PRESET, ROW_PREAMP, ROW_COUNT };

static settings_t *S(void) { return ui_settings(); }

// ---- preset choice (built-in + AutoEQ) ----------------------------------------------
// AutoEQ profile names, filled when the preset list opens. Allocated once from the
// large heap (PSRAM on the device); the choice callback runs after the sheet closes.
static char (*s_names)[DSP_PRESET_NAME_MAX];
static uint32_t s_autoeq_n;

static uint32_t preset_count(void) {
    s_autoeq_n = 0;
    uint32_t builtin = eq_builtin_count();
    if (!s_names) s_names = core_calloc(PRESET_LIST_MAX, DSP_PRESET_NAME_MAX);
    if (s_names && ui_model()->eq_presets) {
        uint32_t room = PRESET_LIST_MAX > builtin ? PRESET_LIST_MAX - builtin : 0;
        s_autoeq_n = ui_model()->eq_presets(s_names, room);
        if (s_autoeq_n > room) s_autoeq_n = room;
    }
    return builtin + s_autoeq_n;
}

static const char *preset_label(uint32_t i, char *buf, size_t n) {
    uint32_t builtin = eq_builtin_count();
    if (i < builtin) {
        const eq_preset_t *p = eq_builtin_get(i);
        return p ? p->name : "?";
    }
    i -= builtin;
    if (i < s_autoeq_n) {
        snprintf(buf, n, "AutoEQ " UI_MIDDOT " %s", s_names[i]);
        return buf;
    }
    return "?";
}

static uint32_t preset_get(void) {
    settings_t *s = S();
    if (!s) return 0;
    uint32_t builtin = eq_builtin_count();
    if (s->eq_preset_file[0]) {
        const char *base = core_path_basename(s->eq_preset_file);
        for (uint32_t i = 0; i < s_autoeq_n; i++) {
            size_t len = strlen(s_names[i]);
            if (strncmp(base, s_names[i], len) == 0 && (base[len] == '\0' || base[len] == '.')) return builtin + i;
        }
    }
    for (uint32_t i = 0; i < builtin; i++) {
        const eq_preset_t *p = eq_builtin_get(i);
        if (p && strcmp(p->name, s->dsp.eq.name) == 0) return i;
    }
    return 0;
}

static void preset_set(uint32_t i) {
    settings_t *s = S();
    if (!s) return;
    uint32_t builtin = eq_builtin_count();
    if (i < builtin) {
        const eq_preset_t *p = eq_builtin_get(i);
        if (!p) return;
        s->dsp.eq = *p;
        s->eq_preset_file[0] = '\0';
    } else if (i - builtin < s_autoeq_n) {
        const char *name = s_names[i - builtin];
        char path[CORE_PATH_MAX];
        snprintf(path, sizeof path, "%s/eq/%s.txt", ui_model()->state_dir ? ui_model()->state_dir : "", name);
        char *text = ui_model()->read_text_file ? ui_model()->read_text_file(path, 16384) : NULL;
        eq_preset_t p;
        memset(&p, 0, sizeof p);
        int err = text ? eq_preset_parse_autoeq(text, &p) : CORE_ENOTFOUND;
        free(text);  // read_text_file returns malloc'ed memory (ui_model.h)
        if (err != CORE_OK) {
            ui_toast(tr(TR_EQ_LOAD_FAILED));
            return;
        }
        core_strlcpy(p.name, name, sizeof p.name);
        s->dsp.eq = p;
        core_strlcpy(s->eq_preset_file, path, sizeof s->eq_preset_file);
    } else {
        return;
    }
    s->dsp.eq_enabled = true;
    ui_settings_save();
}

static const ui_choice_def_t choice_preset = {TR_EQ_PRESET, 0, preset_label, preset_get, preset_set, preset_count};

static float preamp_get(void) { return S() ? S()->dsp.eq.preamp_db : 0.0f; }
static void preamp_set(float v) {
    if (!S()) return;
    S()->dsp.eq.preamp_db = v;
    ui_settings_save();
}
static const ui_menu_number_t num_preamp = {TR_PREAMP, -15.0f, 0.0f, 0.5f, preamp_get, preamp_set, ui_fmt_db_gain};

// ---- graph ----------------------------------------------------------------------------
static uint32_t eq_signature(const settings_t *s) {
    if (!s) return 0;
    uint32_t h = 2166136261u;
    const uint8_t *p = (const uint8_t *)&s->dsp.eq;
    for (size_t i = 0; i < sizeof s->dsp.eq; i++) h = (h ^ p[i]) * 16777619u;
    return h ^ (s->dsp.eq_enabled ? 0x5bd1e995u : 0u) ^ (uint32_t)theme()->id;
}

static void graph_update(eq_st_t *st) {
    if (!st->curve) return;
    const settings_t *s = S();
    const ui_theme_colors_t *t = theme();
    float resp[EQ_POINTS];
    float peak = 0.0f;
    for (int i = 0; i < EQ_POINTS; i++) {
        // 20 Hz .. 20 kHz, logarithmic.
        float f = 20.0f * powf(1000.0f, (float)i / (float)(EQ_POINTS - 1));
        float db = 0.0f;
        if (s) {
            for (uint8_t b = 0; b < s->dsp.eq.band_count && b < DSP_MAX_BANDS; b++) {
                const peq_band_t *band = &s->dsp.eq.bands[b];
                if (!band->enabled || band->freq_hz <= 0.0f || band->freq_hz >= GRAPH_FS * 0.5f) continue;
                biquad_coef_t c;
                float q = band->q > 0.0f ? band->q : 0.707f;
                biquad_design(&c, band->type, GRAPH_FS, band->freq_hz, band->gain_db, q);
                db += biquad_response_db(&c, GRAPH_FS, f);
            }
        }
        if (!(db == db)) db = 0.0f;  // NaN guard for broken presets
        resp[i] = db;
        if (fabsf(db) > peak) peak = fabsf(db);
    }
    float range = peak <= 6.0f ? 6.0f : (peak <= 12.0f ? 12.0f : 18.0f);
    int32_t mid = GRAPH_Y + GRAPH_H / 2;
    for (int i = 0; i < EQ_POINTS; i++) {
        float v = resp[i];
        if (v > range) v = range;
        if (v < -range) v = -range;
        st->pts[i].x = GRAPH_X0 + (int32_t)((float)(GRAPH_X1 - GRAPH_X0) * (float)i / (float)(EQ_POINTS - 1));
        st->pts[i].y = mid - (int32_t)(v / range * (float)(GRAPH_H / 2 - 4));
    }
    lv_line_set_points(st->curve, st->pts, EQ_POINTS);
    bool on = s && s->dsp.eq_enabled;
    lv_obj_set_style_line_color(st->curve, on ? t->accent : t->text_dim, 0);
    char buf[16];
    snprintf(buf, sizeof buf, "+%d", (int)range);
    ui_set_text(st->lbl_top, buf);
    snprintf(buf, sizeof buf, UI_MINUS "%d", (int)range);
    ui_set_text(st->lbl_bot, buf);
    st->eq_sig = eq_signature(s);
}

static lv_obj_t *small_label(lv_obj_t *parent, const char *text, int32_t x, int32_t y) {
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_remove_style_all(l);
    lv_obj_set_style_text_font(l, UI_FONT_STATUS, 0);
    lv_obj_set_style_text_color(l, theme()->text_dim, 0);
    lv_label_set_text(l, text);
    lv_obj_set_pos(l, x, y);
    return l;
}

static void graph_build(eq_st_t *st, lv_obj_t *root) {
    const ui_theme_colors_t *t = theme();
    st->graph = lv_obj_create(root);
    lv_obj_remove_style_all(st->graph);
    lv_obj_set_scrollable(st->graph, false);
    lv_obj_set_clickable(st->graph, false);
    lv_obj_set_pos(st->graph, 0, UI_TITLE_H);
    lv_obj_set_size(st->graph, UI_WIDTH, GRAPH_H + 2 * GRAPH_Y);

    // Frequency grid at 100 Hz, 1 kHz, 10 kHz.
    static const float marks[] = {100.0f, 1000.0f, 10000.0f};
    static const char *const mark_txt[] = {"100", "1k", "10k"};
    for (int i = 0; i < 3; i++) {
        float pos = logf(marks[i] / 20.0f) / logf(1000.0f);
        int32_t x = GRAPH_X0 + (int32_t)((float)(GRAPH_X1 - GRAPH_X0) * pos);
        lv_obj_t *v = lv_obj_create(st->graph);
        lv_obj_remove_style_all(v);
        lv_obj_set_style_bg_color(v, t->divider, 0);
        lv_obj_set_style_bg_opa(v, LV_OPA_COVER, 0);
        lv_obj_set_pos(v, x, GRAPH_Y + 4);
        lv_obj_set_size(v, 1, GRAPH_H - 8);
        small_label(st->graph, mark_txt[i], x + 3, GRAPH_Y + GRAPH_H - 16);
    }
    st->zero_pts[0].x = GRAPH_X0;
    st->zero_pts[0].y = GRAPH_Y + GRAPH_H / 2;
    st->zero_pts[1].x = GRAPH_X1;
    st->zero_pts[1].y = GRAPH_Y + GRAPH_H / 2;
    st->zero = lv_line_create(st->graph);
    lv_obj_remove_style_all(st->zero);
    lv_line_set_points(st->zero, st->zero_pts, 2);
    lv_obj_set_style_line_width(st->zero, 1, 0);
    lv_obj_set_style_line_color(st->zero, t->track, 0);

    st->lbl_top = small_label(st->graph, "", UI_PAD, GRAPH_Y + 2);
    small_label(st->graph, "0", UI_PAD, GRAPH_Y + GRAPH_H / 2 - 8);
    st->lbl_bot = small_label(st->graph, "", UI_PAD, GRAPH_Y + GRAPH_H - 16);

    st->curve = lv_line_create(st->graph);
    lv_obj_remove_style_all(st->curve);
    lv_obj_set_style_line_width(st->curve, 2, 0);
    lv_obj_set_style_line_rounded(st->curve, true, 0);
    graph_update(st);
}

// ---- rows -----------------------------------------------------------------------------
static void eq_fill(void *user, uint32_t index, ui_row_t *row) {
    (void)user;
    const settings_t *s = S();
    switch (index) {
    case ROW_ENABLED:
        row->icon = ICON_SLIDERS;
        core_strlcpy(row->text, tr(TR_EQUALIZER), sizeof row->text);
        row->kind = UI_ROW_TOGGLE;
        row->on = s && s->dsp.eq_enabled;
        break;
    case ROW_PRESET:
        row->icon = ICON_LIST;
        core_strlcpy(row->text, tr(TR_EQ_PRESET), sizeof row->text);
        core_strlcpy(row->value, s && s->dsp.eq.name[0] ? s->dsp.eq.name : "—", sizeof row->value);
        break;
    case ROW_PREAMP:
        row->icon = ICON_VOL_DOWN;
        core_strlcpy(row->text, tr(TR_PREAMP), sizeof row->text);
        ui_fmt_db_gain(s ? s->dsp.eq.preamp_db : 0.0f, row->value, sizeof row->value);
        break;
    default:
        break;
    }
}

static void eq_open(ui_screen_t *s, const void *arg) {
    (void)arg;
    eq_st_t *st = s->st;
    ui_list_init(&st->list, eq_fill, st, 3, true);
    st->list.count = ROW_COUNT;
}

static void eq_build(ui_screen_t *s, lv_obj_t *root) {
    eq_st_t *st = s->st;
    ui_title_build(&st->title, root, tr(TR_EQUALIZER));
    graph_build(st, root);
    ui_list_build(&st->list, root, 0, UI_TITLE_H + GRAPH_H + 2 * GRAPH_Y + 6, UI_WIDTH);
}

static void eq_unbuild(ui_screen_t *s) {
    eq_st_t *st = s->st;
    ui_list_unbuild(&st->list);
    st->graph = st->curve = st->zero = st->lbl_top = st->lbl_bot = NULL;
}

static bool eq_input(ui_screen_t *s, const ui_input_t *in) {
    eq_st_t *st = s->st;
    settings_t *set = S();
    switch (in->type) {
    case UI_IN_ROTATE:
        ui_list_rotate(&st->list, in->steps);
        return true;
    case UI_IN_SELECT:
        if (!set) return true;
        if (st->list.sel == ROW_ENABLED) {
            set->dsp.eq_enabled = !set->dsp.eq_enabled;
            ui_settings_save();
            ui_list_refresh(&st->list);
            graph_update(st);
        } else if (st->list.sel == ROW_PRESET) {
            ui_menu_choice_open(&choice_preset);
        } else if (st->list.sel == ROW_PREAMP) {
            ui_menu_number_open(&num_preamp);
        }
        return true;
    default:
        return false;
    }
}

static void eq_event(ui_screen_t *s, const core_event_t *ev) {
    eq_st_t *st = s->st;
    if (ev->type == EV_NONE) {
        ui_list_refresh(&st->list);
        if (eq_signature(S()) != st->eq_sig) graph_update(st);
    }
}

static void eq_tick(ui_screen_t *s, uint32_t now) {
    (void)now;
    eq_st_t *st = s->st;
    // Values can change from the preamp editor or the web interface.
    if (eq_signature(S()) != st->eq_sig) {
        graph_update(st);
        ui_list_refresh(&st->list);
    }
}

const ui_screen_ops_t scr_eq_ops = {
    .name = "eq",
    .state_size = sizeof(eq_st_t),
    .open = eq_open,
    .build = eq_build,
    .unbuild = eq_unbuild,
    .input = eq_input,
    .event = eq_event,
    .tick = eq_tick,
};
