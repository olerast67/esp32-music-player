// SPDX-License-Identifier: Apache-2.0
// Read-only screens: Wi-Fi and web interface status, the signal path and a text
// viewer (licenses).
#include <stdlib.h>

#include "ui_priv.h"

static lv_obj_t *mk_label(lv_obj_t *parent, const lv_font_t *font, lv_color_t c) {
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_remove_style_all(l);
    lv_obj_set_scrollable(l, false);
    lv_obj_set_clickable(l, false);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, c, 0);
    lv_label_set_text_static(l, "");
    return l;
}

// ===========================================================================
// Wi-Fi and web interface
// ===========================================================================
enum { WR_STATE = 0, WR_SSID, WR_PASS, WR_ADDR, WR_CLIENTS, WR_MAX };

typedef struct {
    ui_title_t title;
    ui_list_t list;
    bool wifi_mode;
    wifi_status_t w;
    uint8_t rows[WR_MAX];
    uint8_t n;
    uint32_t sig, last_poll;
    lv_obj_t *hint;
} wifi_st_t;

static bool in_wifi_mode(void) {
    const settings_t *s = ui_settings();
    return s && s->mode == OUTPUT_MODE_WIFI;
}

static uint32_t wifi_poll(wifi_st_t *st) {
    memset(&st->w, 0, sizeof st->w);
    if (ui_model()->wifi_status) ui_model()->wifi_status(&st->w);
    st->n = 0;
    st->rows[st->n++] = WR_STATE;
    if (st->w.ssid[0]) st->rows[st->n++] = WR_SSID;
    if (st->w.state == WIFI_STATE_AP && st->w.password[0]) st->rows[st->n++] = WR_PASS;
    if (st->w.address[0] && (st->w.state == WIFI_STATE_AP || st->w.state == WIFI_STATE_STA_CONNECTED))
        st->rows[st->n++] = WR_ADDR;
    if (st->w.state == WIFI_STATE_AP) st->rows[st->n++] = WR_CLIENTS;
    return ui_hash(st->w.ssid) ^ ui_hash(st->w.address) ^ ui_hash(st->w.password) ^ ((uint32_t)st->w.state << 24) ^
           st->w.clients;
}

static void wifi_fill(void *user, uint32_t index, ui_row_t *row) {
    wifi_st_t *st = user;
    if (!st->wifi_mode) {
        row->icon = ICON_WIFI;
        row->flags = UI_ROWF_ACCENT_TEXT;
        core_strlcpy(row->text, tr(TR_WIFI_SWITCH_MODE), sizeof row->text);
        return;
    }
    if (index >= st->n) return;
    row->flags = UI_ROWF_DIM | UI_ROWF_VALUE_STRONG | UI_ROWF_VALUE_FIRST;
    switch (st->rows[index]) {
    case WR_STATE: {
        row->icon = ICON_SIGNAL;
        core_strlcpy(row->text, tr(TR_WIFI_STATUS), sizeof row->text);
        tr_id_t id = st->w.state == WIFI_STATE_AP             ? TR_WIFI_AP
                     : st->w.state == WIFI_STATE_STA_CONNECTED ? TR_WIFI_CONNECTED
                     : st->w.state == WIFI_STATE_STARTING      ? TR_WIFI_STARTING
                     : st->w.state == WIFI_STATE_ERROR         ? TR_WIFI_ERROR
                                                               : TR_WIFI_OFF;
        core_strlcpy(row->value, tr(id), sizeof row->value);
        if (st->w.state == WIFI_STATE_ERROR) row->flags |= UI_ROWF_VALUE_WARN;
        break;
    }
    case WR_SSID:
        row->icon = ICON_WIFI;
        core_strlcpy(row->text, tr(TR_WIFI_NETWORK), sizeof row->text);
        core_strlcpy(row->value, st->w.ssid, sizeof row->value);
        break;
    case WR_PASS:
        row->icon = ICON_KEY;
        core_strlcpy(row->text, tr(TR_WIFI_PASSWORD), sizeof row->text);
        core_strlcpy(row->value, st->w.password, sizeof row->value);
        break;
    case WR_ADDR:
        row->icon = ICON_GLOBE;
        core_strlcpy(row->text, tr(TR_WIFI_ADDRESS), sizeof row->text);
        core_strlcpy(row->value, st->w.address, sizeof row->value);
        row->flags |= UI_ROWF_VALUE_GOOD;
        break;
    case WR_CLIENTS:
        row->icon = ICON_USERS;
        core_strlcpy(row->text, tr(TR_WIFI_CLIENTS), sizeof row->text);
        tr_count(TR_DEVICES_FMT, st->w.clients, row->value, sizeof row->value);
        break;
    default:
        break;
    }
}

