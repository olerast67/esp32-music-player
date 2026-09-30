// SPDX-License-Identifier: Apache-2.0
// Status bar (20 px): output mode, play state, source format and the signal path on
// the left; sleep timer, scan, hold and battery on the right. Elements are dropped
// from the least important one when the width runs out.
#include "ui_priv.h"

typedef struct {
    lv_obj_t *bar, *line;
    lv_obj_t *mode, *state, *fmt, *badge;
    lv_obj_t *pct, *bat, *charge, *hold, *sleep, *scan;
    char sig[320];
} status_t;

static status_t S;

static lv_obj_t *mk(lv_obj_t *parent) {
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_remove_style_all(l);
    lv_obj_set_scrollable(l, false);
    lv_obj_set_clickable(l, false);
    lv_obj_set_style_text_font(l, UI_FONT_STATUS, 0);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_CLIP);
    lv_label_set_text_static(l, "");
    lv_obj_set_y(l, (UI_STATUS_H - lv_font_get_line_height(UI_FONT_STATUS)) / 2);
    return l;
}

void status_create(lv_obj_t *parent) {
    memset(&S, 0, sizeof S);
    S.bar = lv_obj_create(parent);
    lv_obj_remove_style_all(S.bar);
    lv_obj_set_scrollable(S.bar, false);
    lv_obj_set_clickable(S.bar, false);
    lv_obj_set_pos(S.bar, 0, 0);
    lv_obj_set_size(S.bar, UI_WIDTH, UI_STATUS_H);
    lv_obj_set_style_bg_opa(S.bar, LV_OPA_COVER, 0);
    S.line = lv_obj_create(S.bar);
    lv_obj_remove_style_all(S.line);
    lv_obj_set_pos(S.line, 0, UI_STATUS_H - 1);
    lv_obj_set_size(S.line, UI_WIDTH, 1);
    lv_obj_set_style_bg_opa(S.line, LV_OPA_COVER, 0);
    S.mode = mk(S.bar);
    S.state = mk(S.bar);
    S.fmt = mk(S.bar);
    S.badge = mk(S.bar);
    S.pct = mk(S.bar);
    S.bat = mk(S.bar);
    S.charge = mk(S.bar);
    S.hold = mk(S.bar);
    S.sleep = mk(S.bar);
    S.scan = mk(S.bar);
    status_restyle();
}

void status_restyle(void) {
    if (!S.bar) return;
    const ui_theme_colors_t *t = theme();
    lv_obj_set_style_bg_color(S.bar, t->surface, 0);
    lv_obj_set_style_bg_color(S.line, t->divider, 0);
    lv_obj_set_style_bg_opa(S.line, t->id == THEME_DARK ? LV_OPA_TRANSP : LV_OPA_COVER, 0);
    S.sig[0] = '\0';
    status_update(true);
}

static const char *battery_icon(unsigned pct) {
    if (pct >= 88) return ICON_BAT_FULL;
    if (pct >= 63) return ICON_BAT_3;
    if (pct >= 38) return ICON_BAT_HALF;
    if (pct >= 13) return ICON_BAT_1;
    return ICON_BAT_EMPTY;
}

// Place label at x with its text width; hidden when text is empty. Returns next x.
static int32_t place(lv_obj_t *l, const char *text, int32_t x, int32_t gap) {
    ui_set_text(l, text);
    if (!text || !*text) {
        lv_obj_set_hidden(l, true);
        return x;
    }
    int32_t w = ui_text_width(UI_FONT_STATUS, text);
    lv_obj_set_hidden(l, false);
    lv_obj_set_x(l, x);
    lv_obj_set_width(l, w + 1);
    return x + w + gap;
}

static int32_t place_right(lv_obj_t *l, const char *text, int32_t right, int32_t gap) {
    ui_set_text(l, text);
    if (!text || !*text) {
        lv_obj_set_hidden(l, true);
        return right;
    }
    int32_t w = ui_text_width(UI_FONT_STATUS, text);
    lv_obj_set_hidden(l, false);
    lv_obj_set_x(l, right - w);
    lv_obj_set_width(l, w + 1);
    return right - w - gap;
}

static void dsp_list(uint32_t flags, char *out, size_t n) {
    out[0] = '\0';
    static const struct {
        uint32_t f;
        tr_id_t name;
    } names[] = {{DSP_FLAG_EQ, TR_EQ_SHORT}, {DSP_FLAG_RG, TR_RG_SHORT}, {DSP_FLAG_CROSSFEED, TR_CROSSFEED_SHORT}};
    for (size_t i = 0; i < CORE_ARRAY_SIZE(names); i++) {
        if (!(flags & names[i].f)) continue;
        if (out[0]) core_strlcat(out, " " UI_MIDDOT " ", n);
        core_strlcat(out, tr(names[i].name), n);
    }
}

