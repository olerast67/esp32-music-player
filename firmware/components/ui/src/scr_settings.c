// SPDX-License-Identifier: Apache-2.0
// Settings pages: output mode, sound, display, controls, sleep timer, card, system
// and "about". Every change edits the live settings_t and calls settings_changed();
// the platform applies it (DSP, backlight, input) and saves the file.
#include "ui_priv.h"

#define LICENSES_PATH "LICENSES.txt"  // resolved by model->read_text_file (embedded in the firmware)

static settings_t *S(void) { return ui_settings(); }

static void save(void) { ui_settings_save(); }

// ---------------------------------------------------------------------------
// Output mode
// ---------------------------------------------------------------------------
static const char *mode_label(uint32_t i, char *buf, size_t n) {
    (void)buf;
    (void)n;
    return tr((tr_id_t)(TR_MODE_WIRED + (i < 3 ? i : 0)));
}
static uint32_t mode_get(void) { return S() ? (uint32_t)S()->mode : 0; }
static void mode_set(uint32_t i) {
    settings_t *s = S();
    if (!s || i > OUTPUT_MODE_WIFI || (uint32_t)s->mode == i) return;
    s->mode = (output_mode_t)i;
    save();
    if (ui_model()->set_mode) ui_model()->set_mode((output_mode_t)i);
    ui_toast(tr(TR_MODE_SWITCHING));
}
static const ui_choice_def_t choice_mode = {TR_OUTPUT_MODE, 3, mode_label, mode_get, mode_set, NULL};

// ---------------------------------------------------------------------------
// Sleep timer
// ---------------------------------------------------------------------------
static const uint16_t sleep_opts[] = {0, 15, 30, 45, 60, 90, 120};

static const char *sleep_label(uint32_t i, char *buf, size_t n) {
    if (i == 0 || i >= CORE_ARRAY_SIZE(sleep_opts)) return tr(TR_OFF);
    tr_duration_words((uint32_t)sleep_opts[i] * 60u, buf, n);
    return buf;
}
static uint32_t sleep_get(void) {
    if (ui_status()->sleep_left_s == 0 || !S()) return 0;
    for (uint32_t i = 1; i < CORE_ARRAY_SIZE(sleep_opts); i++)
        if (sleep_opts[i] == S()->sleep_timer_default_min) return i;
    return 0;
}
static void sleep_set(uint32_t i) {
    if (i >= CORE_ARRAY_SIZE(sleep_opts)) return;
    player_t *p = ui_player();
    if (p) player_cmd_set_sleep_timer(p, sleep_opts[i]);
    if (i > 0 && S()) {
        S()->sleep_timer_default_min = sleep_opts[i];
        save();
        char d[32];
        tr_duration_words((uint32_t)sleep_opts[i] * 60u, d, sizeof d);
        ui_toastf(tr(TR_SLEEP_SET_FMT), d);
    } else {
        ui_toastf(tr(TR_SLEEP_SET_FMT), tr(TR_OFF));
    }
    ui_status_refresh();
}
static void sleep_value(char *out, size_t n) {
    uint32_t left = ui_status()->sleep_left_s;
    if (left)
        tr_duration_words(left, out, n);
    else
        core_strlcpy(out, tr(TR_OFF), n);
}
const ui_choice_def_t ui_choice_sleep = {TR_SLEEP_TIMER, CORE_ARRAY_SIZE(sleep_opts), sleep_label, sleep_get,
                                         sleep_set, NULL};

// ---------------------------------------------------------------------------
// Sound
// ---------------------------------------------------------------------------
static void v_eq(char *out, size_t n) {
    const settings_t *s = S();
    if (!s || !s->dsp.eq_enabled)
        core_strlcpy(out, tr(TR_OFF), n);
    else
        core_strlcpy(out, s->dsp.eq.name[0] ? s->dsp.eq.name : tr(TR_ON), n);
}