static void wifi_open(ui_screen_t *s, const void *arg) {
    (void)arg;
    wifi_st_t *st = s->st;
    ui_list_init(&st->list, wifi_fill, st, WR_MAX, true);
}

static void wifi_build(ui_screen_t *s, lv_obj_t *root) {
    wifi_st_t *st = s->st;
    const ui_theme_colors_t *t = theme();
    st->wifi_mode = in_wifi_mode();
    st->sig = wifi_poll(st);
    st->last_poll = ui_now();
    ui_title_build(&st->title, root, tr(TR_WIFI_WEB));
    st->hint = NULL;
    if (!st->wifi_mode) {
        ui_empty_build(root, UI_TITLE_H, UI_CONTENT_H - UI_TITLE_H - UI_ROW_H - 12, ICON_GLOBE, tr(TR_WIFI_OFF_HINT),
                       NULL);
        st->list.rows = 1;
        st->list.readonly = false;
        st->list.count = 1;
        ui_list_build(&st->list, root, 0, UI_CONTENT_H - UI_ROW_H - 8, UI_WIDTH);
        return;
    }
    st->list.rows = WR_MAX;
    st->list.readonly = true;
    st->list.count = st->n;
    ui_list_build(&st->list, root, 0, UI_TITLE_H, UI_WIDTH);
    if (st->w.state == WIFI_STATE_AP || st->w.state == WIFI_STATE_STA_CONNECTED) {
        st->hint = mk_label(root, UI_FONT_SMALL, t->text_dim);
        char buf[200];
        ui_text_wrap(UI_FONT_SMALL, tr(TR_WIFI_OPEN_BROWSER), UI_WIDTH - 2 * UI_PAD, 2, buf, sizeof buf);
        lv_label_set_text(st->hint, buf);
        lv_obj_set_pos(st->hint, UI_PAD, UI_TITLE_H + (int32_t)st->n * UI_ROW_H + 10);
    }
}

static void wifi_unbuild(ui_screen_t *s) {
    wifi_st_t *st = s->st;
    ui_list_unbuild(&st->list);
    st->hint = NULL;
}

static bool wifi_input(ui_screen_t *s, const ui_input_t *in) {
    wifi_st_t *st = s->st;
    if (!st->wifi_mode && in->type == UI_IN_SELECT) {
        settings_t *set = ui_settings();
        if (set) {
            set->mode = OUTPUT_MODE_WIFI;
            ui_settings_save();
        }
        if (ui_model()->set_mode) ui_model()->set_mode(OUTPUT_MODE_WIFI);
        ui_toast(tr(TR_MODE_SWITCHING));
        return true;
    }
    if (in->type == UI_IN_ROTATE) {
        ui_list_rotate(&st->list, in->steps);
        return true;
    }
    return false;
}

static void wifi_refresh(wifi_st_t *st, bool force) {
    if (in_wifi_mode() != st->wifi_mode) {
        ui_rebuild_visible();
        return;
    }
    uint8_t old_n = st->n;
    uint32_t sig = wifi_poll(st);
    if (!force && sig == st->sig) return;
    st->sig = sig;
    if (st->n != old_n || (st->hint == NULL) != !(st->w.state == WIFI_STATE_AP ||
                                                   st->w.state == WIFI_STATE_STA_CONNECTED)) {
        ui_rebuild_visible();
        return;
    }
    ui_list_refresh(&st->list);
}

static void wifi_event(ui_screen_t *s, const core_event_t *ev) {
    if (ev->type == EV_WIFI_STATE || ev->type == EV_MODE_CHANGED || ev->type == EV_NONE) wifi_refresh(s->st, true);
}

static void wifi_tick(ui_screen_t *s, uint32_t now) {
    wifi_st_t *st = s->st;
    if (now - st->last_poll < 1000u) return;
    st->last_poll = now;
    wifi_refresh(st, false);
}

const ui_screen_ops_t scr_wifi_ops = {
    .name = "wifi",
    .state_size = sizeof(wifi_st_t),
    .open = wifi_open,
    .build = wifi_build,
    .unbuild = wifi_unbuild,
    .input = wifi_input,
    .event = wifi_event,
    .tick = wifi_tick,
};

// ===========================================================================
// Signal path
// ===========================================================================
#define SP_MAX_ROWS 16
#define SP_VISIBLE 6

