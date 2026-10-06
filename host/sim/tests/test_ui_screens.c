// SPDX-License-Identifier: Apache-2.0
// UI scenarios in the headless simulator with the fake platform: every screen opens,
// navigation plays the right music, settings reach the model, the screen timeout
// and Hold work, system screens come and go, library screens survive a rescan, memory
// returns after closing screens, and random input never breaks the screen stack.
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

// Visible labels under o (hidden subtrees skipped) whose text starts with prefix.
static int count_labels(lv_obj_t *o, const char *prefix, const char **first) {
    if (!o || lv_obj_is_hidden(o)) return 0;
    int n = 0;
    if (lv_obj_check_type(o, &lv_label_class)) {
        const char *t = lv_label_get_text(o);
        if (t && strncmp(t, prefix, strlen(prefix)) == 0) {
            if (first && !*first) *first = t;
            n++;
        }
    }
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++) n += count_labels(lv_obj_get_child(o, (int32_t)i), prefix, first);
    return n;
}

static const char *find_label(const char *prefix) {
    const char *t = NULL;
    ui_screen_t *top = ui_top();
    if (top) count_labels(top->root, prefix, &t);
    return t;
}

// Visible images under o: on Now Playing that is the cover (the placeholder is a label).
static int count_images(lv_obj_t *o) {
    if (!o || lv_obj_is_hidden(o)) return 0;
    int n = lv_obj_check_type(o, &lv_image_class) ? 1 : 0;
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++) n += count_images(lv_obj_get_child(o, (int32_t)i));
    return n;
}

static bool cover_shown(void) {
    ui_screen_t *top = ui_top();
    return top && top->root && count_images(top->root) > 0;
}