static const char *rg_label(uint32_t i, char *buf, size_t n) {
    (void)buf;
    (void)n;
    static const tr_id_t ids[] = {TR_OFF, TR_RG_TRACK, TR_RG_ALBUM, TR_RG_AUTO};
    return tr(ids[i < 4 ? i : 0]);
}
static uint32_t rg_get(void) { return S() ? (uint32_t)S()->dsp.rg_mode : 0; }
static void rg_set(uint32_t i) {
    if (!S() || i > RG_AUTO) return;
    S()->dsp.rg_mode = (rg_mode_t)i;
    save();
}
static const ui_choice_def_t choice_rg = {TR_REPLAYGAIN, 4, rg_label, rg_get, rg_set, NULL};
static bool rg_on(void) { return S() && S()->dsp.rg_mode != RG_OFF; }

static float rg_pre_get(void) { return S() ? S()->dsp.rg_preamp_db : 0.0f; }
static void rg_pre_set(float v) {
    if (!S()) return;
    S()->dsp.rg_preamp_db = v;
    save();
}
static const ui_menu_number_t num_rg_pre = {TR_RG_PREAMP, -12.0f, 12.0f, 0.5f, rg_pre_get, rg_pre_set,
                                            ui_fmt_db_gain};

static bool cf_get(void) { return S() && S()->dsp.crossfeed_enabled; }
static void cf_set(bool on) {
    if (!S()) return;
    S()->dsp.crossfeed_enabled = on;
    save();
}
static float cf_level_get(void) { return S() ? S()->dsp.crossfeed_level_db : 4.5f; }
static void cf_level_set(float v) {
    if (!S()) return;
    S()->dsp.crossfeed_level_db = v;
    save();
}
static const ui_menu_number_t num_cf_level = {TR_CROSSFEED_LEVEL, 1.0f, 15.0f, 0.5f, cf_level_get, cf_level_set,
                                              ui_fmt_db};

static bool gapless_get(void) { return S() && S()->gapless; }
static void gapless_set(bool on) {
    if (!S()) return;
    S()->gapless = on;
    save();
    player_t *p = ui_player();
    if (p) player_cmd_set_gapless(p, on);
}

static float vlimit_get(void) { return S() ? S()->volume_max_db : -6.0f; }
static void vlimit_set(float v) {
    if (!S()) return;
    S()->volume_max_db = v;
    save();
    player_t *p = ui_player();
    if (p) player_cmd_set_volume_limit(p, v);
}
static const ui_menu_number_t num_vlimit = {TR_VOLUME_LIMIT, -40.0f, 0.0f, 1.0f, vlimit_get, vlimit_set, ui_fmt_db};

static float vstart_get(void) { return S() ? S()->volume_start_max_db : -20.0f; }
static void vstart_set(float v) {
    if (!S()) return;
    S()->volume_start_max_db = v;
    save();
}
static const ui_menu_number_t num_vstart = {TR_START_VOLUME, -60.0f, 0.0f, 1.0f, vstart_get, vstart_set, ui_fmt_db};

static bool xq_get(void) { return S() && S()->bt_sbc_xq; }
static void xq_set(bool on) {
    if (!S()) return;
    S()->bt_sbc_xq = on;
    save();
}

static const ui_menu_item_t sound_items[] = {
    {.icon = ICON_SLIDERS, .text = TR_EQUALIZER, .kind = MI_SCREEN, .target = &scr_eq_ops, .value = v_eq},
    {.icon = ICON_TACHOMETER, .text = TR_REPLAYGAIN, .kind = MI_CHOICE, .target = &choice_rg},
    {.icon = ICON_PLUS, .text = TR_RG_PREAMP, .kind = MI_NUMBER, .target = &num_rg_pre, .visible = rg_on},
    {.icon = ICON_HEADPHONES, .text = TR_CROSSFEED, .kind = MI_TOGGLE, .get = cf_get, .set = cf_set},
    {.icon = ICON_EXCHANGE, .text = TR_CROSSFEED_LEVEL, .kind = MI_NUMBER, .target = &num_cf_level,
     .visible = cf_get},
    {.icon = ICON_LINK, .text = TR_GAPLESS, .kind = MI_TOGGLE, .get = gapless_get, .set = gapless_set},
    {.icon = ICON_VOL_UP, .text = TR_VOLUME_LIMIT, .kind = MI_NUMBER, .target = &num_vlimit},
    {.icon = ICON_POWER, .text = TR_START_VOLUME, .kind = MI_NUMBER, .target = &num_vstart},
    {.icon = ICON_BLUETOOTH, .text = TR_BT_SBC_XQ, .kind = MI_TOGGLE, .get = xq_get, .set = xq_set},
};
const ui_menu_page_t ui_page_sound = {TR_SOUND, sound_items, CORE_ARRAY_SIZE(sound_items), true, false};