enum { SPR_SOURCE = 0, SPR_PROC, SPR_STAGE, SPR_VOLUME, SPR_OUTPUT, SPR_DEVICE };

typedef struct {
    uint8_t kind;
    uint32_t flag;  // SPR_STAGE: which stage
} sp_row_t;

typedef struct {
    ui_title_t title;
    ui_list_t list;
    sp_row_t rows[SP_MAX_ROWS];
    uint32_t n;
    uint32_t sig;
    lv_obj_t *status_icon, *status_text, *empty;
} sp_st_t;

static const struct {
    uint32_t flag;
    tr_id_t name;
} s_stages[] = {
    {DSP_FLAG_RG, TR_REPLAYGAIN},       {DSP_FLAG_EQ, TR_EQUALIZER},        {DSP_FLAG_CROSSFEED, TR_CROSSFEED},
    {DSP_FLAG_SW_VOLUME, TR_SP_VOLUME_SW}, {DSP_FLAG_LIMITER, TR_SP_LIMITER}, {DSP_FLAG_DITHER, TR_SP_DITHER},
    {DSP_FLAG_RESAMPLE, TR_SP_RESAMPLE},
};

static void fmt_pcm(const audio_format_t *f, char *out, size_t n) {
    if (f->sample_rate == 0) {
        core_strlcpy(out, "—", n);
        return;
    }
    if (f->dop) {
        core_strlcpy(out, tr(TR_SP_DOP), n);
        return;
    }
    char rate[24];
    ui_fmt_rate(f->sample_rate, rate, sizeof rate);
    snprintf(out, n, "%u %s " UI_MIDDOT " %s", (unsigned)f->bits, tr(TR_UNIT_BITS), rate);
}

static uint32_t sp_signature(const player_status_t *ps) {
    return ((uint32_t)ps->codec << 24) ^ ps->src_fmt.sample_rate ^ ((uint32_t)ps->src_fmt.bits << 16) ^
           (ps->out_fmt.sample_rate * 3u) ^ ((uint32_t)ps->out_fmt.bits << 8) ^ (ps->dsp_flags << 4) ^
           (ps->bitperfect ? 0x80000000u : 0u) ^ ui_hash(ps->sink_detail) ^ (ps->queue_length ? 1u : 0u) ^
           ((uint32_t)theme()->id << 28) ^ (uint32_t)i18n_get_lang();
}

static void sp_rows(sp_st_t *st) {
    const player_status_t *ps = ui_status();
    st->n = 0;
    st->rows[st->n++] = (sp_row_t){SPR_SOURCE, 0};
    st->rows[st->n++] = (sp_row_t){SPR_PROC, 0};
    for (size_t i = 0; i < CORE_ARRAY_SIZE(s_stages) && st->n < SP_MAX_ROWS - 3; i++)
        if (ps->dsp_flags & s_stages[i].flag) st->rows[st->n++] = (sp_row_t){SPR_STAGE, s_stages[i].flag};
    st->rows[st->n++] = (sp_row_t){SPR_VOLUME, 0};
    st->rows[st->n++] = (sp_row_t){SPR_OUTPUT, 0};
    st->rows[st->n++] = (sp_row_t){SPR_DEVICE, 0};
}

static uint32_t stage_count(uint32_t flags) {
    uint32_t c = 0;
    for (size_t i = 0; i < CORE_ARRAY_SIZE(s_stages); i++)
        if (flags & s_stages[i].flag) c++;
    return c;
}

