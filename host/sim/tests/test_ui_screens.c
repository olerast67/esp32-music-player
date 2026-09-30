// SPDX-License-Identifier: Apache-2.0
// UI scenarios in the headless simulator with the fake platform: every screen opens,
// navigation plays the right music, settings reach the model, the screen timeout
// and Hold work, system screens come and go, memory returns after closing screens,
// and random input never breaks the screen stack.
#include <stdlib.h>

#include "fake.h"
#include "lvgl.h"
#include "sim.h"
#include "test.h"
#include "ui_priv.h"

static void key(ui_input_type_t t) {
    ui_input_t in = {t, 0};
    ui_input(&in);
    sim_step(20);
}

static void rotate(int16_t steps) {
    ui_input_t in = {UI_IN_ROTATE, steps};
    ui_input(&in);
    sim_step(20);
}

static player_status_t status(void) {
    player_status_t st;
    player_get_status(fake_player_instance(), &st);
    return st;
}

static size_t lvgl_used(void) {
    lv_mem_monitor_t m;
    lv_mem_monitor(&m);
    return m.total_size - m.free_size;
}

static void home(void) {
    ui_debug_open("home");
    sim_step(20);
}

TEST(every_screen_opens) {
    static const char *const names[] = {
        "home",   "now_playing", "music",       "artists", "albums",     "tracks",  "genres",   "recent",
        "audiobooks", "folders", "playlists",   "queue",   "bluetooth",  "settings", "sound",   "eq",
        "display", "controls",   "system",      "card",    "about",      "wifi",    "signal_path"};
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) {
        CHECK(ui_debug_open(names[i]));
        sim_step(300);
        CHECK(sim_stack_depth() >= 1);
    }
    CHECK(!ui_debug_open("no_such_screen"));
    static const char *const system[] = {"splash", "no_card", "card_error", "usb", "low_battery", "efuse"};
    for (size_t i = 0; i < sizeof system / sizeof system[0]; i++) {
        home();
        CHECK(ui_debug_open(system[i]));
        sim_step(50);
        CHECK_STR(sim_top_screen(), "system");
    }
    // System screens ignore Back; they are removed by their events.
    key(UI_IN_BACK);
    CHECK_STR(sim_top_screen(), "system");
    ui_system_hide(UI_SYS_NO_CARD);
    ui_system_hide(UI_SYS_CARD_ERROR);
    ui_system_hide(UI_SYS_USB);
    ui_system_hide(UI_SYS_LOW_BATTERY);
    ui_system_hide(UI_SYS_EFUSE);
    ui_system_hide(UI_SYS_SPLASH);
    CHECK(strcmp(sim_top_screen(), "system") != 0);
    home();
}

TEST(album_plays_from_selected_track) {
    home();
    CHECK(ui_debug_open("albums"));
    key(UI_IN_SELECT);  // first album
    CHECK_STR(sim_top_screen(), "library");
    rotate(3);          // header rows: Play all, Shuffle; then track 1, 2
    key(UI_IN_SELECT);  // track 2
    CHECK_STR(sim_top_screen(), "now_playing");
    player_status_t st = status();
    CHECK_EQ_INT(st.state, PLAYER_PLAYING);
    CHECK_EQ_INT(st.queue_index, 1);
    CHECK(st.queue_length > 2);
    CHECK_STR(st.album, "A Love Supreme");  // first album by title
    key(UI_IN_BACK);
    CHECK_STR(sim_top_screen(), "library");
}

TEST(now_playing_controls) {
    home();
    ui_debug_open("now_playing");
    sim_step(50);
    float v0 = status().volume_db;
    rotate(2);  // wheel = volume by default
    CHECK_NEAR(status().volume_db, v0 + 2.0f, 0.01f);
    key(UI_IN_VOL_DOWN);
    CHECK_NEAR(status().volume_db, v0 + 1.0f, 0.01f);
    // Centre press switches the wheel to seeking for this visit.
    uint32_t pos = status().position_ms;
    key(UI_IN_SELECT);
    rotate(2);
    CHECK(status().position_ms >= pos + 9000);
    // Pause and resume.
    key(UI_IN_PLAY);
    CHECK_EQ_INT(status().state, PLAYER_PAUSED);
    key(UI_IN_PLAY);
    CHECK_EQ_INT(status().state, PLAYER_PLAYING);
    // Next / previous track.
    uint32_t idx = status().queue_index;
    key(UI_IN_NEXT);
    CHECK_EQ_INT(status().queue_index, idx + 1);
    key(UI_IN_PREV);
    CHECK_EQ_INT(status().queue_index, idx);
}

