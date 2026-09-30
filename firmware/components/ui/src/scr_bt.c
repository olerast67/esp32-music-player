// SPDX-License-Identifier: Apache-2.0
// Bluetooth: a status card (device, codec, channel mode, bitpool, bitrate) and the
// device list with search, connect, disconnect and forget. Outside Bluetooth mode
// the screen explains the modes and offers to switch.
#include "ui_priv.h"

#define BT_MAX_DEVICES 16
#define CARD_H 54
#define BT_POLL_MS 1000u

typedef struct {
    ui_title_t title;
    ui_list_t list;
    bool bt_mode;
    bt_status_t bt;
    bt_device_t dev[BT_MAX_DEVICES];
    uint32_t ndev;
    uint32_t sig;
    uint32_t last_poll;
    lv_obj_t *card, *card_icon, *card_line1, *card_line2, *card_rate;
} bt_st_t;

enum { BT_ROW_SCAN = 0, BT_ROW_FIRST_DEVICE = 1 };

static bool in_bt_mode(void) {
    const settings_t *s = ui_settings();
    return s && s->mode == OUTPUT_MODE_BLUETOOTH;
}

static uint32_t poll(bt_st_t *st) {
    const ui_model_t *m = ui_model();
    memset(&st->bt, 0, sizeof st->bt);
    if (m->bt_status) m->bt_status(&st->bt);
    st->ndev = m->bt_devices ? m->bt_devices(st->dev, BT_MAX_DEVICES) : 0;
    if (st->ndev > BT_MAX_DEVICES) st->ndev = BT_MAX_DEVICES;
    uint32_t h = ui_hash(st->bt.device_name) ^ ((uint32_t)st->bt.state * 7919u) ^ st->bt.bitrate_kbps ^
                 ((uint32_t)st->bt.bitpool << 20) ^ st->ndev;
    for (uint32_t i = 0; i < st->ndev; i++)
        h = h * 31u + ui_hash(st->dev[i].addr) + (st->dev[i].connected ? 1u : 0u) + (st->dev[i].paired ? 2u : 0u);
    return h;
}

static void codec_line(const bt_status_t *bt, char *out, size_t n) {
    out[0] = '\0';
    if (bt->codec[0]) core_strlcat(out, bt->codec, n);
    if (bt->mode[0]) {
        if (out[0]) core_strlcat(out, " " UI_MIDDOT " ", n);
        core_strlcat(out, bt->mode, n);
    }
    if (bt->bitpool) {
        char tmp[32];
        snprintf(tmp, sizeof tmp, "%s%s %u", out[0] ? " " UI_MIDDOT " " : "", tr(TR_BT_BITPOOL), (unsigned)bt->bitpool);
        core_strlcat(out, tmp, n);
    }
}

static void card_update(bt_st_t *st) {
    if (!st->card) return;
    const ui_theme_colors_t *t = theme();
    char l1[96], l2[160], rate[32] = "";
    lv_color_t icon_c = t->text_dim;
    switch (st->bt.state) {
    case BT_STATE_CONNECTED:
        core_strlcpy(l1, st->bt.device_name[0] ? st->bt.device_name : tr(TR_BT_CONNECTED), sizeof l1);
        codec_line(&st->bt, l2, sizeof l2);
        if (st->bt.bitrate_kbps)
            snprintf(rate, sizeof rate, "%u %s", (unsigned)st->bt.bitrate_kbps, tr(TR_UNIT_KBPS));
        icon_c = t->good;
        break;
    case BT_STATE_CONNECTING:
        core_strlcpy(l1, st->bt.device_name[0] ? st->bt.device_name : tr(TR_BT_CONNECTING), sizeof l1);
        core_strlcpy(l2, tr(TR_BT_CONNECTING), sizeof l2);
        icon_c = t->accent;
        break;
    case BT_STATE_SCANNING:
        core_strlcpy(l1, tr(TR_BT_DISCONNECTED), sizeof l1);
        core_strlcpy(l2, tr(TR_BT_SCANNING), sizeof l2);
        break;
    default:
        core_strlcpy(l1, tr(TR_BT_DISCONNECTED), sizeof l1);
        if (st->ndev)
            tr_count(TR_DEVICES_FMT, st->ndev, l2, sizeof l2);
        else
            core_strlcpy(l2, tr(TR_BT_NO_DEVICES), sizeof l2);
        break;
    }
    // Line 1: device name, bitrate on the right in the "good" colour. Line 2: codec details.
    int32_t inner = UI_WIDTH - 2 * UI_PAD - 40 - 12;
    int32_t rw = rate[0] ? ui_text_width(UI_FONT_SMALL, rate) : 0;
    char buf[192];
    ui_text_fit(UI_FONT_BODY, l1, inner - (rw ? rw + UI_GAP : 0), buf, sizeof buf);
    ui_set_text(st->card_line1, buf);
    ui_set_text(st->card_rate, rate);
    lv_obj_set_x(st->card_rate, 40 + inner - rw);
    lv_obj_set_width(st->card_rate, rw + 1);
    ui_text_fit(UI_FONT_SMALL, l2, inner, buf, sizeof buf);
    ui_set_text(st->card_line2, buf);
    lv_obj_set_style_text_color(st->card_icon, icon_c, 0);
}