static void sp_fill(void *user, uint32_t index, ui_row_t *row) {
    sp_st_t *st = user;
    if (index >= st->n) return;
    const player_status_t *ps = ui_status();
    const sp_row_t *r = &st->rows[index];
    row->flags = UI_ROWF_DIM | UI_ROWF_VALUE_STRONG | UI_ROWF_VALUE_FIRST;
    switch (r->kind) {
    case SPR_SOURCE: {
        row->icon = ICON_FILE_AUDIO;
        core_strlcpy(row->text, tr(TR_SP_SOURCE), sizeof row->text);
        char pcm[48];
        fmt_pcm(&ps->src_fmt, pcm, sizeof pcm);
        const char *codec = ui_codec_name(ps->codec);
        if (ps->src_fmt.dop || !codec[0])
            core_strlcpy(row->value, codec[0] ? codec : pcm, sizeof row->value);
        else
            snprintf(row->value, sizeof row->value, "%s " UI_MIDDOT " %s", codec, pcm);
        break;
    }
    case SPR_PROC: {
        row->icon = ICON_SLIDERS;
        core_strlcpy(row->text, tr(TR_SP_PROCESSING), sizeof row->text);
        uint32_t c = stage_count(ps->dsp_flags);
        if (c == 0)
            core_strlcpy(row->value, tr(TR_SP_NONE), sizeof row->value);
        else
            snprintf(row->value, sizeof row->value, "%u", (unsigned)c);
        break;
    }
    case SPR_STAGE:
        row->flags = UI_ROWF_INDENT;
        row->icon = ICON_ARROW_RIGHT;
        for (size_t i = 0; i < CORE_ARRAY_SIZE(s_stages); i++)
            if (s_stages[i].flag == r->flag) core_strlcpy(row->text, tr(s_stages[i].name), sizeof row->text);
        if (r->flag == DSP_FLAG_RESAMPLE && ps->src_fmt.sample_rate && ps->out_fmt.sample_rate) {
            char a[16], b[24];
            ui_fmt_rate_num(ps->src_fmt.sample_rate, a, sizeof a);
            ui_fmt_rate(ps->out_fmt.sample_rate, b, sizeof b);
            snprintf(row->value, sizeof row->value, "%s " "\xE2\x86\x92" " %s", a, b);
        }
        break;
    case SPR_VOLUME:
        row->icon = ICON_VOL_UP;
        core_strlcpy(row->text, tr(TR_SP_VOLUME_STAGE), sizeof row->text);
        core_strlcpy(row->value, tr(ps->dsp_flags & DSP_FLAG_SW_VOLUME ? TR_SP_VOLUME_SW : TR_SP_VOLUME_HW),
                     sizeof row->value);
        break;
    case SPR_OUTPUT:
        row->icon = ICON_ARROW_RIGHT;
        core_strlcpy(row->text, tr(TR_SP_OUTPUT), sizeof row->text);
        fmt_pcm(&ps->out_fmt, row->value, sizeof row->value);
        break;
    case SPR_DEVICE:
        row->icon = ICON_HEADPHONES;
        core_strlcpy(row->text, tr(TR_SP_DEVICE), sizeof row->text);
        core_strlcpy(row->value, ps->sink_detail[0] ? ps->sink_detail : ps->sink_name, sizeof row->value);
        break;
    default:
        break;
    }
}

static void sp_status(sp_st_t *st) {
    if (!st->status_text) return;
    const ui_theme_colors_t *t = theme();
    const player_status_t *ps = ui_status();
    const settings_t *s = ui_settings();
    const char *icon, *text;
    lv_color_t c;
    if (ps->bitperfect) {
        icon = ICON_CHECK;
        text = tr(TR_SP_BITPERFECT_FULL);
        c = t->good;
    } else if (s && s->mode == OUTPUT_MODE_BLUETOOTH) {
        icon = ICON_BLUETOOTH;
        text = tr(TR_SP_BT_NOTE);
        c = t->text_dim;
    } else {
        icon = ICON_SLIDERS;
        text = tr(TR_SP_PROCESSED);
        c = t->text_dim;
    }
    ui_set_text(st->status_icon, icon);
    ui_set_text(st->status_text, text);
    lv_obj_set_style_text_color(st->status_icon, c, 0);
    lv_obj_set_style_text_color(st->status_text, c, 0);
}

static void sp_open(ui_screen_t *s, const void *arg) {
    (void)arg;
    sp_st_t *st = s->st;
    ui_list_init(&st->list, sp_fill, st, SP_VISIBLE, true);
    st->list.readonly = true;
}

static void sp_build(ui_screen_t *s, lv_obj_t *root) {
    sp_st_t *st = s->st;
    const ui_theme_colors_t *t = theme();
    const player_status_t *ps = ui_status();
    ui_title_build(&st->title, root, tr(TR_SIGNAL_PATH));
    st->sig = sp_signature(ps);
    st->status_icon = st->status_text = st->empty = NULL;
    if (ps->queue_length == 0 || ps->src_fmt.sample_rate == 0) {
        st->empty = ui_empty_build(root, UI_TITLE_H, UI_CONTENT_H - UI_TITLE_H, ICON_STREAM, tr(TR_NOTHING_PLAYING),
                                   NULL);
        return;
    }
    sp_rows(st);
    st->list.count = st->n;
    ui_list_build(&st->list, root, 0, UI_TITLE_H, UI_WIDTH);
    // The verdict follows the last row (or sits at the bottom when the list scrolls).
    uint32_t shown = st->n < SP_VISIBLE ? st->n : SP_VISIBLE;
    int32_t y = UI_TITLE_H + (int32_t)shown * UI_ROW_H + (st->n < SP_VISIBLE ? 10 : 4);
    st->status_icon = mk_label(root, UI_FONT_BODY, t->good);
    lv_obj_set_pos(st->status_icon, UI_PAD, y);
    lv_obj_set_width(st->status_icon, UI_ICON_W);
    lv_obj_set_style_text_align(st->status_icon, LV_TEXT_ALIGN_CENTER, 0);
    st->status_text = mk_label(root, UI_FONT_BODY, t->good);
    lv_obj_set_pos(st->status_text, UI_PAD + UI_ICON_W + UI_GAP, y);
    sp_status(st);
}