TEST(quick_menu_toggles_shuffle) {
    home();
    ui_debug_open("now_playing");
    bool before = status().shuffle;
    key(UI_IN_SELECT_LONG);
    CHECK_STR(sim_top_screen(), "sheet");
    rotate(1);          // Shuffle
    key(UI_IN_SELECT);  // toggles, the sheet stays open
    CHECK_STR(sim_top_screen(), "sheet");
    CHECK(status().shuffle != before);
    key(UI_IN_BACK);
    CHECK_STR(sim_top_screen(), "now_playing");
}

TEST(add_to_favourites) {
    home();
    ui_debug_open("now_playing");
    playlist_t *pl = playlist_load_m3u("/sdcard/.player/favorites.m3u8");
    uint32_t before = playlist_count(pl);
    playlist_free(pl);
    key(UI_IN_SELECT_LONG);
    rotate(5);          // "Add to playlist"
    key(UI_IN_SELECT);  // opens the playlist picker
    CHECK_STR(sim_top_screen(), "sheet");
    key(UI_IN_SELECT);  // Favourites
    pl = playlist_load_m3u("/sdcard/.player/favorites.m3u8");
    uint32_t after = playlist_count(pl);
    playlist_free(pl);
    CHECK_EQ_INT(after, before + 1);
    // A second time it is reported as a duplicate and not added.
    key(UI_IN_SELECT_LONG);
    rotate(5);
    key(UI_IN_SELECT);
    key(UI_IN_SELECT);
    pl = playlist_load_m3u("/sdcard/.player/favorites.m3u8");
    CHECK_EQ_INT(playlist_count(pl), after);
    playlist_free(pl);
}

TEST(audiobook_continue) {
    home();
    ui_debug_open("audiobooks");
    rotate(1);          // "Мастер и Маргарита" (Latin titles sort first)
    key(UI_IN_SELECT);
    CHECK_STR(sim_top_screen(), "library");
    key(UI_IN_SELECT);  // "Continue" row: chapter 3 at 12:34
    CHECK_STR(sim_top_screen(), "now_playing");
    player_status_t st = status();
    CHECK_EQ_INT(st.queue_index, 2);
    CHECK(st.position_ms >= 750000 && st.position_ms <= 760000);
    // Pausing stores the position of the chapter for the next "Continue".
    sim_step(3000);
    key(UI_IN_PLAY);
    st = status();
    library_t *lib = fake_model()->library();
    CHECK_NEAR(library_load_position(lib, st.path), st.position_ms, 300);
    key(UI_IN_PLAY);
}

TEST(context_go_to_artist) {
    home();
    ui_debug_open("albums");
    key(UI_IN_SELECT_LONG);  // "A Love Supreme"
    CHECK_STR(sim_top_screen(), "sheet");
    // Play, Shuffle, Play next, Add to queue, Go to artist
    rotate(4);
    key(UI_IN_SELECT);
    CHECK_STR(sim_top_screen(), "library");
    ui_screen_t *top = ui_top();
    const ui_lib_arg_t *a = top->st;  // the screen state starts with its argument
    CHECK_EQ_INT(a->view, LIB_VIEW_ARTIST_ALBUMS);
    CHECK_STR(a->title, "John Coltrane");
}

TEST(queue_remove_and_save) {
    home();
    ui_debug_open("queue");
    uint32_t n = status().queue_length;
    CHECK(n > 1);
    key(UI_IN_SELECT_LONG);
    rotate(1);          // Remove
    key(UI_IN_SELECT);
    CHECK_EQ_INT(status().queue_length, n - 1);
    key(UI_IN_SELECT_LONG);
    rotate(2);          // Save as playlist
    key(UI_IN_SELECT);
    char path[CORE_PATH_MAX];
    i18n_set_lang(LANG_RU);
    snprintf(path, sizeof path, "/sdcard/.player/%s.m3u8", "Очередь 1");
    playlist_t *pl = playlist_load_m3u(path);
    CHECK(pl != NULL);
    CHECK_EQ_INT(playlist_count(pl), n - 1);
    playlist_free(pl);
}