static void bt_fill(void *user, uint32_t index, ui_row_t *row) {
    bt_st_t *st = user;
    if (!st->bt_mode) {
        row->icon = ICON_BLUETOOTH;
        row->flags = UI_ROWF_ACCENT_TEXT;
        core_strlcpy(row->text, tr(TR_BT_SWITCH_MODE), sizeof row->text);
        return;
    }
    if (index == BT_ROW_SCAN) {
        bool scanning = st->bt.state == BT_STATE_SCANNING;
        row->icon = ICON_SEARCH;
        row->flags = UI_ROWF_ACCENT_TEXT;
        core_strlcpy(row->text, tr(scanning ? TR_BT_STOP_SCAN : TR_BT_SCAN), sizeof row->text);
        if (scanning) core_strlcpy(row->value, tr(TR_BT_SCANNING), sizeof row->value);
        return;
    }
    uint32_t di = index - BT_ROW_FIRST_DEVICE;
    if (di >= st->ndev) return;
    const bt_device_t *d = &st->dev[di];
    row->icon = ICON_HEADPHONES;
    core_strlcpy(row->text, d->name[0] ? d->name : d->addr, sizeof row->text);
    if (d->connected) {
        core_strlcpy(row->value, tr(TR_BT_CONNECTED), sizeof row->value);
        row->flags |= UI_ROWF_VALUE_GOOD;
    } else if (st->bt.state == BT_STATE_CONNECTING && strcmp(st->bt.device_name, d->name) == 0) {
        core_strlcpy(row->value, tr(TR_BT_CONNECTING), sizeof row->value);
    } else if (d->paired) {
        core_strlcpy(row->value, tr(TR_BT_PAIRED), sizeof row->value);
    }
}

static void bt_open(ui_screen_t *s, const void *arg) {
    (void)arg;
    bt_st_t *st = s->st;
    ui_list_init(&st->list, bt_fill, st, 4, true);
}

static lv_obj_t *mk_label(lv_obj_t *parent, const lv_font_t *font, lv_color_t c) {
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_remove_style_all(l);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, c, 0);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_CLIP);
    lv_label_set_text_static(l, "");
    return l;
}

static void bt_build(ui_screen_t *s, lv_obj_t *root) {
    bt_st_t *st = s->st;
    const ui_theme_colors_t *t = theme();
    st->bt_mode = in_bt_mode();
    st->sig = poll(st);
    st->last_poll = ui_now();
    ui_title_build(&st->title, root, tr(TR_BLUETOOTH));
    st->card = NULL;
    if (!st->bt_mode) {
        ui_empty_build(root, UI_TITLE_H, UI_CONTENT_H - UI_TITLE_H - UI_ROW_H - 12, ICON_BLUETOOTH, tr(TR_BT_OFF_HINT),
                       NULL);
        st->list.rows = 1;
        st->list.count = 1;
        ui_list_build(&st->list, root, 0, UI_CONTENT_H - UI_ROW_H - 8, UI_WIDTH);
        return;
    }
    st->card = lv_obj_create(root);
    lv_obj_remove_style_all(st->card);
    lv_obj_set_scrollable(st->card, false);
    lv_obj_set_clickable(st->card, false);
    lv_obj_set_pos(st->card, UI_PAD, UI_TITLE_H + 4);
    lv_obj_set_size(st->card, UI_WIDTH - 2 * UI_PAD, CARD_H);
    lv_obj_set_style_radius(st->card, 10, 0);
    lv_obj_set_style_bg_color(st->card, t->surface, 0);
    lv_obj_set_style_bg_opa(st->card, LV_OPA_COVER, 0);
    if (!t->dark || t->id == THEME_CONTRAST) {
        lv_obj_set_style_border_width(st->card, 1, 0);
        lv_obj_set_style_border_color(st->card, t->id == THEME_CONTRAST ? t->text : t->divider, 0);
    }
    st->card_icon = mk_label(st->card, UI_FONT_TITLE, t->text_dim);
    lv_label_set_text_static(st->card_icon, ICON_BLUETOOTH);
    lv_obj_set_pos(st->card_icon, 14, (CARD_H - lv_font_get_line_height(UI_FONT_TITLE)) / 2);
    st->card_line1 = mk_label(st->card, UI_FONT_BODY, t->text);
    lv_obj_set_pos(st->card_line1, 40, 7);
    st->card_line2 = mk_label(st->card, UI_FONT_SMALL, t->text_dim);
    lv_obj_set_pos(st->card_line2, 40, 29);
    st->card_rate = mk_label(st->card, UI_FONT_SMALL, t->good);
    // Baseline of the rate matches the device name.
    lv_obj_set_y(st->card_rate, 7 + lv_font_get_line_height(UI_FONT_BODY) - UI_FONT_BODY->base_line -
                                     (lv_font_get_line_height(UI_FONT_SMALL) - UI_FONT_SMALL->base_line));
    card_update(st);
    st->list.rows = 4;
    st->list.count = BT_ROW_FIRST_DEVICE + st->ndev;
    ui_list_build(&st->list, root, 0, UI_TITLE_H + CARD_H + 10, UI_WIDTH);
}