void status_update(bool force) {
    if (!S.bar) return;
    const ui_theme_colors_t *t = theme();
    const player_status_t *st = ui_status();
    const settings_t *set = ui_settings();
    const battery_status_t *bat = ui_battery();
    output_mode_t mode = set ? set->mode : OUTPUT_MODE_WIRED;

    // ---- gather ----
    const char *mode_icon = mode == OUTPUT_MODE_BLUETOOTH ? ICON_BLUETOOTH
                            : mode == OUTPUT_MODE_WIFI    ? ICON_WIFI
                                                          : ICON_HEADPHONES;
    bool active = st && st->queue_length > 0 && st->state != PLAYER_STOPPED;
    const char *state_icon = !active ? "" : (st->state == PLAYER_PLAYING ? ICON_PLAY : ICON_PAUSE);
    char fmt[40] = "";
    char badge[80] = "";
    int badge_kind = 0;  // 0 dim, 1 good, 2 warn
    if (active) {
        ui_fmt_format_short(st->codec, &st->src_fmt, st->bitrate_kbps, fmt, sizeof fmt);
        if (mode == OUTPUT_MODE_BLUETOOTH) {
            bt_status_t bt;
            memset(&bt, 0, sizeof bt);
            if (ui_model()->bt_status) ui_model()->bt_status(&bt);
            if (bt.state == BT_STATE_CONNECTED && bt.bitrate_kbps)
                snprintf(badge, sizeof badge, "%s %u %s", bt.codec, (unsigned)bt.bitrate_kbps, tr(TR_UNIT_KBPS));
            else if (bt.state == BT_STATE_CONNECTED)
                core_strlcpy(badge, bt.codec, sizeof badge);
            else {
                core_strlcpy(badge, tr(TR_BT_DISCONNECTED), sizeof badge);
                badge_kind = 2;
            }
        } else if (st->bitperfect) {
            core_strlcpy(badge, tr(TR_BITPERFECT), sizeof badge);
            badge_kind = 1;
        } else if (st->dsp_flags & (DSP_FLAG_EQ | DSP_FLAG_RG | DSP_FLAG_CROSSFEED)) {
            dsp_list(st->dsp_flags, badge, sizeof badge);
        } else if (st->src_fmt.dop) {
            core_strlcpy(badge, "DoP", sizeof badge);
        } else {
            core_strlcpy(badge, tr(TR_DSP_BYPASS), sizeof badge);
        }
    } else {
        core_strlcpy(fmt,
                     tr(mode == OUTPUT_MODE_BLUETOOTH ? TR_MODE_BLUETOOTH
                        : mode == OUTPUT_MODE_WIFI    ? TR_MODE_WIFI
                                                      : TR_MODE_WIRED),
                     sizeof fmt);
    }
    char pct[16] = "";
    const char *bat_icon = "";
    bool charging = false, low = false;
    if (bat && bat->present) {
        ui_fmt_percent(bat->percent, pct, sizeof pct);
        bat_icon = battery_icon(bat->percent);
        charging = bat->charging;
        low = !charging && bat->percent <= 15;
    }
    bool hold = ui_hold_active();
    bool sleep = st && st->sleep_left_s > 0;
    bool scan = ui_scanning();

    char sig[sizeof S.sig];
    snprintf(sig, sizeof sig, "%d|%s|%s|%s|%d|%s|%s|%d%d%d%d%d|%d", (int)mode, state_icon, fmt, badge, badge_kind, pct,
             bat_icon, charging, low, hold, sleep, scan, (int)t->id);
    if (!force && strcmp(sig, S.sig) == 0) return;
    core_strlcpy(S.sig, sig, sizeof S.sig);

    // ---- colours ----
    lv_obj_set_style_text_color(S.mode, t->text, 0);
    lv_obj_set_style_text_color(S.state, t->text, 0);
    lv_obj_set_style_text_color(S.fmt, t->text, 0);
    lv_obj_set_style_text_color(S.badge, badge_kind == 1 ? t->good : badge_kind == 2 ? t->warn : t->text_dim, 0);
    lv_obj_set_style_text_color(S.pct, low ? t->warn : t->text, 0);
    lv_obj_set_style_text_color(S.bat, low ? t->warn : t->text, 0);
    lv_obj_set_style_text_color(S.charge, t->good, 0);
    lv_obj_set_style_text_color(S.hold, t->accent, 0);
    lv_obj_set_style_text_color(S.sleep, t->text_dim, 0);
    lv_obj_set_style_text_color(S.scan, t->text_dim, 0);

    // ---- right cluster, right to left ----
    int32_t r = UI_WIDTH - UI_PAD;
    r = place_right(S.pct, pct, r, 4);
    r = place_right(S.bat, bat_icon, r, 3);
    r = place_right(S.charge, charging ? ICON_BOLT : "", r, 3);
    r = place_right(S.hold, hold ? ICON_LOCK : "", r - (hold ? 4 : 0), 8);
    r = place_right(S.sleep, sleep ? ICON_MOON : "", r - (sleep && !hold ? 4 : 0), 8);
    r = place_right(S.scan, scan ? ICON_SYNC : "", r - (scan && !hold && !sleep ? 4 : 0), 8);
    int32_t limit = r - 6;

    // ---- left cluster; drop the badge, then shorten the format ----
    int32_t x = UI_PAD;
    x = place(S.mode, mode_icon, x, 6);
    x = place(S.state, state_icon, x, *state_icon ? 6 : 0);
    int32_t fw = ui_text_width(UI_FONT_STATUS, fmt);
    int32_t bw = badge[0] ? ui_text_width(UI_FONT_STATUS, badge) : 0;
    if (x + fw > limit) {
        char cut[64];
        ui_text_fit(UI_FONT_STATUS, fmt, limit - x, cut, sizeof cut);
        x = place(S.fmt, cut, x, 8);
        place(S.badge, "", x, 0);
        return;
    }
    x = place(S.fmt, fmt, x, 8);
    if (bw && x + bw <= limit) {
        place(S.badge, badge, x, 0);
    } else if (bw && limit - x > 40) {
        char cut[96];
        ui_text_fit(UI_FONT_STATUS, badge, limit - x, cut, sizeof cut);
        place(S.badge, cut, x, 0);
    } else {
        place(S.badge, "", x, 0);
    }
}

void status_set_visible(bool visible) {
    if (!S.bar) return;
    if (visible)
        lv_obj_set_hidden(S.bar, false);
    else
        lv_obj_set_hidden(S.bar, true);
}