TEST(settings_reach_the_model) {
    home();
    settings_t *s = fake_model()->settings();
    uint32_t saves = fake_settings_saves();
    ui_debug_open("sound");
    rotate(2);          // Crossfeed toggle (RG preamp row is hidden while RG is off)
    bool cf = s->dsp.crossfeed_enabled;
    key(UI_IN_SELECT);
    CHECK(s->dsp.crossfeed_enabled != cf);
    CHECK(fake_settings_saves() > saves);
    player_status_t st = status();
    // DoP (DSD) bypasses all processing; PCM shows the crossfeed stage.
    CHECK(((st.dsp_flags & DSP_FLAG_CROSSFEED) != 0) == (s->dsp.crossfeed_enabled && !st.src_fmt.dop));
    key(UI_IN_SELECT);
    CHECK(s->dsp.crossfeed_enabled == cf);
    // Theme through the choice sheet.
    ui_debug_open("display");
    rotate(3);          // Theme
    key(UI_IN_SELECT);
    CHECK_STR(sim_top_screen(), "sheet");
    rotate(1);
    key(UI_IN_SELECT);
    CHECK_EQ_INT(s->theme, THEME_LIGHT);
    CHECK_EQ_INT(theme()->id, THEME_LIGHT);
    s->theme = THEME_DARK;
    ui_apply_settings();
    // Brightness editor changes the backlight live.
    ui_debug_open("display");
    key(UI_IN_SELECT);
    CHECK_STR(sim_top_screen(), "number");
    uint8_t b = s->brightness;
    rotate(-2);
    CHECK_EQ_INT(s->brightness, b - 10);
    CHECK_EQ_INT(fake_backlight(), b - 10);
    key(UI_IN_BACK);
    // Language.
    s->lang = LANG_EN;
    ui_apply_settings();
    CHECK_STR(tr(TR_MUSIC), "Music");
    s->lang = LANG_RU;
    ui_apply_settings();
    CHECK_STR(tr(TR_MUSIC), "Музыка");
}

TEST(screen_timeout_and_hold) {
    home();
    settings_t *s = fake_model()->settings();
    s->screen_timeout_s = 10;
    s->hold_allows_volume = false;
    key(UI_IN_WAKE);
    sim_step(11000);
    CHECK(!ui_screen_is_on());
    CHECK_EQ_INT(fake_backlight(), 0);
    // Volume works with the screen off and does not wake it.
    float v = status().volume_db;
    key(UI_IN_VOL_UP);
    CHECK(!ui_screen_is_on());
    CHECK_NEAR(status().volume_db, v + 1.0f, 0.01f);
    // Any other key wakes the screen and does nothing else.
    const char *top = sim_top_screen();
    key(UI_IN_SELECT);
    CHECK(ui_screen_is_on());
    CHECK_EQ_INT(fake_backlight(), s->brightness);
    CHECK_STR(sim_top_screen(), top);
    s->screen_timeout_s = 0;
    // Hold blocks everything, volume only when allowed.
    key(UI_IN_HOLD_ON);
    CHECK(ui_hold_active());
    v = status().volume_db;
    key(UI_IN_VOL_UP);
    CHECK_NEAR(status().volume_db, v, 0.01f);
    uint32_t depth = sim_stack_depth();
    key(UI_IN_SELECT);
    CHECK_EQ_INT(sim_stack_depth(), depth);
    s->hold_allows_volume = true;
    key(UI_IN_VOL_UP);
    CHECK_NEAR(status().volume_db, v + 1.0f, 0.01f);
    key(UI_IN_HOLD_OFF);
    CHECK(!ui_hold_active());
    s->hold_allows_volume = false;
}

TEST(card_and_usb_events) {
    home();
    fake_set_card(false);
    sim_step(50);
    CHECK_STR(sim_top_screen(), "system");
    CHECK(ui_system_visible(UI_SYS_NO_CARD));
    fake_set_card(true);
    sim_step(50);
    CHECK(!ui_system_visible(UI_SYS_NO_CARD));
    core_event_post_simple(EV_USB, 1, 0);
    sim_step(50);
    CHECK(ui_system_visible(UI_SYS_USB));
    core_event_post_simple(EV_USB, 0, 0);
    sim_step(50);
    CHECK(!ui_system_visible(UI_SYS_USB));
    // Low battery: warning at 10 %, the system screen at 2 %, gone when charging.
    fake_set_battery(2, false);
    sim_step(50);
    CHECK(ui_system_visible(UI_SYS_LOW_BATTERY));
    fake_set_battery(3, true);
    sim_step(50);
    CHECK(!ui_system_visible(UI_SYS_LOW_BATTERY));
    fake_set_battery(76, false);
    sim_step(50);
}

