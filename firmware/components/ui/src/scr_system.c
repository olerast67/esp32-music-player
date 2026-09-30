// SPDX-License-Identifier: Apache-2.0
// Full-screen system states: boot splash, no card, card error, USB card reader,
// low battery and the first-boot eFuse confirmation.
#include "ui_priv.h"

typedef struct {
    ui_sys_kind_t kind;
} sys_st_t;

static lv_obj_t *mk_label(lv_obj_t *parent, const lv_font_t *font, lv_color_t c, int32_t w) {
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_remove_style_all(l);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, c, 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    if (w > 0) {
        lv_obj_set_width(l, w);
        lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    }
    return l;
}

static void sys_open(ui_screen_t *s, const void *arg) {
    sys_st_t *st = s->st;
    st->kind = arg ? *(const ui_sys_kind_t *)arg : UI_SYS_SPLASH;
}

static void sys_build(ui_screen_t *s, lv_obj_t *root) {
    sys_st_t *st = s->st;
    const ui_theme_colors_t *t = theme();
    lv_obj_t *col = lv_obj_create(root);
    lv_obj_remove_style_all(col);
    lv_obj_set_scrollable(col, false);
    lv_obj_set_clickable(col, false);
    lv_obj_set_size(col, UI_WIDTH, UI_HEIGHT);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(col, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(col, 8, 0);
    lv_obj_set_style_pad_hor(col, 24, 0);

    const char *icon = NULL, *title = NULL, *text = NULL, *action = NULL;
    lv_color_t icon_c = t->text_dim;
    char version[48] = "";
    switch (st->kind) {
    case UI_SYS_SPLASH: {
        icon = ICON_HEADPHONES;
        icon_c = t->accent;
        title = tr(TR_APP_NAME);
        system_info_t info;
        memset(&info, 0, sizeof info);
        if (ui_model()->system_info) ui_model()->system_info(&info);
        core_strlcpy(version, info.firmware_version, sizeof version);
        text = version;
        break;
    }
    case UI_SYS_NO_CARD:
        icon = ICON_SD_CARD;
        title = tr(TR_NO_CARD);
        text = tr(TR_NO_CARD_HINT);
        break;
    case UI_SYS_CARD_ERROR:
        icon = ICON_WARNING;
        icon_c = t->warn;
        title = tr(TR_CARD_ERROR);
        text = tr(TR_CARD_ERROR_HINT);
        action = tr(TR_FORMAT_CARD);
        break;
    case UI_SYS_USB:
        icon = ICON_USB;
        icon_c = t->accent;
        title = tr(TR_USB_MODE);
        text = tr(TR_USB_HINT);
        break;
    case UI_SYS_LOW_BATTERY:
        icon = ICON_BAT_EMPTY;
        icon_c = t->warn;
        title = tr(TR_BATTERY_LOW);
        text = tr(TR_BATTERY_LOW_HINT);
        break;
    case UI_SYS_EFUSE:
        icon = ICON_MICROCHIP;
        icon_c = t->accent;
        title = tr(TR_EFUSE_TITLE);
        text = tr(TR_EFUSE_CONFIRM);
        action = tr(TR_CONTINUE);
        break;
    }
    if (icon) {
        lv_obj_t *li = mk_label(col, UI_FONT_ICON_BIG, icon_c, 0);
        lv_label_set_text(li, icon);
        lv_obj_set_style_pad_bottom(li, 6, 0);
    }
    if (title) {
        lv_obj_t *lt = mk_label(col, UI_FONT_TITLE, t->text, UI_WIDTH - 48);
        lv_label_set_text(lt, title);
    }
    if (text && *text) {
        lv_obj_t *lx = mk_label(col, UI_FONT_SMALL, t->text_dim, UI_WIDTH - 48);
        lv_label_set_text(lx, text);
    }
    if (action) {
        lv_obj_t *btn = lv_obj_create(col);
        lv_obj_remove_style_all(btn);
        lv_obj_set_scrollable(btn, false);
        lv_obj_set_clickable(btn, false);
        lv_obj_set_style_bg_color(btn, t->accent, 0);
        lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(btn, 8, 0);
        lv_obj_set_style_pad_hor(btn, 16, 0);
        lv_obj_set_style_pad_ver(btn, 7, 0);
        lv_obj_set_size(btn, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_style_max_width(btn, UI_WIDTH - 48, 0);
        lv_obj_set_style_margin_top(btn, 8, 0);
        lv_obj_t *la = mk_label(btn, UI_FONT_BODY, t->on_accent, 0);
        char buf[96];
        ui_text_fit(UI_FONT_BODY, action, UI_WIDTH - 48 - 32, buf, sizeof buf);
        lv_label_set_text(la, buf);
    }
}

static void efuse_done(void) {
    settings_t *s = ui_settings();
    if (s) {
        s->first_boot_done = true;
        ui_settings_save();
    }
    ui_system_hide(UI_SYS_EFUSE);
}

static bool sys_input(ui_screen_t *s, const ui_input_t *in) {
    sys_st_t *st = s->st;
    switch (st->kind) {
    case UI_SYS_SPLASH:
        ui_system_hide(UI_SYS_SPLASH);
        return true;
    case UI_SYS_CARD_ERROR:
        if (in->type == UI_IN_SELECT) ui_card_format_flow();
        return in->type != UI_IN_PLAY_LONG;  // power menu stays reachable
    case UI_SYS_EFUSE:
        if (in->type == UI_IN_SELECT) efuse_done();
        return in->type != UI_IN_PLAY_LONG;
    case UI_SYS_NO_CARD:
    case UI_SYS_USB:
    case UI_SYS_LOW_BATTERY:
    default:
        // Only the power menu and volume keys work here.
        return !(in->type == UI_IN_PLAY_LONG || in->type == UI_IN_VOL_UP || in->type == UI_IN_VOL_DOWN);
    }
}

const ui_screen_ops_t scr_system_ops = {
    .name = "system",
    .state_size = sizeof(sys_st_t),
    .flags = UI_SCR_FULL | UI_SCR_SYSTEM,
    .open = sys_open,
    .build = sys_build,
    .input = sys_input,
};

static bool match_kind(const ui_screen_t *s, const void *user) {
    return s->ops == &scr_system_ops && ((const sys_st_t *)s->st)->kind == *(const ui_sys_kind_t *)user;
}

void ui_system_show(ui_sys_kind_t kind) {
    if (ui_any(match_kind, &kind)) return;
    ui_push(&scr_system_ops, &kind);
}

void ui_system_hide(ui_sys_kind_t kind) { ui_remove_if(match_kind, &kind); }

bool ui_system_visible(ui_sys_kind_t kind) { return ui_any(match_kind, &kind); }