// ---------------------------------------------------------------------------
// Display
// ---------------------------------------------------------------------------
static float bright_get(void) { return S() ? (float)S()->brightness : 50.0f; }
static void bright_set(float v) {
    if (!S()) return;
    uint8_t b = (uint8_t)CORE_CLAMP((int)(v + 0.5f), 1, 100);
    S()->brightness = b;
    if (ui_model()->set_backlight) ui_model()->set_backlight(b);
    save();
}
static void fmt_percent_f(float v, char *out, size_t n) { ui_fmt_percent((unsigned)(v + 0.5f), out, n); }
const ui_menu_number_t ui_num_brightness = {TR_BRIGHTNESS, 5.0f, 100.0f, 5.0f, bright_get, bright_set,
                                            fmt_percent_f};

static bool autob_get(void) { return S() && S()->auto_brightness; }
static void autob_set(bool on) {
    if (!S()) return;
    S()->auto_brightness = on;
    save();
}

static const uint16_t timeout_opts[] = {10, 15, 30, 60, 120, 300, 0};

// Index of the option closest to v (settings edited by hand or by the web page may
// hold values that are not in the list).
static uint32_t nearest(const uint16_t *opts, uint32_t n, uint16_t v) {
    uint32_t best = 0;
    uint32_t best_d = UINT32_MAX;
    for (uint32_t i = 0; i < n; i++) {
        if (opts[i] == v) return i;
        if (opts[i] == 0 || v == 0) continue;  // "never"/"off" only matches exactly
        uint32_t d = opts[i] > v ? opts[i] - v : v - opts[i];
        if (d < best_d) {
            best_d = d;
            best = i;
        }
    }
    return best_d == UINT32_MAX ? 0 : best;
}
static const char *timeout_label(uint32_t i, char *buf, size_t n) {
    if (i >= CORE_ARRAY_SIZE(timeout_opts) || timeout_opts[i] == 0) return tr(TR_NEVER);
    tr_duration_words(timeout_opts[i], buf, n);
    return buf;
}
static uint32_t timeout_get(void) {
    uint16_t v = S() ? S()->screen_timeout_s : 30;
    return nearest(timeout_opts, CORE_ARRAY_SIZE(timeout_opts), v);
}
static void timeout_set(uint32_t i) {
    if (!S() || i >= CORE_ARRAY_SIZE(timeout_opts)) return;
    S()->screen_timeout_s = timeout_opts[i];
    save();
}
static const ui_choice_def_t choice_timeout = {TR_SCREEN_TIMEOUT, CORE_ARRAY_SIZE(timeout_opts), timeout_label,
                                               timeout_get, timeout_set, NULL};

static const char *theme_label(uint32_t i, char *buf, size_t n) {
    (void)buf;
    (void)n;
    static const tr_id_t ids[] = {TR_THEME_DARK, TR_THEME_LIGHT, TR_THEME_CONTRAST};
    return tr(ids[i < 3 ? i : 0]);
}
static uint32_t theme_get(void) { return S() ? (uint32_t)S()->theme : 0; }
static void theme_set_cb(uint32_t i) {
    if (!S() || i > THEME_CONTRAST) return;
    S()->theme = (ui_theme_t)i;
    save();
    ui_apply_settings();
}
static const ui_choice_def_t choice_theme = {TR_THEME, 3, theme_label, theme_get, theme_set_cb, NULL};

static const char *lang_label(uint32_t i, char *buf, size_t n) {
    (void)buf;
    (void)n;
    return i == LANG_EN ? "English" : "Русский";
}
static uint32_t lang_get(void) { return S() ? (uint32_t)S()->lang : 0; }
static void lang_set(uint32_t i) {
    if (!S() || i > LANG_EN) return;
    S()->lang = (ui_lang_t)i;
    save();
    ui_apply_settings();
}
static const ui_choice_def_t choice_lang = {TR_LANGUAGE, 2, lang_label, lang_get, lang_set, NULL};