static void sp_unbuild(ui_screen_t *s) {
    sp_st_t *st = s->st;
    ui_list_unbuild(&st->list);
    st->status_icon = st->status_text = st->empty = NULL;
}

static bool sp_input(ui_screen_t *s, const ui_input_t *in) {
    sp_st_t *st = s->st;
    if (in->type == UI_IN_ROTATE) {
        ui_list_rotate(&st->list, in->steps);
        return true;
    }
    return in->type == UI_IN_SELECT || in->type == UI_IN_SELECT_LONG;
}

static void sp_check(sp_st_t *st) {
    const player_status_t *ps = ui_status();
    uint32_t sig = sp_signature(ps);
    if (sig == st->sig) return;
    bool had = st->empty == NULL;
    bool has = ps->queue_length && ps->src_fmt.sample_rate;
    uint32_t old_n = st->n;
    if (has) sp_rows(st);
    if (had != has || st->n != old_n) {
        ui_rebuild_visible();
        return;
    }
    st->sig = sig;
    ui_list_refresh(&st->list);
    sp_status(st);
}

static void sp_event(ui_screen_t *s, const core_event_t *ev) {
    if (ev->type == EV_TRACK_CHANGED || ev->type == EV_PLAYER_STATE || ev->type == EV_NONE ||
        ev->type == EV_MODE_CHANGED)
        sp_check(s->st);
}

static void sp_tick(ui_screen_t *s, uint32_t now) {
    (void)now;
    sp_check(s->st);
}

const ui_screen_ops_t scr_signal_ops = {
    .name = "signal_path",
    .state_size = sizeof(sp_st_t),
    .open = sp_open,
    .build = sp_build,
    .unbuild = sp_unbuild,
    .input = sp_input,
    .event = sp_event,
    .tick = sp_tick,
};

// ===========================================================================
// Text viewer
// ===========================================================================
#define TXT_MAX_BYTES (96 * 1024)
#define TXT_MAX_LINES 6000
#define TXT_VISIBLE 11
#define TXT_LINE_H 17
#define TXT_W (UI_WIDTH - 2 * UI_PAD - 6)

typedef struct {
    ui_text_arg_t a;
    char *text;       // owned (malloc from read_text_file, or core_strdup fallback)
    bool text_malloc;
    uint32_t *line_off;
    uint16_t *line_len;
    uint32_t lines;
    uint32_t top;
    ui_title_t title;
    lv_obj_t *label[TXT_VISIBLE];
    lv_obj_t *thumb;
} text_st_t;

static void text_layout(text_st_t *st) {
    st->lines = 0;
    if (!st->text) return;
    st->line_off = core_malloc(TXT_MAX_LINES * sizeof(uint32_t));
    st->line_len = core_malloc(TXT_MAX_LINES * sizeof(uint16_t));
    if (!st->line_off || !st->line_len) return;
    size_t pos = 0, len = strlen(st->text);
    while (pos < len && st->lines < TXT_MAX_LINES) {
        size_t next = 0;
        size_t l = ui_text_line_break(UI_FONT_SMALL, st->text + pos, TXT_W, &next);
        if (l > 0xFFFF) l = 0xFFFF;
        st->line_off[st->lines] = (uint32_t)pos;
        st->line_len[st->lines] = (uint16_t)l;
        st->lines++;
        if (next == 0) next = 1;
        pos += next;
    }
}