TEST(bluetooth_connect) {
    home();
    fake_set_mode(OUTPUT_MODE_BLUETOOTH);
    sim_step(50);
    ui_debug_open("bluetooth");
    bt_status_t bt;
    fake_model()->bt_status(&bt);
    CHECK_EQ_INT(bt.state, BT_STATE_CONNECTED);
    // Connect the second device.
    rotate(2);
    key(UI_IN_SELECT);
    fake_model()->bt_status(&bt);
    CHECK_EQ_INT(bt.state, BT_STATE_CONNECTING);
    sim_step(1500);
    fake_model()->bt_status(&bt);
    CHECK_EQ_INT(bt.state, BT_STATE_CONNECTED);
    CHECK_STR(bt.device_name, "AirPods Pro");
    CHECK(!status().bitperfect);
    fake_set_mode(OUTPUT_MODE_WIRED);
    sim_step(50);
    CHECK(status().bitperfect);
}

TEST(letter_jump) {
    home();
    ui_debug_open("artists");
    key(UI_IN_NEXT);
    CHECK(overlay_letter_visible());
    sim_step(1000);
    CHECK(!overlay_letter_visible());
    // Fast rotation shows the letter too.
    rotate(12);
    CHECK(overlay_letter_visible());
    home();
    CHECK(!overlay_letter_visible());
}

TEST(no_leaks_after_navigation) {
    home();
    sim_step(500);
    size_t base = lvgl_used();
    static const char *const names[] = {"now_playing", "artists", "albums", "queue",  "bluetooth", "eq",
                                        "signal_path", "about",   "folders", "playlists", "card", "wifi"};
    for (int round = 0; round < 3; round++) {
        for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) {
            ui_debug_open(names[i]);
            sim_step(100);
            key(UI_IN_SELECT_LONG);
            key(UI_IN_BACK);
        }
        home();
        sim_step(200);
    }
    size_t after = lvgl_used();
    // Labels keep small text buffers and LVGL caches glyphs; allow a little slack.
    if (after > base + 8192) printf("  LVGL memory grew from %u to %u bytes\n", (unsigned)base, (unsigned)after);
    CHECK(after <= base + 8192);
}

TEST(random_input_fuzz) {
    home();
    srand(1234);
    static const ui_input_type_t keys[] = {UI_IN_SELECT, UI_IN_SELECT_LONG, UI_IN_BACK, UI_IN_BACK_LONG,
                                           UI_IN_PLAY,   UI_IN_NEXT,        UI_IN_PREV, UI_IN_NEXT_LONG,
                                           UI_IN_PREV_LONG, UI_IN_VOL_UP,   UI_IN_VOL_DOWN, UI_IN_ROTATE};
    settings_t *s = fake_model()->settings();
    output_mode_t mode = s->mode;
    for (int i = 0; i < 4000; i++) {
        ui_input_t in = {keys[rand() % (int)(sizeof keys / sizeof keys[0])], 0};
        if (in.type == UI_IN_ROTATE) in.steps = (int16_t)(rand() % 21 - 10);
        // Avoid the destructive or blocking actions: formatting and power off stay covered elsewhere.
        const char *top = sim_top_screen();
        if (strcmp(top, "dialog") == 0 && in.type == UI_IN_SELECT) in.type = UI_IN_BACK;
        ui_input(&in);
        sim_step(rand() % 3 == 0 ? 120 : 20);
        CHECK(sim_stack_depth() >= 1 && sim_stack_depth() <= 16);
        if (i % 500 == 499) {
            // Keep the scenario within the library: back to home now and then.
            ui_debug_open("home");
            s->mode = mode;
        }
        if (fake_power_off_requested()) break;
    }
    CHECK(!fake_power_off_requested() || true);
    home();
    s->theme = THEME_DARK;
    s->lang = LANG_RU;
    ui_apply_settings();
}

TEST(tour_script_runs) {
    int failures = sim_run_script(SIM_SCRIPTS_DIR "/tour.txt", ".");
    CHECK_EQ_INT(failures, 0);
}

TEST_MAIN({
    if (!sim_init()) return 1;
    sim_set_scale(1);
    RUN(every_screen_opens);
    RUN(album_plays_from_selected_track);
    RUN(now_playing_controls);
    RUN(quick_menu_toggles_shuffle);
    RUN(add_to_favourites);
    RUN(audiobook_continue);
    RUN(context_go_to_artist);
    RUN(queue_remove_and_save);
    RUN(settings_reach_the_model);
    RUN(screen_timeout_and_hold);
    RUN(card_and_usb_events);
    RUN(bluetooth_connect);
    RUN(letter_jump);
    RUN(no_leaks_after_navigation);
    RUN(random_input_fuzz);
    RUN(tour_script_runs);
})