static const ui_menu_item_t display_items[] = {
    {.icon = ICON_SUN, .text = TR_BRIGHTNESS, .kind = MI_NUMBER, .target = &ui_num_brightness},
    {.icon = ICON_ADJUST, .text = TR_AUTO_BRIGHTNESS, .kind = MI_TOGGLE, .get = autob_get, .set = autob_set},
    {.icon = ICON_CLOCK, .text = TR_SCREEN_TIMEOUT, .kind = MI_CHOICE, .target = &choice_timeout},
    {.icon = ICON_IMAGE, .text = TR_THEME, .kind = MI_CHOICE, .target = &choice_theme},
    {.icon = ICON_LANGUAGE, .text = TR_LANGUAGE, .kind = MI_CHOICE, .target = &choice_lang},
};
const ui_menu_page_t ui_page_display = {TR_DISPLAY, display_items, CORE_ARRAY_SIZE(display_items), true, false};

// ---------------------------------------------------------------------------
// Controls
// ---------------------------------------------------------------------------
static const char *wdir_label(uint32_t i, char *buf, size_t n) {
    (void)buf;
    (void)n;
    return tr(i ? TR_WHEEL_REVERSED : TR_WHEEL_NORMAL);
}
static uint32_t wdir_get(void) { return S() && S()->wheel_reverse ? 1u : 0u; }
static void wdir_set(uint32_t i) {
    if (!S()) return;
    S()->wheel_reverse = i != 0;
    save();
}
static const ui_choice_def_t choice_wdir = {TR_WHEEL_DIRECTION, 2, wdir_label, wdir_get, wdir_set, NULL};

static const char *wrole_label(uint32_t i, char *buf, size_t n) {
    (void)buf;
    (void)n;
    return tr(i ? TR_WHEEL_SEEK : TR_WHEEL_VOLUME);
}
static uint32_t wrole_get(void) { return S() ? (uint32_t)S()->wheel_role : 0; }
static void wrole_set(uint32_t i) {
    if (!S()) return;
    S()->wheel_role = i ? WHEEL_ROLE_SEEK : WHEEL_ROLE_VOLUME;
    save();
}
static const ui_choice_def_t choice_wrole = {TR_WHEEL_ROLE, 2, wrole_label, wrole_get, wrole_set, NULL};

static bool holdvol_get(void) { return S() && S()->hold_allows_volume; }
static void holdvol_set(bool on) {
    if (!S()) return;
    S()->hold_allows_volume = on;
    save();
}
static bool headset_get(void) { return S() && S()->headset_buttons; }
static void headset_set(bool on) {
    if (!S()) return;
    S()->headset_buttons = on;
    save();
}

static const ui_menu_item_t controls_items[] = {
    {.icon = ICON_SYNC, .text = TR_WHEEL_DIRECTION, .kind = MI_CHOICE, .target = &choice_wdir},
    {.icon = ICON_DOT_CIRCLE, .text = TR_WHEEL_ROLE, .kind = MI_CHOICE, .target = &choice_wrole},
    {.icon = ICON_LOCK, .text = TR_HOLD_ALLOWS_VOLUME, .kind = MI_TOGGLE, .get = holdvol_get, .set = holdvol_set},
    {.icon = ICON_MICROPHONE, .text = TR_HEADSET_BUTTONS, .kind = MI_TOGGLE, .get = headset_get,
     .set = headset_set},
};
const ui_menu_page_t ui_page_controls = {TR_CONTROLS, controls_items, CORE_ARRAY_SIZE(controls_items), true, false};

// ---------------------------------------------------------------------------
// System
// ---------------------------------------------------------------------------
static const uint16_t autooff_opts[] = {0, 5, 10, 15, 20, 30, 60};
static const char *autooff_label(uint32_t i, char *buf, size_t n) {
    if (i == 0 || i >= CORE_ARRAY_SIZE(autooff_opts)) return tr(TR_NEVER);
    tr_duration_words((uint32_t)autooff_opts[i] * 60u, buf, n);
    return buf;
}
static uint32_t autooff_get(void) {
    uint16_t v = S() ? S()->auto_off_min : 0;
    return nearest(autooff_opts, CORE_ARRAY_SIZE(autooff_opts), v);
}
static void autooff_set(uint32_t i) {
    if (!S() || i >= CORE_ARRAY_SIZE(autooff_opts)) return;
    S()->auto_off_min = autooff_opts[i];
    save();
}
static const ui_choice_def_t choice_autooff = {TR_AUTO_OFF, CORE_ARRAY_SIZE(autooff_opts), autooff_label,
                                               autooff_get, autooff_set, NULL};