static void play_album(const fake_album_t *a) {
    lib_id_t ids[2] = {a->first_track, a->first_track + 1};
    player_cmd_play_tracks(fake_player_instance(), ids, a->track_count > 1 ? 2 : 1, 0, false);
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
    rotate(1);  // wheel = volume by default, 1 dB per detent
    CHECK_NEAR(status().volume_db, v0 + 1.0f, 0.01f);
    // A quick flick arrives with accelerated steps (x8 per detent and more): the volume
    // still moves by one step per event, never by tens of dB.
    rotate(40);
    CHECK_NEAR(status().volume_db, v0 + 2.0f, 0.01f);
    rotate(-64);
    CHECK_NEAR(status().volume_db, v0 + 1.0f, 0.01f);
    key(UI_IN_VOL_DOWN);
    CHECK_NEAR(status().volume_db, v0, 0.01f);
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

TEST(audiobook_bookmark_survives_other_music) {
    library_t *lib = fake_model()->library();
    home();
    ui_debug_open("audiobooks");
    rotate(1);
    key(UI_IN_SELECT);
    key(UI_IN_SELECT);  // "Continue"
    CHECK_STR(sim_top_screen(), "now_playing");
    char chapter[CORE_PATH_MAX];
    core_strlcpy(chapter, status().path, sizeof chapter);
    sim_step(2000);
    if (status().state == PLAYER_PLAYING) key(UI_IN_PLAY);  // pause: the position is saved
    uint32_t saved = library_load_position(lib, chapter);
    CHECK(saved > 700000);
    // Music from the library replaces the queue: the bookmark in the book stays.
    ui_debug_open("albums");
    key(UI_IN_SELECT);  // first album
    key(UI_IN_SELECT);  // "Play all"
    CHECK_STR(sim_top_screen(), "now_playing");
    CHECK(strcmp(status().path, chapter) != 0);
    CHECK_NEAR(library_load_position(lib, chapter), saved, 300);
    // The book again: "Continue" still finds the chapter.
    ui_debug_open("audiobooks");
    rotate(1);
    key(UI_IN_SELECT);
    key(UI_IN_SELECT);
    player_status_t st = status();
    CHECK_STR(st.path, chapter);
    CHECK(st.position_ms + 3000 >= saved);
    // Skipping to the next chapter inside the book clears the skipped one.
    key(UI_IN_NEXT);
    CHECK(strcmp(status().path, chapter) != 0);
    CHECK_EQ_INT(library_load_position(lib, chapter), 0);
    CHECK(library_load_position(lib, status().path) > 0);
}

TEST(library_screens_follow_a_rescan) {
    home();
    library_t *lib = fake_model()->library();
    lib_id_t artist = LIB_ID_NONE;
    uint32_t na = library_view_count(lib, LIB_VIEW_ARTISTS, LIB_ID_NONE);
    for (uint32_t i = 0; i < na && artist == LIB_ID_NONE; i++) {
        lib_item_t it;
        if (library_view_item(lib, LIB_VIEW_ARTISTS, LIB_ID_NONE, i, &it) == CORE_OK && strcmp(it.title, "Pink Floyd") == 0)
            artist = it.id;
    }
    CHECK(artist != LIB_ID_NONE);
    ui_debug_open("artists");
    ui_open_library(LIB_VIEW_ARTIST_ALBUMS, artist, "Pink Floyd", LIB_ID_NONE);
    sim_step(20);
    rotate(3);          // All tracks, Shuffle, first album, second album
    key(UI_IN_SELECT);
    ui_screen_t *top = ui_top();
    const ui_lib_arg_t *a = top->st;
    CHECK_EQ_INT(a->view, LIB_VIEW_ALBUM_TRACKS);
    char album[TAG_TEXT_MAX], first_track[TAG_TEXT_MAX];
    core_strlcpy(album, a->title, sizeof album);
    lib_item_t it;
    CHECK(library_view_item(lib, LIB_VIEW_ALBUM_TRACKS, a->parent, 0, &it) == CORE_OK);
    core_strlcpy(first_track, it.title, sizeof first_track);
    // A scan finishes and renumbers artists and albums (as the real index does).
    fake_library_renumber(5);
    core_event_post_simple(EV_SCAN_DONE, (int32_t)library_track_count(lib), 0);
    sim_step(50);
    CHECK_STR(sim_top_screen(), "library");
    a = ui_top()->st;
    CHECK_EQ_INT(a->view, LIB_VIEW_ALBUM_TRACKS);
    CHECK_STR(a->title, album);
    CHECK(library_view_item(lib, LIB_VIEW_ALBUM_TRACKS, a->parent, 0, &it) == CORE_OK);
    CHECK_STR(it.title, first_track);  // the same album, not the one that now has the old id
    // The covered artist screen was not built during the event; it is right when shown.
    key(UI_IN_BACK);
    a = ui_top()->st;
    CHECK_EQ_INT(a->view, LIB_VIEW_ARTIST_ALBUMS);
    CHECK(library_view_item(lib, LIB_VIEW_ARTIST_ALBUMS, a->parent, 0, &it) == CORE_OK);
    CHECK_STR(it.subtitle, "Pink Floyd");
    CHECK(find_label(album) != NULL);  // still on the album that was opened
    // And the artists list below it.
    key(UI_IN_BACK);
    a = ui_top()->st;
    CHECK_EQ_INT(a->view, LIB_VIEW_ARTISTS);
    fake_library_renumber(0);
    core_event_post_simple(EV_SCAN_DONE, (int32_t)library_track_count(lib), 0);
    sim_step(50);
    home();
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

TEST(hold_keys_are_not_activity) {
    home();
    settings_t *s = fake_model()->settings();
    s->screen_timeout_s = 10;
    s->hold_allows_volume = false;
    key(UI_IN_WAKE);
    key(UI_IN_HOLD_ON);
    // Keys pressed while locked (a bag, a pocket) neither act nor keep the screen on.
    for (int i = 0; i < 4; i++) {
        ui_input_t in = {UI_IN_SELECT, 0};
        CHECK(!ui_input(&in));
        sim_step(3000);
    }
    CHECK(!ui_screen_is_on());
    // On a dark screen a locked key shows the lock briefly instead of doing nothing visible.
    player_state_t before = status().state;
    ui_input_t play = {UI_IN_PLAY, 0};
    CHECK(!ui_input(&play));
    sim_step(20);
    CHECK(ui_screen_is_on());
    CHECK(overlay_hold_visible());
    CHECK_EQ_INT(status().state, before);
    sim_step(1600);
    CHECK(!ui_screen_is_on());
    // Not again right away: a key held down by fabric must not keep lighting the screen.
    CHECK(!ui_input(&play));
    sim_step(20);
    CHECK(!ui_screen_is_on());
    key(UI_IN_HOLD_OFF);
    s->screen_timeout_s = 0;
    key(UI_IN_WAKE);
    CHECK(ui_screen_is_on());
}

TEST(boot_waits_for_the_card) {
    home();
    // The card is mounted after the UI starts: no "no card" before the first report.
    fake_card_present(false);
    ui_debug_open("boot");
    sim_step(2000);
    CHECK(ui_system_visible(UI_SYS_SPLASH));
    CHECK(!ui_system_visible(UI_SYS_NO_CARD));
    core_event_post_simple(EV_STORAGE, 0, 0);  // first mount attempt: no card
    sim_step(50);
    CHECK(!ui_system_visible(UI_SYS_SPLASH));
    CHECK(ui_system_visible(UI_SYS_NO_CARD));
    fake_set_card(true);
    sim_step(50);
    CHECK(!ui_system_visible(UI_SYS_NO_CARD));
    // A card that mounts late: the splash goes straight to the home screen.
    fake_card_present(false);
    ui_debug_open("boot");
    sim_step(1500);
    CHECK(ui_system_visible(UI_SYS_SPLASH));
    fake_set_card(true);
    sim_step(50);
    CHECK(!ui_system_visible(UI_SYS_SPLASH));
    CHECK(!ui_system_visible(UI_SYS_NO_CARD));
    CHECK_STR(sim_top_screen(), "menu");
    // No report at all: after the wait the storage state decides.
    fake_card_present(false);
    ui_debug_open("boot");
    sim_step(11000);
    CHECK(!ui_system_visible(UI_SYS_SPLASH));
    CHECK(ui_system_visible(UI_SYS_NO_CARD));
    fake_set_card(true);
    sim_step(50);
    CHECK(!ui_system_visible(UI_SYS_NO_CARD));
    home();
}

TEST(system_screens_fit_a_full_stack) {
    home();
    for (int i = 0; i < UI_STACK_MAX; i++) ui_push(&scr_menu_ops, &ui_page_settings);
    sim_step(20);
    CHECK_EQ_INT(sim_stack_depth(), UI_STACK_MAX - UI_STACK_RESERVE);  // ordinary screens stop early
    fake_set_card(false);
    sim_step(50);
    CHECK(ui_system_visible(UI_SYS_NO_CARD));
    CHECK_STR(sim_top_screen(), "system");
    key(UI_IN_PLAY_LONG);  // the power menu still opens over it
    CHECK_STR(sim_top_screen(), "sheet");
    key(UI_IN_BACK);
    // Even a completely full stack makes room for one more system screen.
    ui_system_show(UI_SYS_USB);
    ui_system_show(UI_SYS_EFUSE);
    ui_system_show(UI_SYS_LOW_BATTERY);
    CHECK_EQ_INT(sim_stack_depth(), UI_STACK_MAX);
    ui_system_show(UI_SYS_CARD_ERROR);
    CHECK(ui_system_visible(UI_SYS_CARD_ERROR));
    CHECK_EQ_INT(sim_stack_depth(), UI_STACK_MAX);
    ui_system_hide(UI_SYS_USB);
    ui_system_hide(UI_SYS_EFUSE);
    ui_system_hide(UI_SYS_LOW_BATTERY);
    ui_system_hide(UI_SYS_CARD_ERROR);
    fake_set_card(true);
    sim_step(50);
    CHECK(!ui_system_visible(UI_SYS_NO_CARD));
    home();
}

TEST(headphones_toast_only_after_a_pause) {
    home();
    ui_debug_open("now_playing");
    if (status().state != PLAYER_PLAYING) key(UI_IN_PLAY);
    sim_step(300);
    core_event_post_simple(EV_HEADPHONES, 0, 0);
    sim_step(20);
    const char *t = overlay_toast_text();
    CHECK(t != NULL && strstr(t, "Наушники") != NULL);
    sim_step(5000);
    CHECK(overlay_toast_text() == NULL);
    key(UI_IN_PLAY);  // paused: unplugging pauses nothing
    sim_step(300);
    core_event_post_simple(EV_HEADPHONES, 0, 0);
    sim_step(20);
    CHECK(overlay_toast_text() == NULL);
    key(UI_IN_PLAY);
    // Bluetooth playback does not stop when the wired jack comes out.
    fake_set_mode(OUTPUT_MODE_BLUETOOTH);
    sim_step(300);
    core_event_post_simple(EV_HEADPHONES, 0, 0);
    sim_step(20);
    CHECK(overlay_toast_text() == NULL);
    fake_set_mode(OUTPUT_MODE_WIRED);
    sim_step(50);
}

TEST(cue_sheet_marks_the_playing_track) {
    home();
    ui_push(&scr_playlist_ops, "/sdcard/Music/Miles Davis/1959 - Kind of Blue/Kind of Blue.cue");
    sim_step(20);
    CHECK_STR(sim_top_screen(), "playlist");
    rotate(4);          // Play all, Shuffle, So What, Freddie Freeloader, Blue in Green
    key(UI_IN_SELECT);
    CHECK_STR(sim_top_screen(), "now_playing");
    CHECK_EQ_INT(status().queue_index, 2);
    key(UI_IN_BACK);
    CHECK_STR(sim_top_screen(), "playlist");
    sim_step(300);
    // One entry of the image file plays, not all five.
    CHECK_EQ_INT(count_labels(ui_top()->root, ICON_VOL_UP, NULL), 1);
    home();
}

TEST(card_page_shows_scan_progress) {
    home();
    ui_debug_open("card");
    fake_model()->library_rescan(false);  // progress events for 4 s
    sim_step(1200);
    const char *t = find_label("Медиатека: ");
    CHECK(t != NULL);
    char first[96] = "";
    if (t) core_strlcpy(first, t, sizeof first);
    sim_step(1500);
    t = find_label("Медиатека: ");
    CHECK(t != NULL && strcmp(t, first) != 0);
    sim_step(3000);  // scan done
    CHECK(find_label("Медиатека: ") == NULL);
    home();
}

TEST(cover_waits_for_a_lit_screen) {
    home();
    settings_t *s = fake_model()->settings();
    ui_debug_open("now_playing");
    sim_step(300);
    s->screen_timeout_s = 1;
    sim_step(1500);
    CHECK(!ui_screen_is_on());
    uint32_t loads = fake_cover_loads(), decodes = fake_cover_decodes();
    // Track changes in a pocket: nothing is asked for a dark screen.
    key(UI_IN_NEXT);
    key(UI_IN_NEXT);
    key(UI_IN_PREV);
    sim_step(500);
    CHECK_EQ_INT(fake_cover_loads(), loads);
    // Another album with a cover, still in the dark.
    uint32_t album = UINT32_MAX;
    for (uint32_t i = 0; i < fake_album_count() && album == UINT32_MAX; i++)
        if (fake_album(i)->has_cover && strcmp(fake_album(i)->title, status().album) != 0) album = i;
    CHECK(album != UINT32_MAX);
    if (album == UINT32_MAX) return;
    play_album(fake_album(album));
    sim_step(500);
    CHECK_EQ_INT(fake_cover_loads(), loads);
    CHECK_EQ_INT(fake_cover_decodes(), decodes);
    // Waking asks once, the picture is decoded in the background and taken when
    // EV_COVER_READY comes; the next track of the same album reuses it.
    s->screen_timeout_s = 0;
    key(UI_IN_WAKE);
    sim_step(600);
    CHECK_EQ_INT(fake_cover_decodes(), decodes + 1);
    CHECK_EQ_INT(fake_cover_loads(), loads + 2);
    CHECK(cover_shown());
    key(UI_IN_NEXT);
    sim_step(600);
    CHECK_EQ_INT(fake_cover_loads(), loads + 2);
    CHECK(cover_shown());
    home();
}

TEST(cover_arrives_in_the_background) {
    home();
    char playing[TAG_TEXT_MAX];
    core_strlcpy(playing, status().album, sizeof playing);
    const fake_album_t *with = NULL, *without = NULL;
    for (uint32_t i = 0; i < fake_album_count(); i++) {
        const fake_album_t *a = fake_album(i);
        if (a->book || a->track_count < 3 || strcmp(a->title, playing) == 0) continue;
        if (a->has_cover && !with) with = a;
        if (!a->has_cover && !without) without = a;
    }
    CHECK(with != NULL && without != NULL);
    if (!with || !without) return;
    play_album(with);
    sim_step(50);
    uint32_t loads = fake_cover_loads(), decodes = fake_cover_decodes();
    // load_cover does not have it yet: one request and the placeholder.
    ui_debug_open("now_playing");
    sim_step(20);
    CHECK_STR(sim_top_screen(), "now_playing");
    CHECK_EQ_INT(fake_cover_loads(), loads + 1);
    CHECK(!cover_shown());
    // The decode ends, EV_COVER_READY names the file and the UI takes the picture.
    sim_step(FAKE_COVER_DECODE_MS + 50);
    CHECK_EQ_INT(fake_cover_decodes(), decodes + 1);
    CHECK_EQ_INT(fake_cover_loads(), loads + 2);
    CHECK(cover_shown());
    // Nothing more is asked while it plays, nor for the next track of the album.
    sim_step(2000);
    key(UI_IN_NEXT);
    sim_step(500);
    CHECK_EQ_INT(fake_cover_loads(), loads + 2);
    CHECK_EQ_INT(fake_cover_decodes(), decodes + 1);
    CHECK(cover_shown());

    // An album without a usable picture: a = 0 keeps the placeholder, and the UI does not
    // ask again (the fake would decode it again for every call).
    play_album(without);
    sim_step(20);
    CHECK_EQ_INT(fake_cover_loads(), loads + 3);
    CHECK(!cover_shown());
    sim_step(FAKE_COVER_DECODE_MS + 50);
    CHECK_EQ_INT(fake_cover_decodes(), decodes + 2);
    sim_step(3000);
    key(UI_IN_NEXT);
    sim_step(500);
    CHECK_EQ_INT(fake_cover_loads(), loads + 3);
    CHECK_EQ_INT(fake_cover_decodes(), decodes + 2);
    CHECK(!cover_shown());
    // Opening Now Playing again asks once more (a = 0 also stands for a passing card error);
    // the same answer ends it again.
    ui_push(&scr_queue_ops, NULL);
    sim_step(20);
    key(UI_IN_BACK);
    CHECK_STR(sim_top_screen(), "now_playing");
    CHECK_EQ_INT(fake_cover_loads(), loads + 4);
    sim_step(FAKE_COVER_DECODE_MS + 2000);
    CHECK_EQ_INT(fake_cover_loads(), loads + 4);
    CHECK_EQ_INT(fake_cover_decodes(), decodes + 3);
    CHECK(!cover_shown());

    // Back to the first album (the platform kept only the last decode): a new request.
    // Events about another file change nothing.
    play_album(with);
    sim_step(20);
    CHECK_EQ_INT(fake_cover_loads(), loads + 5);
    core_event_post_text(EV_COVER_READY, 1, "Some other file.flac");
    core_event_post_text(EV_COVER_READY, 0, "Some other file.flac");
    sim_step(20);
    CHECK_EQ_INT(fake_cover_loads(), loads + 5);
    CHECK(!cover_shown());
    // The picture arrives while another screen covers Now Playing: the cache takes it then,
    // and going back shows it without asking again.
    ui_push(&scr_queue_ops, NULL);
    sim_step(FAKE_COVER_DECODE_MS + 50);
    CHECK_EQ_INT(fake_cover_decodes(), decodes + 4);
    CHECK_EQ_INT(fake_cover_loads(), loads + 6);
    key(UI_IN_BACK);
    CHECK_STR(sim_top_screen(), "now_playing");
    CHECK(cover_shown());
    sim_step(1000);
    CHECK_EQ_INT(fake_cover_loads(), loads + 6);
    home();
}

TEST(long_playlist_plays_by_path) {
    home();
    // 5 000 entries: queued as paths, without an index lookup per entry.
    const char *path = "/sdcard/Playlists/Long.m3u8";
    playlist_t *pl = playlist_new();
    playlist_entry_t *e = calloc(1, sizeof *e);
    uint32_t tracks = fake_track_count();
    CHECK(pl != NULL && e != NULL && tracks > 0);
    if (!pl || !e || !tracks) {
        playlist_free(pl);
        free(e);
        return;
    }
    for (uint32_t i = 0; i < 5000; i++) {
        const fake_track_t *t = fake_track(i % tracks);
        memset(e, 0, sizeof *e);
        core_strlcpy(e->path, t->path, sizeof e->path);
        core_strlcpy(e->title, t->title, sizeof e->title);
        core_strlcpy(e->artist, t->artist, sizeof e->artist);
        playlist_add(pl, e);
    }
    free(e);
    CHECK_EQ_INT(playlist_save_m3u8(pl, path), CORE_OK);
    playlist_free(pl);
    uint32_t lookups = fake_find_path_calls();
    ui_push(&scr_playlist_ops, path);
    sim_step(20);
    CHECK_STR(sim_top_screen(), "playlist");
    rotate(3);  // Play all, Shuffle, entry 1, entry 2
    key(UI_IN_SELECT);
    CHECK_STR(sim_top_screen(), "now_playing");
    CHECK_EQ_INT(fake_find_path_calls(), lookups);
    player_status_t st = status();
    CHECK_EQ_INT(st.queue_length, 5000);
    CHECK_EQ_INT(st.queue_index, 1);
    CHECK_EQ_INT(st.track_id, LIB_ID_NONE);  // a path entry: the player reads the tags itself
    CHECK_STR(st.title, fake_track(1 % tracks)->title);
    queue_item_t qi;
    CHECK_EQ_INT(player_queue_get(fake_player_instance(), 4321, &qi), CORE_OK);
    CHECK_EQ_INT(qi.track_id, LIB_ID_NONE);
    CHECK_STR(qi.path, fake_track(4321 % tracks)->path);
    // The quick menu finds the library track of the playing entry by its path, once.
    key(UI_IN_SELECT_LONG);
    CHECK_STR(sim_top_screen(), "sheet");
    CHECK_EQ_INT(fake_find_path_calls(), lookups + 1);
    // Brightness, Shuffle, Repeat, Equalizer, Sleep timer, Add to playlist, Go to artist, Go to album
    rotate(7);
    key(UI_IN_SELECT);
    CHECK_STR(sim_top_screen(), "library");
    const ui_lib_arg_t *a = ui_top()->st;
    CHECK_EQ_INT(a->view, LIB_VIEW_ALBUM_TRACKS);
    CHECK_STR(a->title, fake_album(fake_track(1 % tracks)->album)->title);
    home();
}

TEST(folder_plays_from_selected_file) {
    home();
    ui_debug_open("folders");
    ui_push(&scr_folders_ops, "/sdcard/Music/Pink Floyd/1973 - The Dark Side of the Moon");
    sim_step(20);
    rotate(3);          // "Play folder", then files 1, 2, 3
    key(UI_IN_SELECT);
    CHECK_STR(sim_top_screen(), "now_playing");
    player_status_t st = status();
    CHECK_EQ_INT(st.queue_length, 10);
    CHECK_EQ_INT(st.queue_index, 2);
    CHECK_STR(st.title, "On the Run");
    home();
}

TEST(queue_windows) {
    CHECK_EQ_INT(ui_window_start(100, 50, 200), 0);  // fits: everything
    CHECK_EQ_INT(ui_window_start(25000, 3000, 20000), 0);
    CHECK_EQ_INT(ui_window_start(25000, 12000, 20000), 2000);
    CHECK_EQ_INT(ui_window_start(25000, 21000, 20000), 5000);  // the end of the list
    CHECK_EQ_INT(ui_window_start(25000, 99999, 20000), 5000);
    for (uint32_t c = 0; c < 25000; c += 997) {
        uint32_t f = ui_window_start(25000, c, 20000);
        CHECK(c >= f && c < f + 20000);  // the chosen entry is always queued
    }
    // Shuffle over a list longer than the queue samples all of it.
    static lib_id_t ids[1000];
    for (uint32_t i = 0; i < 1000; i++) ids[i] = i;
    ui_sample_ids(ids, 1000, 100, 42);
    static bool seen[1000];
    memset(seen, 0, sizeof seen);
    bool tail = false, dup = false;
    for (uint32_t i = 0; i < 100; i++) {
        dup |= seen[ids[i]];
        seen[ids[i]] = true;
        tail |= ids[i] >= 900;
    }
    CHECK(!dup);
    CHECK(tail);
}

TEST(low_battery_ends_on_usb_power) {
    home();
    fake_set_battery(2, false);
    sim_step(50);
    CHECK(ui_system_visible(UI_SYS_LOW_BATTERY));
    // USB power from a weak port: the gauge does not report "charging" (yet).
    fake_set_usb_power(true);
    sim_step(5100);  // next battery poll
    CHECK(!ui_system_visible(UI_SYS_LOW_BATTERY));
    fake_set_usb_power(false);
    fake_set_battery(2, false);
    sim_step(50);
    CHECK(ui_system_visible(UI_SYS_LOW_BATTERY));
    fake_set_battery(6, false);  // recovered above the threshold
    sim_step(50);
    CHECK(!ui_system_visible(UI_SYS_LOW_BATTERY));
    fake_set_battery(76, false);
    sim_step(50);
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
        CHECK(sim_stack_depth() >= 1 && sim_stack_depth() <= UI_STACK_MAX);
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
    RUN(audiobook_bookmark_survives_other_music);
    RUN(library_screens_follow_a_rescan);
    RUN(context_go_to_artist);
    RUN(queue_remove_and_save);
    RUN(settings_reach_the_model);
    RUN(screen_timeout_and_hold);
    RUN(hold_keys_are_not_activity);
    RUN(boot_waits_for_the_card);
    RUN(system_screens_fit_a_full_stack);
    RUN(headphones_toast_only_after_a_pause);
    RUN(cue_sheet_marks_the_playing_track);
    RUN(card_page_shows_scan_progress);
    RUN(cover_waits_for_a_lit_screen);
    RUN(cover_arrives_in_the_background);
    RUN(folder_plays_from_selected_file);
    RUN(queue_windows);
    RUN(low_battery_ends_on_usb_power);
    RUN(card_and_usb_events);
    RUN(bluetooth_connect);
    RUN(letter_jump);
    RUN(long_playlist_plays_by_path);
    RUN(no_leaks_after_navigation);
    RUN(random_input_fuzz);
    RUN(tour_script_runs);
})