static void bt_unbuild(ui_screen_t *s) {
    bt_st_t *st = s->st;
    ui_list_unbuild(&st->list);
    st->card = st->card_icon = st->card_line1 = st->card_line2 = st->card_rate = NULL;
}

enum { BTM_CONNECT = 1, BTM_DISCONNECT, BTM_FORGET };

static struct {
    char addr[18];
} s_bt_ctx;

static void bt_menu_cb(void *user, int id, ui_sheet_item_t *item) {
    (void)user;
    (void)item;
    const ui_model_t *m = ui_model();
    if (id == BTM_CONNECT && m->bt_connect) {
        m->bt_connect(s_bt_ctx.addr);
        ui_toast(tr(TR_BT_CONNECTING));
    } else if (id == BTM_DISCONNECT && m->bt_disconnect) {
        m->bt_disconnect();
    } else if (id == BTM_FORGET && m->bt_forget) {
        m->bt_forget(s_bt_ctx.addr);
    }
}

static void device_menu(bt_st_t *st, const bt_device_t *d) {
    core_strlcpy(s_bt_ctx.addr, d->addr, sizeof s_bt_ctx.addr);
    ui_sheet_item_t it[2];
    memset(it, 0, sizeof it);
    uint32_t n = 0;
    it[n].icon = d->connected ? ICON_XMARK : ICON_LINK;
    core_strlcpy(it[n].text, tr(d->connected ? TR_BT_DISCONNECT : TR_BT_CONNECT), sizeof it[n].text);
    it[n++].id = d->connected ? BTM_DISCONNECT : BTM_CONNECT;
    if (d->paired) {
        it[n].icon = ICON_TRASH;
        core_strlcpy(it[n].text, tr(TR_BT_FORGET), sizeof it[n].text);
        it[n++].id = BTM_FORGET;
    }
    ui_sheet_open(d->name[0] ? d->name : d->addr, it, n, 0, bt_menu_cb, st);
}

static bool bt_input(ui_screen_t *s, const ui_input_t *in) {
    bt_st_t *st = s->st;
    const ui_model_t *m = ui_model();
    switch (in->type) {
    case UI_IN_ROTATE:
        ui_list_rotate(&st->list, in->steps);
        return true;
    case UI_IN_SELECT:
    case UI_IN_SELECT_LONG: {
        if (!st->bt_mode) {
            settings_t *set = ui_settings();
            if (set) {
                set->mode = OUTPUT_MODE_BLUETOOTH;
                ui_settings_save();
            }
            if (m->set_mode) m->set_mode(OUTPUT_MODE_BLUETOOTH);
            ui_toast(tr(TR_MODE_SWITCHING));
            return true;
        }
        if (st->list.sel == BT_ROW_SCAN) {
            if (m->bt_scan) m->bt_scan(st->bt.state != BT_STATE_SCANNING);
            st->sig = 0;  // force a refresh on the next poll
            return true;
        }
        uint32_t di = st->list.sel - BT_ROW_FIRST_DEVICE;
        if (di >= st->ndev) return true;
        const bt_device_t *d = &st->dev[di];
        if (in->type == UI_IN_SELECT && !d->connected) {
            core_strlcpy(s_bt_ctx.addr, d->addr, sizeof s_bt_ctx.addr);
            bt_menu_cb(NULL, BTM_CONNECT, NULL);
        } else {
            device_menu(st, d);
        }
        return true;
    }
    default:
        return false;
    }
}

static void refresh(bt_st_t *st, bool force) {
    if (in_bt_mode() != st->bt_mode) {
        ui_rebuild_visible();
        return;
    }
    uint32_t sig = poll(st);
    if (!force && sig == st->sig) return;
    st->sig = sig;
    card_update(st);
    if (st->bt_mode) ui_list_set_count(&st->list, BT_ROW_FIRST_DEVICE + st->ndev);
}

static void bt_event(ui_screen_t *s, const core_event_t *ev) {
    bt_st_t *st = s->st;
    switch (ev->type) {
    case EV_NONE:
    case EV_BT_STATE:
    case EV_BT_DEVICE_FOUND:
    case EV_MODE_CHANGED:
        refresh(st, true);
        break;
    default:
        break;
    }
}

static void bt_tick(ui_screen_t *s, uint32_t now) {
    bt_st_t *st = s->st;
    if (now - st->last_poll < BT_POLL_MS) return;
    st->last_poll = now;
    refresh(st, false);
}

const ui_screen_ops_t scr_bt_ops = {
    .name = "bluetooth",
    .state_size = sizeof(bt_st_t),
    .open = bt_open,
    .build = bt_build,
    .unbuild = bt_unbuild,
    .input = bt_input,
    .event = bt_event,
    .tick = bt_tick,
};
