// SPDX-License-Identifier: Apache-2.0
// Theme tokens (docs/ARCHITECTURE.md, "Интерфейс" / "Цвета").
#include "theme.h"

static ui_theme_colors_t s_theme;
static bool s_theme_ready;

static lv_color_t hex(uint32_t rgb) { return lv_color_hex(rgb); }

void theme_set(ui_theme_t id) {
    ui_theme_colors_t t;
    switch (id) {
    case THEME_LIGHT:
        // The theme for daylight: every text colour keeps 4.5:1 or more against bg and
        // surface, and white text on the accent too (12-16 px text on a 2" screen).
        t.bg = hex(0xF4F4F2);
        t.surface = hex(0xFFFFFF);
        t.text = hex(0x15171A);
        t.text_dim = hex(0x5F6670);
        t.accent = hex(0xC63F15);
        t.on_accent = hex(0xFFFFFF);
        t.good = hex(0x187E48);
        t.warn = hex(0x946500);
        t.divider = lv_color_mix(t.text, t.bg, 36);
        t.track = lv_color_mix(t.text, t.bg, 44);
        t.icon_off = lv_color_mix(t.text_dim, t.bg, 120);
        t.scrim = hex(0x000000);
        t.scrim_opa = LV_OPA_40;
        t.dark = false;
        break;
    case THEME_CONTRAST:
        t.bg = hex(0x000000);
        t.surface = hex(0x000000);
        t.text = hex(0xFFFFFF);
        t.text_dim = hex(0xFFFFFF);
        t.accent = hex(0xFFD400);
        t.on_accent = hex(0x000000);
        t.good = hex(0x00FF66);
        t.warn = hex(0xFFD400);
        t.divider = hex(0x9A9A9A);
        t.track = hex(0x5C5C5C);
        t.icon_off = hex(0x7A7A7A);
        t.scrim = hex(0x000000);
        t.scrim_opa = LV_OPA_70;
        t.dark = true;
        break;
    case THEME_DARK:
    default:
        id = THEME_DARK;
        t.bg = hex(0x0E0F12);
        t.surface = hex(0x17191E);
        t.text = hex(0xF2F3F5);
        t.text_dim = hex(0x9AA0AA);
        t.accent = hex(0xFF7A45);
        t.on_accent = hex(0x111214);
        t.good = hex(0x3DD68C);
        t.warn = hex(0xFFC247);
        t.divider = lv_color_mix(t.text, t.bg, 30);
        t.track = lv_color_mix(t.text, t.bg, 52);
        t.icon_off = lv_color_mix(t.text_dim, t.bg, 110);
        t.scrim = hex(0x000000);
        t.scrim_opa = LV_OPA_60;
        t.dark = true;
        break;
    }
    t.id = id;
    s_theme = t;
    s_theme_ready = true;
}

const ui_theme_colors_t *theme(void) {
    if (!s_theme_ready) theme_set(THEME_DARK);  // first use before ui_init()
    return &s_theme;
}

lv_color_t theme_cover_color(uint32_t hash) {
    // Muted, distinct hues that keep white or dark text readable.
    static const uint32_t dark[] = {0x3B4A6B, 0x5B3F63, 0x2F5D57, 0x6B4A2F, 0x4E5A2E, 0x633A3F, 0x2E4F6B, 0x55505E};
    static const uint32_t light[] = {0xC9D3EA, 0xE1CDE6, 0xC4E0DA, 0xEBD7C2, 0xD8E0C2, 0xEDCBCF, 0xC6DAEA, 0xDAD5E0};
    uint32_t i = hash % 8u;
    if (s_theme.id == THEME_CONTRAST) return hex(0x1A1A1A);
    return hex(s_theme.dark ? dark[i] : light[i]);
}