static bool resume_get(void) { return S() && S()->resume_on_start; }
static void resume_set(bool on) {
    if (!S()) return;
    S()->resume_on_start = on;
    save();
}
static bool scrobble_get(void) { return S() && S()->scrobble_log; }
static void scrobble_set(bool on) {
    if (!S()) return;
    S()->scrobble_log = on;
    save();
}
static bool articles_get(void) { return S() && S()->library_ignore_articles; }
static void articles_set(bool on) {
    if (!S()) return;
    S()->library_ignore_articles = on;
    save();
    // Sorting changes: the index has to be rebuilt.
    if (ui_model()->library_rescan) {
        ui_model()->library_rescan(true);
        ui_toast(tr(TR_SCAN_STARTED));
    }
}
static bool reconnect_get(void) { return S() && S()->bt_auto_reconnect; }
static void reconnect_set(bool on) {
    if (!S()) return;
    S()->bt_auto_reconnect = on;
    save();
}

static void reboot_cb(void *user, bool ok) {
    (void)user;
    if (!ok) return;
    player_t *p = ui_player();
    if (p) player_save_state(p);
    if (ui_model()->reboot) ui_model()->reboot();
}
static void do_reboot(void) { ui_dialog_open(tr(TR_REBOOT), NULL, tr(TR_REBOOT), false, reboot_cb, NULL); }

static const ui_menu_item_t system_items[] = {
    {.icon = ICON_POWER, .text = TR_AUTO_OFF, .kind = MI_CHOICE, .target = &choice_autooff},
    {.icon = ICON_PLAY, .text = TR_RESUME_ON_START, .kind = MI_TOGGLE, .get = resume_get, .set = resume_set},
    {.icon = ICON_HISTORY, .text = TR_SCROBBLE_LOG, .kind = MI_TOGGLE, .get = scrobble_get, .set = scrobble_set},
    {.icon = ICON_SORT_ALPHA, .text = TR_IGNORE_ARTICLES, .kind = MI_TOGGLE, .get = articles_get,
     .set = articles_set},
    {.icon = ICON_BLUETOOTH, .text = TR_BT_AUTO_RECONNECT, .kind = MI_TOGGLE, .get = reconnect_get,
     .set = reconnect_set},
    {.icon = ICON_SYNC, .text = TR_REBOOT, .kind = MI_ACTION, .action = do_reboot},
};
const ui_menu_page_t ui_page_system = {TR_SYSTEM, system_items, CORE_ARRAY_SIZE(system_items), true, false};

// ---------------------------------------------------------------------------
// Memory card
// ---------------------------------------------------------------------------
static void storage(storage_status_t *st) {
    memset(st, 0, sizeof *st);
    if (ui_model()->storage) ui_model()->storage(st);
}
static void v_card_space(char *out, size_t n) {
    storage_status_t st;
    storage(&st);
    if (!st.mounted) {
        core_strlcpy(out, tr(TR_NO_CARD), n);
        return;
    }
    char f[24], t[24];
    ui_fmt_bytes(st.free_bytes, f, sizeof f);
    ui_fmt_bytes(st.total_bytes, t, sizeof t);
    snprintf(out, n, tr(TR_STORAGE_FREE_FMT), f, t);
}
static void v_card_fs(char *out, size_t n) {
    storage_status_t st;
    storage(&st);
    core_strlcpy(out, st.mounted && st.fs_type[0] ? st.fs_type : "—", n);
}
static void v_card_lib(char *out, size_t n) {
    if (ui_scanning()) {
        uint32_t seen, total;
        ui_scan_progress(&seen, &total);
        char a[16], b[16];
        tr_number(seen, a, sizeof a);
        if (total) {
            tr_number(total, b, sizeof b);
            snprintf(out, n, tr(TR_SCAN_PROGRESS_FMT), a, b);
        } else {
            snprintf(out, n, "%s" UI_ELLIPSIS " %s", tr(TR_SCANNING), a);
        }
        return;
    }
    library_t *lib = ui_library();
    tr_count(TR_TRACKS_FMT, lib ? library_track_count(lib) : 0, out, n);
}