static void text_open(ui_screen_t *s, const void *arg) {
    text_st_t *st = s->st;
    st->a = *(const ui_text_arg_t *)arg;
    const ui_model_t *m = ui_model();
    st->text = m->read_text_file ? m->read_text_file(st->a.path, TXT_MAX_BYTES) : NULL;
    st->text_malloc = st->text != NULL;
    if (!st->text) st->text = core_strdup(st->a.fallback ? st->a.fallback : "");
    // Normalise CR LF and repair broken UTF-8 before LVGL sees the text.
    if (st->text) {
        char *w = st->text;
        for (char *r = st->text; *r; r++)
            if (*r != '\r') *w++ = *r;
        *w = '\0';
        ui_text_sanitize(st->text);
    }
    text_layout(st);
}

static void text_show(text_st_t *st) {
    char buf[512];
    for (int i = 0; i < TXT_VISIBLE; i++) {
        if (!st->label[i]) continue;
        uint32_t li = st->top + (uint32_t)i;
        if (li < st->lines) {
            size_t l = st->line_len[li] < sizeof buf - 1 ? st->line_len[li] : sizeof buf - 1;
            memcpy(buf, st->text + st->line_off[li], l);
            buf[l] = '\0';
            ui_set_text(st->label[i], buf);
        } else {
            ui_set_text(st->label[i], "");
        }
    }
    if (!st->thumb) return;
    if (st->lines <= TXT_VISIBLE) {
        lv_obj_set_hidden(st->thumb, true);
        return;
    }
    int32_t track = TXT_VISIBLE * TXT_LINE_H;
    int32_t h = (int32_t)((int64_t)track * TXT_VISIBLE / st->lines);
    if (h < 14) h = 14;
    uint32_t max_top = st->lines - TXT_VISIBLE;
    int32_t y = UI_TITLE_H + 4 + (int32_t)((int64_t)(track - h) * st->top / max_top);
    lv_obj_set_pos(st->thumb, UI_WIDTH - 3, y);
    lv_obj_set_height(st->thumb, h);
    lv_obj_set_hidden(st->thumb, false);
}

static void text_build(ui_screen_t *s, lv_obj_t *root) {
    text_st_t *st = s->st;
    const ui_theme_colors_t *t = theme();
    ui_title_build(&st->title, root, st->a.title);
    for (int i = 0; i < TXT_VISIBLE; i++) {
        st->label[i] = mk_label(root, UI_FONT_SMALL, t->text);
        lv_label_set_long_mode(st->label[i], LV_LABEL_LONG_MODE_CLIP);
        lv_obj_set_width(st->label[i], TXT_W + 4);
        lv_obj_set_pos(st->label[i], UI_PAD, UI_TITLE_H + 4 + i * TXT_LINE_H);
    }
    st->thumb = lv_obj_create(root);
    lv_obj_remove_style_all(st->thumb);
    lv_obj_set_width(st->thumb, 3);
    lv_obj_set_style_radius(st->thumb, 2, 0);
    lv_obj_set_style_bg_color(st->thumb, t->track, 0);
    lv_obj_set_style_bg_opa(st->thumb, LV_OPA_COVER, 0);
    text_show(st);
}

static void text_unbuild(ui_screen_t *s) {
    text_st_t *st = s->st;
    memset(st->label, 0, sizeof st->label);
    st->thumb = NULL;
}

static void text_close(ui_screen_t *s) {
    text_st_t *st = s->st;
    if (st->text_malloc)
        free(st->text);  // read_text_file returns malloc'ed memory (ui_model.h)
    else
        core_free(st->text);
    core_free(st->line_off);
    core_free(st->line_len);
    st->text = NULL;
}

static bool text_input(ui_screen_t *s, const ui_input_t *in) {
    text_st_t *st = s->st;
    if (in->type == UI_IN_ROTATE || in->type == UI_IN_NEXT || in->type == UI_IN_PREV) {
        int32_t page = TXT_VISIBLE - 1;
        int32_t step = in->type == UI_IN_ROTATE ? in->steps : (in->type == UI_IN_NEXT ? page : -page);
        int64_t top = (int64_t)st->top + step;
        int64_t max_top = st->lines > TXT_VISIBLE ? st->lines - TXT_VISIBLE : 0;
        if (top < 0) top = 0;
        if (top > max_top) top = max_top;
        if ((uint32_t)top != st->top) {
            st->top = (uint32_t)top;
            text_show(st);
        }
        return true;
    }
    return in->type == UI_IN_SELECT || in->type == UI_IN_SELECT_LONG;
}

const ui_screen_ops_t scr_text_ops = {
    .name = "text",
    .state_size = sizeof(text_st_t),
    .open = text_open,
    .build = text_build,
    .unbuild = text_unbuild,
    .input = text_input,
    .close = text_close,
};