static void do_rescan(void) {
    if (ui_model()->library_rescan) ui_model()->library_rescan(false);
    ui_toast(tr(TR_SCAN_STARTED));
}
static void rebuild_cb(void *user, bool ok) {
    (void)user;
    if (ok) {
        if (ui_model()->library_rescan) ui_model()->library_rescan(true);
        ui_toast(tr(TR_SCAN_STARTED));
    }
}
static void do_rebuild(void) {
    ui_dialog_open(tr(TR_REBUILD_LIBRARY), tr(TR_REBUILD_CONFIRM), tr(TR_REBUILD_LIBRARY), false, rebuild_cb, NULL);
}
static void format_final_cb(void *user, bool ok) {
    (void)user;
    if (!ok || !ui_model()->format_card) return;
    ui_toast(tr(TR_FORMATTING));
    lv_refr_now(NULL);  // show the message before the blocking call
    player_t *p = ui_player();
    if (p) player_cmd_stop(p);
    int err = ui_model()->format_card();
    ui_toast(tr(err == 0 ? TR_FORMAT_DONE : TR_FORMAT_FAILED));
    ui_refresh_visible();
}
static void format_first_cb(void *user, bool ok) {
    (void)user;
    if (ok) ui_dialog_open(tr(TR_FORMAT_CARD), tr(TR_FORMAT_CONFIRM2), tr(TR_FORMAT_CARD), true, format_final_cb, NULL);
}
void ui_card_format_flow(void) {
    ui_dialog_open(tr(TR_FORMAT_CARD), tr(TR_FORMAT_CONFIRM), tr(TR_FORMAT_CARD), true, format_first_cb, NULL);
}

static const ui_menu_item_t card_items[] = {
    {.icon = ICON_SD_CARD, .text = TR_FREE_SPACE, .kind = MI_INFO, .value = v_card_space, .row_flags = UI_ROWF_DIM},
    {.icon = ICON_FILE, .text = TR_FILESYSTEM, .kind = MI_INFO, .value = v_card_fs, .row_flags = UI_ROWF_DIM},
    {.icon = ICON_MUSIC, .text = TR_LIBRARY, .kind = MI_INFO, .value = v_card_lib, .row_flags = UI_ROWF_DIM},
    {.icon = ICON_SYNC, .text = TR_RESCAN_LIBRARY, .kind = MI_ACTION, .action = do_rescan},
    {.icon = ICON_LAYERS, .text = TR_REBUILD_LIBRARY, .kind = MI_ACTION, .action = do_rebuild},
    {.icon = ICON_WARNING, .text = TR_FORMAT_CARD, .kind = MI_ACTION, .action = ui_card_format_flow},
};
const ui_menu_page_t ui_page_card = {TR_CARD, card_items, CORE_ARRAY_SIZE(card_items), true, true};

// ---------------------------------------------------------------------------
// About
// ---------------------------------------------------------------------------
static system_info_t s_info;
static uint32_t s_info_at;

static const system_info_t *info(void) {
    // Refresh at most once per second (the About page reads it for every row).
    if (s_info_at == 0 || ui_now() - s_info_at >= 1000u) {
        memset(&s_info, 0, sizeof s_info);
        if (ui_model()->system_info) ui_model()->system_info(&s_info);
        s_info_at = ui_now() ? ui_now() : 1;
    }
    return &s_info;
}
static void v_version(char *out, size_t n) { core_strlcpy(out, info()->firmware_version, n); }
static void v_board(char *out, size_t n) { core_strlcpy(out, info()->board_name, n); }
static void v_dac(char *out, size_t n) { core_strlcpy(out, info()->dac_name, n); }
static void v_idf(char *out, size_t n) { core_strlcpy(out, info()->idf_version, n); }
static void v_ram(char *out, size_t n) { ui_fmt_bytes(info()->free_internal, out, n); }
static void v_psram(char *out, size_t n) { ui_fmt_bytes(info()->free_psram, out, n); }
static void v_uptime(char *out, size_t n) { tr_duration_words(info()->uptime_s, out, n); }
static void v_battery(char *out, size_t n) {
    const battery_status_t *b = ui_battery();
    if (!b->present) {
        core_strlcpy(out, "—", n);
        return;
    }
    char p[16], v[16];
    ui_fmt_percent(b->percent, p, sizeof p);
    ui_fmt_float1(b->volts, v, sizeof v);  // tenths of a volt are enough on screen
    if (b->charging)
        snprintf(out, n, "%s " UI_MIDDOT " %s", p, tr(TR_CHARGING));
    else
        snprintf(out, n, "%s " UI_MIDDOT " %s" UI_NBSP "%s", p, v, tr(TR_UNIT_VOLTS));
}
static void open_licenses(void) {
    ui_text_arg_t a;
    memset(&a, 0, sizeof a);
    core_strlcpy(a.title, tr(TR_LICENSES), sizeof a.title);
    core_strlcpy(a.path, LICENSES_PATH, sizeof a.path);
    a.fallback = tr(TR_LICENSES_MISSING);
    ui_push(&scr_text_ops, &a);
}

#define INFO_ROW(ic, t, fn) {.icon = ic, .text = t, .kind = MI_INFO, .value = fn, .row_flags = UI_ROWF_DIM}
static const ui_menu_item_t about_items[] = {
    INFO_ROW(ICON_TAG, TR_VERSION, v_version),
    INFO_ROW(ICON_MICROCHIP, TR_BOARD, v_board),
    INFO_ROW(ICON_HEADPHONES, TR_DAC, v_dac),
    INFO_ROW(ICON_LAYERS, TR_IDF, v_idf),
    INFO_ROW(ICON_MEMORY, TR_FREE_RAM, v_ram),
    INFO_ROW(ICON_MEMORY, TR_FREE_PSRAM, v_psram),
    INFO_ROW(ICON_CLOCK, TR_UPTIME, v_uptime),
    INFO_ROW(ICON_BAT_3, TR_BATTERY, v_battery),
    {.icon = ICON_FILE, .text = TR_LICENSES, .kind = MI_OPEN, .action = open_licenses},
};
const ui_menu_page_t ui_page_about = {TR_ABOUT_PLAYER, about_items, CORE_ARRAY_SIZE(about_items), true, true};

// ---------------------------------------------------------------------------
// Settings root
// ---------------------------------------------------------------------------
static void open_card(void) { ui_push(&scr_menu_ops, &ui_page_card); }

static const ui_menu_item_t settings_items[] = {
    {.icon = ICON_HEADPHONES, .text = TR_OUTPUT_MODE, .kind = MI_CHOICE, .target = &choice_mode},
    {.icon = ICON_SLIDERS, .text = TR_SOUND, .kind = MI_SUBMENU, .target = &ui_page_sound},
    {.icon = ICON_SUN, .text = TR_DISPLAY, .kind = MI_SUBMENU, .target = &ui_page_display},
    {.icon = ICON_DOT_CIRCLE, .text = TR_CONTROLS, .kind = MI_SUBMENU, .target = &ui_page_controls},
    {.icon = ICON_MOON, .text = TR_SLEEP_TIMER, .kind = MI_CHOICE, .target = &ui_choice_sleep, .value = sleep_value},
    {.icon = ICON_SD_CARD, .text = TR_CARD, .kind = MI_OPEN, .action = open_card},
    {.icon = ICON_WIFI, .text = TR_WIFI_WEB, .kind = MI_SCREEN, .target = &scr_wifi_ops},
    {.icon = ICON_STREAM, .text = TR_ABOUT_PATH, .kind = MI_SCREEN, .target = &scr_signal_ops},
    {.icon = ICON_COG, .text = TR_SYSTEM, .kind = MI_SUBMENU, .target = &ui_page_system},
    {.icon = ICON_INFO, .text = TR_ABOUT_PLAYER, .kind = MI_SUBMENU, .target = &ui_page_about},
};
const ui_menu_page_t ui_page_settings = {TR_SETTINGS, settings_items, CORE_ARRAY_SIZE(settings_items), true, false};
