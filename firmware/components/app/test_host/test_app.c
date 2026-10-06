// SPDX-License-Identifier: Apache-2.0
// Host tests for the portable parts of the app component: version tags and image header
// checks, DSP configuration, the settings file policy, power policies, scan pacing, path
// checks, UTF-8 truncation, readahead chunk alignment and ring buffer (against a reference
// model), album art: the scaler (against a direct box-filter reference), the choice of the
// TJpgDec scale, decoding of every JPEG layout in data/covers (against the pattern the
// pictures were generated from, gen_cover_jpegs.py), refused and corrupt files, and the RAM
// and card caches.
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app_logic.h"
#include "core/settings.h"
#include "cover_cache.h"
#include "cover_decode.h"
#include "cover_scale.h"
#include "ra_ring.h"
#include "tjpgd.h"
#include "test.h"

// ------------------------------------------------------------------ helpers ----
static uint32_t s_rng = 12345u;
static uint32_t rnd(void) {
    s_rng = s_rng * 1664525u + 1013904223u;
    return s_rng >> 8;
}

static uint8_t file_byte(int64_t off) { return (uint8_t)((off * 2654435761u) >> 13); }

// ---------------------------------------------------------------- versions ----
TEST(version_board_tag) {
    char tag[16];
    CHECK(app_version_board_tag("0.1.0+lite", tag, sizeof tag));
    CHECK_STR(tag, "lite");
    CHECK(app_version_board_tag("0.2.0-dev+abc1234.pro", tag, sizeof tag));
    CHECK_STR(tag, "pro");
    CHECK(app_version_board_tag("1.0.0-rc.1+pro-rev-b", tag, sizeof tag));
    CHECK_STR(tag, "pro-rev-b");
    CHECK(!app_version_board_tag("0.1.0", tag, sizeof tag));
    CHECK_STR(tag, "");
    CHECK(!app_version_board_tag("0.1.0+", tag, sizeof tag));
    CHECK(!app_version_board_tag("0.1.0+abc.", tag, sizeof tag));
    CHECK(!app_version_board_tag("0.1.0+LITE", tag, sizeof tag));
    CHECK(!app_version_board_tag("0.1.0+lite_x", tag, sizeof tag));
    CHECK(!app_version_board_tag("0.1.0+aaaaaaaaaaaaaaaa", tag, sizeof tag));  // 16 chars
    CHECK(!app_version_board_tag(NULL, tag, sizeof tag));
    char small[4];
    CHECK(!app_version_board_tag("0.1.0+lite", small, sizeof small));
}

TEST(version_tag_matches) {
    CHECK(app_version_tag_matches("0.1.0+lite", "lite"));
    CHECK(!app_version_tag_matches("0.1.0+lite", "pro"));
    CHECK(!app_version_tag_matches("0.1.0+lite", ""));
    CHECK(!app_version_tag_matches("0.1.0", "lite"));
    CHECK(app_version_tag_matches("9.9.9-dev+0123abc.pro", "pro"));
}

TEST(boot_action) {
    CHECK_EQ_INT(app_boot_action(false, "0.1.0+lite", "lite"), APP_BOOT_RUN);
    CHECK_EQ_INT(app_boot_action(false, "0.1.0+lite", "pro"), APP_BOOT_WRONG_TAG);
    CHECK_EQ_INT(app_boot_action(false, "0.1.0", "lite"), APP_BOOT_WRONG_TAG);
    CHECK_EQ_INT(app_boot_action(true, "0.2.0+lite", "lite"), APP_BOOT_CONFIRM_LATER);
    // A Pro build tagged "+lite" (stale build directory) running on its own board table.
    CHECK_EQ_INT(app_boot_action(true, "0.2.0+lite", "pro"), APP_BOOT_ROLL_BACK);
    CHECK_EQ_INT(app_boot_action(true, "0.2.0", "pro"), APP_BOOT_ROLL_BACK);
    CHECK_EQ_INT(app_boot_action(true, NULL, "pro"), APP_BOOT_ROLL_BACK);
    CHECK_EQ_INT(app_boot_action(true, "0.2.0+pro", NULL), APP_BOOT_ROLL_BACK);
}

// ------------------------------------------------------------ image header ----
static void make_image(uint8_t *img, uint16_t chip, const char *version, const char *project) {
    memset(img, 0, APP_IMG_HEAD_LEN);
    img[0] = APP_IMG_MAGIC;
    img[1] = 5;  // segments
    img[APP_IMG_CHIP_ID_OFFSET] = (uint8_t)(chip & 0xFF);
    img[APP_IMG_CHIP_ID_OFFSET + 1] = (uint8_t)(chip >> 8);
    uint8_t *d = img + APP_IMG_DESC_OFFSET;
    d[0] = 0x32;
    d[1] = 0x54;
    d[2] = 0xCD;
    d[3] = 0xAB;
    memcpy(d + APP_DESC_VERSION_OFFSET, version, strlen(version));
    memcpy(d + APP_DESC_PROJECT_OFFSET, project, strlen(project));
}

TEST(image_check) {
    uint8_t img[APP_IMG_HEAD_LEN];
    const app_image_expect_t lite = {.chip_id = 0, .project_name = "esp32_music_player", .board_tag = "lite"};
    char ver[40];
    make_image(img, 0, "0.1.0+lite", "esp32_music_player");
    CHECK_EQ_INT(app_image_check(img, sizeof img, &lite, ver, sizeof ver), APP_IMG_OK);
    CHECK_STR(ver, "0.1.0+lite");
    CHECK_EQ_INT(app_image_check(img, sizeof img - 1, &lite, ver, sizeof ver), APP_IMG_TOO_SHORT);
    CHECK_EQ_INT(app_image_check(NULL, 0, &lite, NULL, 0), APP_IMG_TOO_SHORT);

    make_image(img, 0, "0.1.0+pro", "esp32_music_player");
    CHECK_EQ_INT(app_image_check(img, sizeof img, &lite, ver, sizeof ver), APP_IMG_WRONG_BOARD);
    CHECK_STR(ver, "0.1.0+pro");
    make_image(img, 0, "0.1.0", "esp32_music_player");
    CHECK_EQ_INT(app_image_check(img, sizeof img, &lite, NULL, 0), APP_IMG_WRONG_BOARD);
    make_image(img, 0, "0.1.0+lite", "other_project");
    CHECK_EQ_INT(app_image_check(img, sizeof img, &lite, NULL, 0), APP_IMG_WRONG_PROJECT);
    make_image(img, 9, "0.1.0+lite", "esp32_music_player");  // ESP32-S3
    CHECK_EQ_INT(app_image_check(img, sizeof img, &lite, NULL, 0), APP_IMG_WRONG_CHIP);
    make_image(img, 0, "0.1.0+lite", "esp32_music_player");
    img[0] = 0xE8;
    CHECK_EQ_INT(app_image_check(img, sizeof img, &lite, NULL, 0), APP_IMG_BAD_MAGIC);
    make_image(img, 0, "0.1.0+lite", "esp32_music_player");
    img[APP_IMG_DESC_OFFSET] = 0;
    CHECK_EQ_INT(app_image_check(img, sizeof img, &lite, NULL, 0), APP_IMG_NOT_APP);

    // A version field without a terminator (32 characters) is read safely.
    make_image(img, 0, "0.1.0+lite", "esp32_music_player");
    memset(img + APP_IMG_DESC_OFFSET + APP_DESC_VERSION_OFFSET, 'x', APP_DESC_TEXT_LEN);
    CHECK_EQ_INT(app_image_check(img, sizeof img, &lite, ver, sizeof ver), APP_IMG_WRONG_BOARD);
    CHECK_EQ_INT(strlen(ver), APP_DESC_TEXT_LEN);
    for (int r = APP_IMG_OK; r <= APP_IMG_WRONG_BOARD; r++) CHECK(app_image_result_text((app_img_result_t)r)[0]);
}

// ---------------------------------------------------------------------- DSP ----
TEST(dsp_config_from_settings) {
    settings_t s;
    settings_defaults(&s);
    s.dsp.eq_enabled = true;
    s.dsp.crossfeed_enabled = true;
    dsp_config_t c;
    app_dsp_config(&s, false, -12.5f, &c);
    CHECK(c.sw_volume);
    CHECK(c.eq_enabled);
    CHECK(c.crossfeed_enabled);
    CHECK_NEAR(c.volume_db, -12.5, 1e-6);
    CHECK_EQ_INT(c.out_bits, 32);
    app_dsp_config(&s, true, 3.0f, &c);  // hardware volume, positive volume is clamped
    CHECK(!c.sw_volume);
    CHECK_NEAR(c.volume_db, 0.0, 1e-6);
    app_dsp_config(&s, false, NAN, &c);
    CHECK_NEAR(c.volume_db, 0.0, 1e-6);
    app_dsp_config(&s, false, -500.0f, &c);
    CHECK_NEAR(c.volume_db, -120.0, 1e-6);
    s.dsp.eq.band_count = 200;
    app_dsp_config(&s, false, -1.0f, &c);
    CHECK_EQ_INT(c.eq.band_count, DSP_MAX_BANDS);
    app_dsp_config(NULL, true, -1.0f, &c);  // defaults
    CHECK(!c.eq_enabled);
    CHECK(!c.sw_volume);
}

// ------------------------------------------------------------------- power ----
static battery_status_t batt(uint8_t pct, float volts, bool charging) {
    battery_status_t b;
    memset(&b, 0, sizeof b);
    b.present = true;
    b.percent = pct;
    b.volts = volts;
    b.charging = charging;
    return b;
}

TEST(battery_policy) {
    app_batt_policy_t p;
    memset(&p, 0, sizeof p);
    battery_status_t ok = batt(50, 3.8f, false), low = batt(2, 3.45f, false), lowv = batt(10, 3.35f, false);
    CHECK(!app_battery_should_power_off(&p, &ok, 1000));
    CHECK(!app_battery_should_power_off(&p, &low, 5000));
    CHECK(!app_battery_should_power_off(&p, &low, 6000));  // same gauge reading
    CHECK(!app_battery_should_power_off(&p, &low, 7000));
    CHECK(!app_battery_should_power_off(&p, &low, 10000));
    CHECK(app_battery_should_power_off(&p, &low, 15000));  // third reading 4 s apart
    // A good reading in between resets the count.
    memset(&p, 0, sizeof p);
    CHECK(!app_battery_should_power_off(&p, &lowv, 0));
    CHECK(!app_battery_should_power_off(&p, &lowv, 5000));
    CHECK(!app_battery_should_power_off(&p, &ok, 10000));
    CHECK(!app_battery_should_power_off(&p, &lowv, 15000));
    CHECK(!app_battery_should_power_off(&p, &lowv, 20000));
    CHECK(app_battery_should_power_off(&p, &lowv, 25000));
    // Charging or on USB power: never.
    battery_status_t chg = batt(1, 3.2f, true);
    memset(&p, 0, sizeof p);
    for (uint32_t t = 0; t < 60000; t += 5000) CHECK(!app_battery_should_power_off(&p, &chg, t));
    battery_status_t usb = batt(1, 3.2f, false);
    usb.usb_power = true;
    for (uint32_t t = 0; t < 60000; t += 5000) CHECK(!app_battery_should_power_off(&p, &usb, t));
    // No gauge: never.
    battery_status_t none;
    memset(&none, 0, sizeof none);
    for (uint32_t t = 0; t < 60000; t += 5000) CHECK(!app_battery_should_power_off(&p, &none, t));
    // An implausible voltage alone does not count, the percentage still does.
    battery_status_t bogus = batt(40, 0.0f, false);
    memset(&p, 0, sizeof p);
    for (uint32_t t = 0; t < 60000; t += 5000) CHECK(!app_battery_should_power_off(&p, &bogus, t));
    // Clock wrap-around.
    memset(&p, 0, sizeof p);
    uint32_t t0 = 0xFFFFF000u;
    CHECK(!app_battery_should_power_off(&p, &low, t0));
    CHECK(!app_battery_should_power_off(&p, &low, t0 + 5000));
    CHECK(app_battery_should_power_off(&p, &low, t0 + 10000));
}

TEST(auto_off) {
    app_autooff_t a;
    app_autooff_activity(&a, 1000);
    CHECK(!app_autooff_due(&a, 1000 + 19 * 60000, 20));
    CHECK(app_autooff_due(&a, 1000 + 20 * 60000, 20));
    CHECK(!app_autooff_due(&a, 1000 + 1000 * 60000u, 0));  // 0 = never
    app_autooff_activity(&a, 1000 + 15 * 60000);
    CHECK(!app_autooff_due(&a, 1000 + 30 * 60000, 20));
    app_autooff_activity(&a, 0xFFFFFF00u);
    CHECK(!app_autooff_due(&a, 0x100u, 1));
    CHECK(app_autooff_due(&a, 0xFFFFFF00u + 60000u, 1));
}

TEST(auto_off_hold) {
    CHECK(!app_autooff_hold(NULL));
    app_autooff_hold_t h = {.web_idle_ms = UINT32_MAX};
    CHECK(!app_autooff_hold(&h));  // wired or Bluetooth, nothing else going on
    h.usb_reader = true;
    CHECK(app_autooff_hold(&h));
    h.usb_reader = false;
    // Outside Wi-Fi mode the web counters mean nothing.
    h.web_idle_ms = 0;
    h.wifi_clients = 2;
    CHECK(!app_autooff_hold(&h));
    h.wifi_mode = true;
    h.wifi_clients = 0;
    h.web_idle_ms = UINT32_MAX;  // station mode, nobody has opened the page
    CHECK(!app_autooff_hold(&h));
    h.wifi_starting = true;
    CHECK(app_autooff_hold(&h));
    h.wifi_starting = false;
    h.wifi_clients = 1;  // a phone on our access point
    CHECK(app_autooff_hold(&h));
    h.wifi_clients = 0;
    h.web_idle_ms = 0;  // a request runs (a 40-minute upload in station mode)
    CHECK(app_autooff_hold(&h));
    h.web_idle_ms = APP_WEB_IDLE_HOLD_MS - 1;  // an open page polls every second
    CHECK(app_autooff_hold(&h));
    h.web_idle_ms = APP_WEB_IDLE_HOLD_MS;  // page closed two minutes ago
    CHECK(!app_autooff_hold(&h));
}

TEST(cpu_boost) {
    app_boost_t b;
    app_boost_reset(&b);
    CHECK_EQ_INT(app_boost_update(&b, true, 10, 0), 0);  // nothing learnt yet
    CHECK_EQ_INT(app_boost_update(&b, true, 1920, 10), 0);
    CHECK_EQ_INT(app_boost_update(&b, true, 1800, 20), 0);
    CHECK_EQ_INT(app_boost_update(&b, true, 400, 30), 1);   // below 30 %
    CHECK_EQ_INT(app_boost_update(&b, true, 300, 40), 0);   // already on
    CHECK_EQ_INT(app_boost_update(&b, true, 1900, 100), 0); // healthy, but not for 3 s yet
    CHECK_EQ_INT(app_boost_update(&b, true, 1000, 2000), 0);  // dip resets the healthy timer
    CHECK_EQ_INT(app_boost_update(&b, true, 1900, 2100), 0);
    CHECK_EQ_INT(app_boost_update(&b, true, 1900, 5000), 0);
    CHECK_EQ_INT(app_boost_update(&b, true, 1900, 5200), -1);
    CHECK_EQ_INT(app_boost_update(&b, true, 1900, 5300), 0);
    CHECK_EQ_INT(app_boost_update(&b, true, 100, 5400), 1);
    CHECK_EQ_INT(app_boost_update(&b, false, 0, 5500), -1);  // stopped playing
    CHECK_EQ_INT(app_boost_update(&b, false, 0, 5600), 0);
}

TEST(scan_pacing) {
    CHECK(!app_scan_should_wait(false, 0));
    CHECK(app_scan_should_wait(true, 0));
    CHECK(app_scan_should_wait(true, 499));
    CHECK(!app_scan_should_wait(true, 500));
    CHECK(!app_scan_should_wait(true, 1000));

    app_scan_pace_t p = {.last_sleep_ms = 1000};
    // Buffer low while playing: wait in slices, up to the limit, not after cancel.
    CHECK_EQ_INT(app_scan_pace_step(&p, true, 100, false, 0, 1001), APP_SCAN_WAIT_SLICE_MS);
    CHECK_EQ_INT(app_scan_pace_step(&p, true, 100, false, APP_SCAN_WAIT_MAX_MS - 1, 1001), APP_SCAN_WAIT_SLICE_MS);
    CHECK_EQ_INT(app_scan_pace_step(&p, true, 100, false, APP_SCAN_WAIT_MAX_MS, 99999), 0);  // slept already
    CHECK_EQ_INT(app_scan_pace_step(&p, true, 100, true, 0, 1001), 0);   // cancelled, slept 1 ms ago
    CHECK_EQ_INT(app_scan_pace_step(&p, true, 100, true, 0, 1005), 1);   // cancelled: still yields
    // Nothing plays: a tick every APP_SCAN_YIELD_MS, none in between, none right after a wait.
    CHECK_EQ_INT(app_scan_pace_step(&p, false, 0, false, 0, 1004), 0);
    CHECK_EQ_INT(app_scan_pace_step(&p, false, 0, false, 0, 1005), 1);
    CHECK_EQ_INT(app_scan_pace_step(&p, true, 900, false, 0, 1005), 1);
    CHECK_EQ_INT(app_scan_pace_step(&p, false, 0, false, 1, 1005), 0);
    p.last_sleep_ms = 0xFFFFFFF0u;  // clock wrap
    CHECK_EQ_INT(app_scan_pace_step(&p, false, 0, false, 0, 2), 1);
    CHECK_EQ_INT(app_scan_pace_step(&p, false, 0, false, 0, 0xFFFFFFF2u), 0);

    // A CPU-bound index build calling the throttle every ~1..5 ms (the library's PACE_MS):
    // the longest stretch without a sleep stays at APP_SCAN_YIELD_MS plus one call interval.
    p.last_sleep_ms = 0;
    uint32_t now = 0, last_sleep = 0, worst = 0, sleeps = 0;
    for (int i = 0; i < 20000; i++) {
        now += 1 + rnd() % 5;  // work between two throttle calls
        uint32_t waited = 0;
        for (;;) {
            uint32_t ms = app_scan_pace_step(&p, false, 1000, false, waited, now);
            if (!ms) break;
            if (now - last_sleep > worst) worst = now - last_sleep;
            now += ms;
            p.last_sleep_ms = last_sleep = now;
            waited += ms;
            sleeps++;
        }
    }
    CHECK(worst <= APP_SCAN_YIELD_MS + 5);
    CHECK(sleeps > 20000 / 5);
    // While the buffer is low the throttle keeps sleeping and gives up after the limit.
    p.last_sleep_ms = now;
    uint32_t waited = 0, calls = 0;
    for (uint32_t ms; (ms = app_scan_pace_step(&p, true, 10, false, waited, now)) != 0; calls++) {
        now += ms;
        p.last_sleep_ms = now;
        waited += ms;
    }
    CHECK_EQ_INT(waited, APP_SCAN_WAIT_MAX_MS);
    CHECK_EQ_INT(calls, APP_SCAN_WAIT_MAX_MS / APP_SCAN_WAIT_SLICE_MS);
}

// ------------------------------------------------------------ settings file ----
TEST(settings_load_policy) {
    // First boot of a card: write RAM. Read error before anything was read: take the partial
    // read. Read error later: keep RAM. Only a successful load or a written file allows saves.
    CHECK_EQ_INT(app_settings_load_action(APP_SET_DEFAULTS, CORE_OK), APP_SET_TAKE_FILE);
    CHECK_EQ_INT(app_settings_load_action(APP_SET_UNREAD, CORE_OK), APP_SET_TAKE_FILE);
    CHECK_EQ_INT(app_settings_load_action(APP_SET_DEFAULTS, CORE_ENOTFOUND), APP_SET_WRITE_RAM);
    CHECK_EQ_INT(app_settings_load_action(APP_SET_UNREAD, CORE_ENOTFOUND), APP_SET_WRITE_RAM);
    CHECK_EQ_INT(app_settings_load_action(APP_SET_DEFAULTS, CORE_EIO), APP_SET_TAKE_PARTIAL);
    CHECK_EQ_INT(app_settings_load_action(APP_SET_DEFAULTS, CORE_ENOMEM), APP_SET_TAKE_PARTIAL);
    CHECK_EQ_INT(app_settings_load_action(APP_SET_SYNCED, CORE_EIO), APP_SET_KEEP_RAM);
    CHECK_EQ_INT(app_settings_load_action(APP_SET_UNREAD, CORE_EIO), APP_SET_KEEP_RAM);
    CHECK_EQ_INT(app_settings_source_after(APP_SET_TAKE_FILE), APP_SET_SYNCED);
    CHECK_EQ_INT(app_settings_source_after(APP_SET_WRITE_RAM), APP_SET_SYNCED);
    CHECK_EQ_INT(app_settings_source_after(APP_SET_TAKE_PARTIAL), APP_SET_UNREAD);
    CHECK_EQ_INT(app_settings_source_after(APP_SET_KEEP_RAM), APP_SET_UNREAD);
    CHECK(app_settings_may_save(APP_SET_SYNCED));
    CHECK(!app_settings_may_save(APP_SET_UNREAD));
    CHECK(!app_settings_may_save(APP_SET_DEFAULTS));
    // Every unreadable outcome forbids saving, every readable one allows it.
    const int rcs[] = {CORE_OK, CORE_ENOTFOUND, CORE_EIO, CORE_ENOMEM, CORE_EINVAL, CORE_ECORRUPT};
    for (int src = APP_SET_DEFAULTS; src <= APP_SET_UNREAD; src++) {
        for (size_t i = 0; i < sizeof rcs / sizeof rcs[0]; i++) {
            app_set_action_t a = app_settings_load_action((app_set_source_t)src, rcs[i]);
            bool readable = rcs[i] == CORE_OK || rcs[i] == CORE_ENOTFOUND;
            CHECK_EQ_INT(app_settings_may_save(app_settings_source_after(a)), readable);
        }
    }
    // Retries: 2 s doubling to the cap, no overflow for silly attempt numbers.
    CHECK_EQ_INT(app_settings_retry_delay_ms(0), 2000);
    CHECK_EQ_INT(app_settings_retry_delay_ms(1), 4000);
    CHECK_EQ_INT(app_settings_retry_delay_ms(4), 32000);
    CHECK_EQ_INT(app_settings_retry_delay_ms(5), APP_SETTINGS_RETRY_MAX_MS);
    CHECK_EQ_INT(app_settings_retry_delay_ms(1000000), APP_SETTINGS_RETRY_MAX_MS);
}

TEST(settings_merge_edits) {
    // RAM held `base` when the file turned out unreadable; the user changed two settings since.
    // The late load keeps the file's values except for those two.
    settings_t base, now, file;
    settings_defaults(&base);
    base.brightness = 40;
    now = base;
    now.volume_db = -17.0f;
    now.lang = LANG_EN;
    settings_defaults(&file);
    file.brightness = 75;           // from the card, RAM never knew it
    file.theme = THEME_CONTRAST;
    file.lang = LANG_RU;
    CHECK_EQ_INT(app_settings_merge_edits(&file, &base, &now), 2);
    CHECK_EQ_INT(file.brightness, 75);
    CHECK_EQ_INT(file.theme, THEME_CONTRAST);
    CHECK_EQ_INT(file.lang, LANG_EN);
    CHECK_NEAR(file.volume_db, -17.0, 1e-4);
    CHECK_EQ_INT(app_settings_merge_edits(&file, &base, &base), 0);
    CHECK_EQ_INT(app_settings_merge_edits(NULL, &base, &now), 0);
}

// ------------------------------------------------------------------ paths ----
TEST(paths) {
    CHECK(app_path_below("/sdcard", "/sdcard/Music/a.flac"));
    CHECK(app_path_below("/sdcard/", "/sdcard/.player/eq/x.txt"));
    CHECK(app_path_below("/sdcard", "/sdcard/a"));
    CHECK(!app_path_below("/sdcard", "/sdcard"));
    CHECK(!app_path_below("/sdcard", "/sdcard/"));
    CHECK(!app_path_below("/sdcard", "/sdcardX/a"));
    CHECK(!app_path_below("/sdcard", "/other/a"));
    CHECK(!app_path_below("/sdcard", "/sdcard/../etc"));
    CHECK(!app_path_below("/sdcard", "/sdcard/a/../../b"));
    CHECK(!app_path_below("/sdcard", "/sdcard/./a"));
    CHECK(!app_path_below("/sdcard", "/sdcard//a"));
    CHECK(!app_path_below("/sdcard", "/sdcard/a/"));
    CHECK(app_path_below("/sdcard", "/sdcard/a..b/..c/d."));
    CHECK(!app_path_below("/sdcard", "sdcard/a"));
    CHECK(!app_path_below(NULL, "/sdcard/a"));
    CHECK(!app_path_below("/sdcard", NULL));
    char longp[CORE_PATH_MAX + 16];
    strcpy(longp, "/sdcard/");
    memset(longp + 8, 'a', CORE_PATH_MAX);
    longp[8 + CORE_PATH_MAX] = 0;
    CHECK(!app_path_below("/sdcard", longp));
}

TEST(eq_preset_names) {
    char n[DSP_PRESET_NAME_MAX];
    CHECK(app_eq_preset_name("Sennheiser HD 600.txt", n, sizeof n));
    CHECK_STR(n, "Sennheiser HD 600");
    CHECK(app_eq_preset_name("A.TXT", n, sizeof n));
    CHECK_STR(n, "A");
    CHECK(!app_eq_preset_name(".hidden.txt", n, sizeof n));
    CHECK(!app_eq_preset_name(".txt", n, sizeof n));
    CHECK(!app_eq_preset_name("preset.csv", n, sizeof n));
    CHECK(!app_eq_preset_name("txt", n, sizeof n));
    char tiny[4];
    CHECK(!app_eq_preset_name("toolong.txt", tiny, sizeof tiny));
}

TEST(utf8_complete_len) {
    CHECK_EQ_INT(app_utf8_complete_len("abc", 3), 3);
    CHECK_EQ_INT(app_utf8_complete_len(NULL, 3), 0);
    const char *ru = "\xD0\xBF\xD1\x80\xD0\xB8";  // "при"
    CHECK_EQ_INT(app_utf8_complete_len(ru, 6), 6);
    CHECK_EQ_INT(app_utf8_complete_len(ru, 5), 4);
    CHECK_EQ_INT(app_utf8_complete_len(ru, 1), 0);
    const char *emoji = "a\xF0\x9F\x8E\xB5";  // "a" + U+1F3B5
    CHECK_EQ_INT(app_utf8_complete_len(emoji, 5), 5);
    CHECK_EQ_INT(app_utf8_complete_len(emoji, 4), 1);
    CHECK_EQ_INT(app_utf8_complete_len(emoji, 3), 1);
    CHECK_EQ_INT(app_utf8_complete_len(emoji, 2), 1);
    const char *euro = "\xE2\x82\xAC";
    CHECK_EQ_INT(app_utf8_complete_len(euro, 2), 0);
    CHECK_EQ_INT(app_utf8_complete_len("\x80\x80", 2), 2);  // garbage stays
}

// ---------------------------------------------------------------- readahead ----
TEST(ra_next_read) {
    const size_t C = 16384;
    CHECK_EQ_INT(app_ra_next_read(0, C, 1 << 20, -1), C);
    CHECK_EQ_INT(app_ra_next_read(100, C, 1 << 20, -1), C - 100);  // back on the boundary
    CHECK_EQ_INT(app_ra_next_read(C, C, 1 << 20, 5), 5);           // tail of the file
    CHECK_EQ_INT(app_ra_next_read(0, C, 1000, -1), 1000);          // ring nearly full
    CHECK_EQ_INT(app_ra_next_read(0, C, 0, -1), 0);
    CHECK_EQ_INT(app_ra_next_read(0, 0, 100, -1), 0);
    CHECK_EQ_INT(app_ra_next_read(-1, C, 100, -1), 0);
    CHECK_EQ_INT(app_ra_next_read(3 * C - 1, C, 1 << 20, 1 << 30), 1);
    CHECK_EQ_INT(app_ra_next_read(0, C, 1 << 20, 0), 0);
    // Consecutive reads from an odd offset end on chunk boundaries.
    int64_t pos = 12345;
    for (int i = 0; i < 5; i++) {
        size_t n = app_ra_next_read(pos, C, 1 << 20, -1);
        pos += (int64_t)n;
        CHECK_EQ_INT(pos % (int64_t)C, 0);
    }
}

TEST(ra_ring_basic) {
    uint8_t mem[64];
    ra_ring_t r;
    ra_ring_init(&r, mem, sizeof mem, 16);
    ra_ring_reset(&r, 1000);
    CHECK_EQ_INT(ra_ring_space(&r), 64);
    CHECK_EQ_INT(ra_ring_avail(&r), 0);
    uint8_t buf[64], out[64];
    for (int i = 0; i < 64; i++) buf[i] = file_byte(1000 + i);
    ra_ring_write(&r, buf, 40);
    CHECK_EQ_INT(ra_ring_avail(&r), 40);
    CHECK_EQ_INT(ra_ring_space(&r), 24);
    CHECK_EQ_INT(ra_ring_level_permille(&r), 625);
    CHECK_EQ_INT(ra_ring_read(&r, out, 30), 30);
    CHECK(memcmp(out, buf, 30) == 0);
    // 30 read, 16 of them kept behind pos: space = 64 - (40 - 14) = 38.
    CHECK_EQ_INT(ra_ring_space(&r), 38);
    // Short backward seek inside the kept window.
    CHECK(ra_ring_seek(&r, 1000 + 20));
    CHECK_EQ_INT(ra_ring_read(&r, out, 5), 5);
    CHECK(memcmp(out, buf + 20, 5) == 0);
    CHECK(ra_ring_seek(&r, 1040));   // the end of the buffered data is valid
    CHECK(!ra_ring_seek(&r, 1041));  // not buffered
    CHECK(!ra_ring_seek(&r, 999));
    // Write more than the space: clipped, never overwrites unread data.
    CHECK(ra_ring_seek(&r, 1030));
    size_t sp = ra_ring_space(&r);
    ra_ring_write(&r, buf, 64);
    CHECK_EQ_INT(ra_ring_avail(&r), 10 + sp);
    CHECK_EQ_INT(ra_ring_space(&r), 0);
    CHECK(ra_ring_read(&r, out, 10) == 10);
    CHECK(memcmp(out, buf + 30, 10) == 0);
    ra_ring_reset(&r, -5);
    CHECK_EQ_INT(r.pos, 0);
    // back_keep is limited to half the ring.
    ra_ring_init(&r, mem, sizeof mem, 1000);
    CHECK_EQ_INT(r.back_keep, 32);
}

// Random producer/consumer/seek operations against the file model.
TEST(ra_ring_model) {
    enum { CAP = 4096, FILE_SIZE = 200000 };
    uint8_t *mem = malloc(CAP);
    uint8_t chunk[1500], out[3000];
    ra_ring_t r;
    ra_ring_init(&r, mem, CAP, 512);
    ra_ring_reset(&r, 0);
    int bad = 0;
    for (int step = 0; step < 200000 && !bad; step++) {
        uint32_t op = rnd() % 100;
        if (op < 45) {  // producer
            size_t n = rnd() % sizeof chunk + 1;
            size_t space = ra_ring_space(&r);
            if (n > space) n = space;
            if (r.fill + (int64_t)n > FILE_SIZE) n = (size_t)(FILE_SIZE - r.fill);
            for (size_t i = 0; i < n; i++) chunk[i] = file_byte(r.fill + (int64_t)i);
            ra_ring_write(&r, chunk, n);
        } else if (op < 90) {  // consumer
            size_t n = rnd() % sizeof out + 1;
            int64_t at = r.pos;
            size_t got = ra_ring_read(&r, out, n);
            for (size_t i = 0; i < got; i++)
                if (out[i] != file_byte(at + (int64_t)i)) bad = 1;
        } else if (op < 97) {  // short backward seek (a decoder re-reading a header)
            int64_t back = rnd() % 700;
            int64_t target = r.pos - back;
            bool hit = ra_ring_seek(&r, target < 0 ? 0 : target);
            if (!hit) ra_ring_reset(&r, target < 0 ? 0 : target);
        } else {  // far seek
            int64_t target = rnd() % FILE_SIZE;
            if (!ra_ring_seek(&r, target)) ra_ring_reset(&r, target);
        }
        if (r.fill - r.start > CAP || r.pos < r.start || r.pos > r.fill) bad = 2;
    }
    CHECK_EQ_INT(bad, 0);
    free(mem);
}

// ------------------------------------------------------------------ cover ----
// Direct reference: every output pixel averages its source box (same box definition).
static void ref_scale(const uint8_t *rgb, int w, int h, int side, uint16_t *out) {
    for (int oy = 0; oy < side; oy++) {
        int y0 = oy * h / side, y1 = (oy + 1) * h / side;
        if (y1 <= y0) y1 = y0 + 1;
        for (int ox = 0; ox < side; ox++) {
            int x0 = ox * w / side, x1 = (ox + 1) * w / side;
            if (x1 <= x0) x1 = x0 + 1;
            uint32_t s[3] = {0, 0, 0}, n = 0;
            for (int y = y0; y < y1; y++)
                for (int x = x0; x < x1; x++) {
                    const uint8_t *p = rgb + ((size_t)y * w + x) * 3;
                    s[0] += p[0];
                    s[1] += p[1];
                    s[2] += p[2];
                    n++;
                }
            uint32_t r = (s[0] + n / 2) / n, g = (s[1] + n / 2) / n, b = (s[2] + n / 2) / n;
            out[oy * side + ox] = (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
        }
    }
}

// Feed an image as a JPEG decoder would: MCU blocks (mcu x mcu) in raster order, clipped at
// the right and bottom edges, each block with its own tight stride.
static void feed(cover_scaler_t *s, const uint8_t *rgb, int w, int h, int mcu) {
    uint8_t *blk = malloc((size_t)mcu * mcu * 3);
    for (int by = 0; by < h; by += mcu) {
        for (int bx = 0; bx < w; bx += mcu) {
            int bw = w - bx < mcu ? w - bx : mcu, bh = h - by < mcu ? h - by : mcu;
            for (int y = 0; y < bh; y++) {
                memcpy(blk + (size_t)y * bw * 3, rgb + ((size_t)(by + y) * w + bx) * 3, (size_t)bw * 3);
            }
            cover_scaler_block(s, blk, (uint16_t)bx, (uint16_t)by, (uint16_t)bw, (uint16_t)bh);
        }
    }
    cover_scaler_finish(s);
    free(blk);
}

static bool scale_matches(int w, int h, int side, int mcu, bool random_px) {
    uint8_t *rgb = malloc((size_t)w * h * 3);
    for (int i = 0; i < w * h * 3; i++) rgb[i] = random_px ? (uint8_t)rnd() : (uint8_t)((i / 3) * 7 + i % 3 * 50);
    uint16_t *out = malloc((size_t)side * side * 2), *ref = malloc((size_t)side * side * 2);
    size_t need = cover_scaler_mem((uint16_t)w, (uint16_t)h, (uint16_t)side, (uint16_t)mcu);
    uint32_t *mem = malloc(need);
    cover_scaler_t s;
    bool ok = need && cover_scaler_init(&s, mem, need, (uint16_t)w, (uint16_t)h, (uint16_t)side, (uint16_t)mcu, out);
    if (ok) {
        feed(&s, rgb, w, h, mcu);
        ref_scale(rgb, w, h, side, ref);
        ok = memcmp(out, ref, (size_t)side * side * 2) == 0;
        if (!ok) printf("  mismatch %dx%d -> %d (mcu %d)\n", w, h, side, mcu);
    }
    free(rgb);
    free(out);
    free(ref);
    free(mem);
    return ok;
}

TEST(cover_scaler_matches_reference) {
    CHECK(scale_matches(16, 16, 16, 8, true));     // identity
    CHECK(scale_matches(32, 32, 16, 8, true));     // 2:1
    CHECK(scale_matches(500, 500, 144, 16, true)); // typical cover
    CHECK(scale_matches(100, 37, 30, 8, true));    // odd sizes, clipped MCUs
    CHECK(scale_matches(37, 100, 30, 16, true));
    CHECK(scale_matches(8, 8, 20, 8, true));       // upscale
    CHECK(scale_matches(50, 7, 20, 8, true));      // mixed: down in x, up in y
    CHECK(scale_matches(7, 50, 20, 16, true));
    CHECK(scale_matches(1, 1, 144, 8, true));
    CHECK(scale_matches(1411, 1003, 144, 16, false));
    for (int i = 0; i < 20; i++) {
        int w = 1 + (int)(rnd() % 300), h = 1 + (int)(rnd() % 300), side = 1 + (int)(rnd() % 160);
        CHECK(scale_matches(w, h, side, (rnd() & 1) ? 8 : 16, true));
    }
}

TEST(cover_scaler_colors) {
    // A uniform image keeps its color exactly; BGR input is swapped.
    enum { W = 40, H = 24, SIDE = 10 };
    static uint8_t rgb[W * H * 3];
    for (int i = 0; i < W * H; i++) {
        rgb[i * 3] = 255;
        rgb[i * 3 + 1] = 128;
        rgb[i * 3 + 2] = 0;
    }
    uint16_t out[SIDE * SIDE];
    size_t need = cover_scaler_mem(W, H, SIDE, 8);
    uint32_t *mem = malloc(need);
    cover_scaler_t s;
    CHECK(cover_scaler_init(&s, mem, need, W, H, SIDE, 8, out));
    feed(&s, rgb, W, H, 8);
    uint16_t orange = (uint16_t)((31 << 11) | (32 << 5) | 0);
    int wrong = 0;
    for (int i = 0; i < SIDE * SIDE; i++) wrong += out[i] != orange;
    CHECK_EQ_INT(wrong, 0);
    CHECK(cover_scaler_init(&s, mem, need, W, H, SIDE, 8, out));
    s.bgr = true;
    feed(&s, rgb, W, H, 8);
    uint16_t blueish = (uint16_t)((0 << 11) | (32 << 5) | 31);
    wrong = 0;
    for (int i = 0; i < SIDE * SIDE; i++) wrong += out[i] != blueish;
    CHECK_EQ_INT(wrong, 0);
    free(mem);
}

TEST(cover_scaler_limits) {
    CHECK_EQ_INT(cover_scaler_mem(0, 10, 10, 8), 0);
    CHECK_EQ_INT(cover_scaler_mem(10, 10, 0, 8), 0);
    CHECK_EQ_INT(cover_scaler_mem(COVER_MAX_SRC + 1, 10, 10, 8), 0);
    CHECK_EQ_INT(cover_scaler_mem(10, 10, COVER_MAX_SIDE + 1, 8), 0);
    CHECK_EQ_INT(cover_scaler_mem(10, 10, 10, 64), 0);
    CHECK_EQ_INT(cover_scaler_mem(4096, 4096, 1, 16), 0);  // 32-bit sums would overflow
    CHECK(cover_scaler_mem(4096, 4096, 144, 16) > 0);
    // Memory does not grow with the source height (one band of output rows).
    CHECK(cover_scaler_mem(1000, 4000, 144, 16) <= cover_scaler_mem(1000, 1000, 144, 16));
    CHECK(cover_scaler_mem(1000, 4000, 144, 16) < 64 * 1024);
    // Too little memory, NULL arguments.
    cover_scaler_t s;
    uint16_t out[16];
    uint32_t mem[16];
    CHECK(!cover_scaler_init(&s, mem, sizeof mem, 100, 100, 4, 8, out));
    CHECK(!cover_scaler_init(&s, NULL, 0, 4, 4, 4, 8, out));
    // Blocks out of order, outside the image or NULL are ignored.
    size_t need = cover_scaler_mem(16, 16, 4, 8);
    uint32_t *m = malloc(need);
    uint8_t px[16 * 8 * 3];
    memset(px, 200, sizeof px);
    CHECK(cover_scaler_init(&s, m, need, 16, 16, 4, 8, out));
    cover_scaler_block(&s, px, 0, 8, 8, 8);
    cover_scaler_block(&s, px, 0, 0, 8, 8);    // older row: dropped
    cover_scaler_block(&s, px, 16, 8, 8, 8);   // outside
    cover_scaler_block(&s, NULL, 8, 8, 8, 8);
    cover_scaler_block(&s, px, 8, 8, 16, 16);  // reaches past the right and bottom edges: clipped
    cover_scaler_finish(&s);
    CHECK_EQ_INT(out[0], 0);                    // top rows never received data: black
    CHECK(out[15] != 0);
    cover_scaler_block(NULL, px, 0, 0, 8, 8);
    cover_scaler_finish(NULL);
    free(m);
}

// ------------------------------------------------------------ cover decode ----
#define DATA(name) COVER_DATA_DIR "/" name
#define TMP(name) TEST_TMP_DIR "/" name

static uint32_t s_pool[COVER_JPEG_POOL / 4];
static uint8_t s_io[COVER_IO_BUF];

// The pattern of every test picture (gen_cover_jpegs.py).
static void cover_pattern(int x, int y, int w, int h, uint8_t *rgb) {
    rgb[0] = (uint8_t)(w > 1 ? x * 255 / (w - 1) : 0);
    rgb[1] = (uint8_t)(h > 1 ? y * 255 / (h - 1) : 0);
    int t = (x + 2 * y) % 256;
    rgb[2] = (uint8_t)(t < 128 ? 2 * t : 2 * (255 - t) + 1);
}

typedef struct {
    int stop_after;  // keep_going() calls before it says stop (-1: never)
    int reads_left;  // before_read() calls before it says stop (-1: never)
    int calls, reads;
} dec_cb_t;

static bool cb_keep_going(void *user) {
    dec_cb_t *c = (dec_cb_t *)user;
    c->calls++;
    return c->stop_after < 0 || c->calls <= c->stop_after;
}

static bool cb_before_read(void *user) {
    dec_cb_t *c = (dec_cb_t *)user;
    c->reads++;
    return c->reads_left < 0 || c->reads <= c->reads_left;
}

static long file_size(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    long n = fseek(f, 0, SEEK_END) == 0 ? ftell(f) : -1;
    fclose(f);
    return n;
}

static cover_dec_result_t decode_path(const char *path, uint64_t offset, long size, uint16_t side, uint16_t *out,
                                      cover_dec_info_t *info, dec_cb_t *cb) {
    FILE *f = fopen(path, "rb");
    if (!f) return COVER_DEC_IO;
    if (size < 0) size = file_size(path);
    dec_cb_t none = {.stop_after = -1, .reads_left = -1};
    const cover_decode_opts_t o = {
        .pool = s_pool,
        .io = s_io,
        .io_size = sizeof s_io,
        .before_read = cb_before_read,
        .keep_going = cb_keep_going,
        .user = cb ? cb : &none,
    };
    cover_dec_result_t r = cover_decode_jpeg(f, offset, (uint32_t)size, side, out, &o, info);
    fclose(f);
    return r;
}

// The test pattern as RGB888 (gray: Pillow's conversion to L).
static uint8_t *make_pattern(int w, int h, bool gray) {
    uint8_t *rgb = malloc((size_t)w * h * 3);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            uint8_t *p = rgb + ((size_t)y * w + x) * 3;
            cover_pattern(x, y, w, h, p);
            if (gray) p[0] = p[1] = p[2] = (uint8_t)((p[0] * 19595 + p[1] * 38470 + p[2] * 7471 + 0x8000) >> 16);
        }
    return rgb;
}

// Mean and largest absolute error (8-bit units, all channels) of a decoded side x side
// picture against the box-scaled pattern rgb (w x h).
static void compare_with_pattern(const uint16_t *out, const uint8_t *rgb, int w, int h, int side, double *mean,
                                 int *worst) {
    uint16_t *ref = malloc((size_t)side * side * 2);
    ref_scale(rgb, w, h, side, ref);
    double sum = 0;
    *worst = 0;
    for (int i = 0; i < side * side; i++) {
        int a[3] = {(out[i] >> 11) & 31, (out[i] >> 5) & 63, out[i] & 31};
        int b[3] = {(ref[i] >> 11) & 31, (ref[i] >> 5) & 63, ref[i] & 31};
        for (int c = 0; c < 3; c++) {
            int va = c == 1 ? (a[c] << 2 | a[c] >> 4) : (a[c] << 3 | a[c] >> 2);
            int vb = c == 1 ? (b[c] << 2 | b[c] >> 4) : (b[c] << 3 | b[c] >> 2);
            int d = abs(va - vb);
            sum += d;
            if (d > *worst) *worst = d;
        }
    }
    *mean = sum / (side * side * 3.0);
    free(ref);
}

TEST(cover_scale_choice) {
    CHECK_EQ_INT(cover_pick_scale(160, 120, 144), 0);    // smaller than the cover: no descaling
    CHECK_EQ_INT(cover_pick_scale(600, 600, 144), 2);    // 150 >= 144 > 75
    CHECK_EQ_INT(cover_pick_scale(1203, 1001, 144), 2);  // 1001 / 8 = 125 < 144
    CHECK_EQ_INT(cover_pick_scale(1301, 1250, 144), 3);
    CHECK_EQ_INT(cover_pick_scale(288, 288, 144), 1);
    CHECK_EQ_INT(cover_pick_scale(287, 288, 144), 0);
    CHECK_EQ_INT(cover_pick_scale(3000, 3000, 144), 3);
    CHECK_EQ_INT(cover_pick_scale(7000, 7000, 144), 3);  // under COVER_MAX_PIXELS
    CHECK_EQ_INT(cover_pick_scale(8000, 8000, 144), -1);
    CHECK_EQ_INT(cover_pick_scale(65535, 65535, 144), -1);
    CHECK_EQ_INT(cover_pick_scale(4000, 1100, 144), 3);  // 1/4 would IDCT 4.4 Mpx: 1/8 instead
    CHECK_EQ_INT(cover_pick_scale(10000, 100, 144), 2);  // 1/4 keeps the width under COVER_MAX_SRC
    CHECK_EQ_INT(cover_pick_scale(40000, 600, 144), -1); // still 5000 wide at 1/8
    CHECK_EQ_INT(cover_pick_scale(0, 10, 144), -1);
    CHECK_EQ_INT(cover_pick_scale(10, 10, 0), -1);
    CHECK_EQ_INT(cover_pick_scale(1, 1, 512), 0);
    // The largest scale whose output still covers side x side, within the work caps.
    int bad = 0;
    for (int i = 0; i < 20000; i++) {
        uint32_t w = 1 + rnd() % 6000, h = 1 + rnd() % 6000;
        uint16_t side = (uint16_t)(1 + rnd() % 512);
        int sc = cover_pick_scale(w, h, side);
        if (sc < 0) {
            // Pictures that fit the scaler are always decoded.
            bad += (uint64_t)w * h <= COVER_MAX_IDCT_PIXELS && w <= COVER_MAX_SRC && h <= COVER_MAX_SRC;
            continue;
        }
        uint32_t sw = w >> sc, sh = h >> sc;
        bad += sc > 3 || !sw || !sh || sw > COVER_MAX_SRC || sh > COVER_MAX_SRC;
        bad += sc < 3 && (uint64_t)w * h > COVER_MAX_IDCT_PIXELS;
        if ((uint64_t)w * h <= COVER_MAX_IDCT_PIXELS && w <= COVER_MAX_SRC && h <= COVER_MAX_SRC) {
            if (w >= side && h >= side) bad += sw < side || sh < side;  // never upscaled by the choice
            bad += sc < 3 && (w >> (sc + 1)) >= side && (h >> (sc + 1)) >= side;  // the largest one
        }
    }
    CHECK_EQ_INT(bad, 0);
}

TEST(cover_decode_layouts) {
    static const struct {
        const char *name;
        int w, h;
        bool gray;
    } pics[] = {
        {"s444_160x120.jpg", 160, 120, false},     {"s420_600x600.jpg", 600, 600, false},
        {"s422_1203x1001.jpg", 1203, 1001, false}, {"s420_rst_1301x1250.jpg", 1301, 1250, false},
        {"gray_333x217.jpg", 333, 217, true},
    };
    static const uint16_t sides[] = {144, 32, 60, 100, 200, 37};
    uint16_t *out = malloc(512 * 512 * 2);
    bool scales_seen[4] = {false, false, false, false};
    for (size_t i = 0; i < sizeof pics / sizeof pics[0]; i++) {
        uint8_t *rgb = make_pattern(pics[i].w, pics[i].h, pics[i].gray);
        for (size_t k = 0; k < sizeof sides / sizeof sides[0]; k++) {
            cover_dec_info_t info;
            dec_cb_t cb = {.stop_after = -1, .reads_left = -1};
            char path[512];
            snprintf(path, sizeof path, "%s/%s", COVER_DATA_DIR, pics[i].name);
            cover_dec_result_t r = decode_path(path, 0, -1, sides[k], out, &info, &cb);
            CHECK_EQ_INT(r, COVER_DEC_OK);
            if (r != COVER_DEC_OK) {
                printf("  %s at %u: %s\n", pics[i].name, sides[k], cover_dec_result_name(r));
                continue;
            }
            CHECK_EQ_INT(info.width, pics[i].w);
            CHECK_EQ_INT(info.height, pics[i].h);
            CHECK_EQ_INT(info.scale, cover_pick_scale((uint32_t)pics[i].w, (uint32_t)pics[i].h, sides[k]));
            if (info.scale >= 0 && info.scale <= 3) scales_seen[info.scale] = true;
            CHECK(cb.calls > 0 && cb.reads > 0);
            double mean;
            int worst;
            compare_with_pattern(out, rgb, pics[i].w, pics[i].h, sides[k], &mean, &worst);
            // At 1/8 TJpgDec takes one chroma value per MCU (16 x 16 pixels for 4:2:0), so
            // the blue stripes of the pattern blur more there.
            bool coarse = info.scale == 3 && !pics[i].gray && strncmp(pics[i].name, "s444", 4) != 0;
            double mean_max = coarse ? 12.0 : 6.0;
            int worst_max = coarse ? 110 : 64;
            CHECK(mean < mean_max);
            CHECK(worst < worst_max);
            if (mean >= mean_max || worst >= worst_max)
                printf("  %s at %u (1/%d): mean error %.2f, worst %d\n", pics[i].name, sides[k], 1 << info.scale,
                       mean, worst);
        }
        free(rgb);
    }
    for (int sc = 0; sc < 4; sc++) CHECK(scales_seen[sc]);
    free(out);
}

// The whole picture straight from TJpgDec at 1/2^scale, RGB888.
typedef struct {
    FILE *f;
    uint8_t *rgb;
    int w, h;
} raw_img_t;

static size_t raw_in(JDEC *jd, uint8_t *buf, size_t n) {
    raw_img_t *r = (raw_img_t *)jd->device;
    if (buf) return fread(buf, 1, n, r->f);
    return fseek(r->f, (long)n, SEEK_CUR) == 0 ? n : 0;
}

static int raw_out(JDEC *jd, void *bitmap, JRECT *rc) {
    raw_img_t *r = (raw_img_t *)jd->device;
    int bw = rc->right - rc->left + 1;
    if (rc->right >= r->w || rc->bottom >= r->h) return 0;
    for (int y = rc->top; y <= rc->bottom; y++) {
        memcpy(r->rgb + ((size_t)y * r->w + rc->left) * 3, (const uint8_t *)bitmap + (size_t)(y - rc->top) * bw * 3,
               (size_t)bw * 3);
    }
    return 1;
}

static uint8_t *raw_decode(const char *path, int scale, int *w, int *h) {
    raw_img_t r;
    memset(&r, 0, sizeof r);
    r.f = fopen(path, "rb");
    if (!r.f) return NULL;
    JDEC jd;
    bool ok = jd_prepare(&jd, raw_in, s_pool, sizeof s_pool, &r) == JDR_OK;
    if (ok) {
        r.w = jd.width >> scale;
        r.h = jd.height >> scale;
        r.rgb = calloc((size_t)r.w * r.h, 3);
        ok = r.rgb && jd_decomp(&jd, raw_out, (uint8_t)scale) == JDR_OK;
    }
    fclose(r.f);
    if (!ok) {
        free(r.rgb);
        return NULL;
    }
    *w = r.w;
    *h = r.h;
    return r.rgb;
}

static int luma(const uint8_t *p) { return (p[0] * 299 + p[1] * 587 + p[2] * 114 + 500) / 1000; }

TEST(tjpgd_descaling) {
    // 1/2 and 1/4 average the 2 x 2 and 4 x 4 squares of the full decode (rounded down) and
    // must match it exactly. 1/8 uses the DC value of each 8 x 8 block instead of the IDCT:
    // its luma is the block average up to rounding.
    static const char *const names[] = {"s444_160x120.jpg", "s420_600x600.jpg", "s422_1203x1001.jpg",
                                        "s420_rst_1301x1250.jpg", "gray_333x217.jpg"};
    for (size_t k = 0; k < sizeof names / sizeof names[0]; k++) {
        char path[512];
        snprintf(path, sizeof path, "%s/%s", COVER_DATA_DIR, names[k]);
        int fw = 0, fh = 0;
        uint8_t *full = raw_decode(path, 0, &fw, &fh);
        CHECK(full != NULL);
        if (!full) continue;
        for (int sc = 1; sc <= 3; sc++) {
            int sw = 0, sh = 0;
            uint8_t *small = raw_decode(path, sc, &sw, &sh);
            CHECK(small != NULL);
            if (!small) continue;
            CHECK_EQ_INT(sw, fw >> sc);
            CHECK_EQ_INT(sh, fh >> sc);
            int n = 1 << sc, mismatches = 0;
            double luma_err = 0;
            for (int y = 0; y < sh; y++) {
                for (int x = 0; x < sw; x++) {
                    uint32_t sum[3] = {0, 0, 0};
                    for (int yy = 0; yy < n; yy++) {
                        const uint8_t *row = full + ((size_t)(y * n + yy) * fw + (size_t)x * n) * 3;
                        for (int xx = 0; xx < n * 3; xx++) sum[xx % 3] += row[xx];
                    }
                    const uint8_t *p = small + ((size_t)y * sw + x) * 3;
                    uint8_t avg[3];
                    for (int c = 0; c < 3; c++) {
                        avg[c] = (uint8_t)(sc < 3 ? sum[c] >> (2 * sc) : (sum[c] + 32) / 64);
                        if (sc < 3) mismatches += p[c] != avg[c];
                    }
                    luma_err += abs(luma(p) - luma(avg));
                }
            }
            luma_err /= (double)sw * sh;
            CHECK_EQ_INT(mismatches, 0);
            CHECK(luma_err < 2.0);
            if (mismatches || luma_err >= 2.0)
                printf("  %s 1/%d: %d mismatches, luma error %.2f\n", names[k], n, mismatches, luma_err);
            free(small);
        }
        free(full);
    }
}

static bool write_bytes(const char *path, const uint8_t *data, size_t n) {
    FILE *f = fopen(path, "wb");
    if (!f) return false;
    bool ok = fwrite(data, 1, n, f) == n;
    return fclose(f) == 0 && ok;
}

static uint8_t *read_all(const char *path, size_t *n) {
    long sz = file_size(path);
    FILE *f = fopen(path, "rb");
    if (sz <= 0 || !f) {
        if (f) fclose(f);
        return NULL;
    }
    uint8_t *b = malloc((size_t)sz);
    *n = fread(b, 1, (size_t)sz, f);
    fclose(f);
    return b;
}

TEST(cover_decode_embedded_and_refused) {
    uint16_t *a = malloc(144 * 144 * 2), *b = malloc(144 * 144 * 2);
    cover_dec_info_t info;
    // A picture inside a bigger file (an embedded cover) decodes exactly like the file.
    size_t n = 0;
    uint8_t *jpg = read_all(DATA("s420_600x600.jpg"), &n);
    CHECK(jpg != NULL);
    if (!jpg) return;
    uint8_t *track = malloc(n + 2000);
    for (size_t i = 0; i < n + 2000; i++) track[i] = (uint8_t)rnd();
    memcpy(track + 777, jpg, n);
    CHECK(write_bytes(TMP("cover_track.bin"), track, n + 2000));
    CHECK_EQ_INT(decode_path(DATA("s420_600x600.jpg"), 0, -1, 144, a, &info, NULL), COVER_DEC_OK);
    CHECK_EQ_INT(decode_path(TMP("cover_track.bin"), 777, (long)n, 144, b, &info, NULL), COVER_DEC_OK);
    CHECK(memcmp(a, b, 144 * 144 * 2) == 0);
    // The reader never goes past offset + size: cut short, the picture is corrupt.
    CHECK_EQ_INT(decode_path(TMP("cover_track.bin"), 777, (long)(n * 6 / 10), 144, b, &info, NULL), COVER_DEC_CORRUPT);
    CHECK_EQ_INT(decode_path(TMP("cover_track.bin"), 778, (long)n, 144, b, &info, NULL), COVER_DEC_NOT_JPEG);
    CHECK_EQ_INT(decode_path(TMP("cover_track.bin"), 777, 3, 144, b, &info, NULL), COVER_DEC_NOT_JPEG);
    CHECK_EQ_INT(decode_path(TMP("cover_track.bin"), 777, COVER_MAX_JPEG_BYTES + 1L, 144, b, &info, NULL),
                 COVER_DEC_TOO_LARGE);
    CHECK_EQ_INT(decode_path(TMP("cover_track.bin"), 777, (long)n, 0, b, &info, NULL), COVER_DEC_BAD_ARGS);
    CHECK_EQ_INT(decode_path(TMP("cover_track.bin"), 777, (long)n, COVER_MAX_SIDE + 1, b, &info, NULL),
                 COVER_DEC_BAD_ARGS);
    // Formats TJpgDec does not take, and not a JPEG at all.
    CHECK_EQ_INT(decode_path(DATA("prog_300x300.jpg"), 0, -1, 144, b, &info, NULL), COVER_DEC_UNSUPPORTED);
    CHECK_EQ_INT(decode_path(DATA("cmyk_64x64.jpg"), 0, -1, 144, b, &info, NULL), COVER_DEC_UNSUPPORTED);
    CHECK_EQ_INT(decode_path(DATA("png_40x30.png"), 0, -1, 144, b, &info, NULL), COVER_DEC_NOT_JPEG);
    // A header that claims a huge picture is refused before any decoding; a zero size is corrupt.
    uint8_t *big = malloc(n);
    memcpy(big, jpg, n);
    size_t sof = 0;
    for (size_t i = 2; i + 9 < n; i++) {
        if (big[i] == 0xFF && big[i + 1] == 0xC0) {
            sof = i;
            break;
        }
    }
    CHECK(sof > 0);
    big[sof + 5] = big[sof + 7] = 0xEA;  // 60000 x 60000
    big[sof + 6] = big[sof + 8] = 0x60;
    CHECK(write_bytes(TMP("cover_big.jpg"), big, n));
    dec_cb_t cb = {.stop_after = -1, .reads_left = -1};
    CHECK_EQ_INT(decode_path(TMP("cover_big.jpg"), 0, -1, 144, b, &info, &cb), COVER_DEC_TOO_LARGE);
    CHECK_EQ_INT(info.width, 60000);
    CHECK_EQ_INT(cb.calls, 0);
    big[sof + 5] = big[sof + 6] = 0;
    CHECK(write_bytes(TMP("cover_big.jpg"), big, n));
    CHECK_EQ_INT(decode_path(TMP("cover_big.jpg"), 0, -1, 144, b, &info, NULL), COVER_DEC_CORRUPT);
    // The callbacks stop a decode.
    dec_cb_t stop = {.stop_after = 10, .reads_left = -1};
    CHECK_EQ_INT(decode_path(DATA("s420_600x600.jpg"), 0, -1, 144, b, &info, &stop), COVER_DEC_ABORTED);
    CHECK_EQ_INT(stop.calls, 11);
    dec_cb_t noread = {.stop_after = -1, .reads_left = 1};
    CHECK_EQ_INT(decode_path(DATA("s420_600x600.jpg"), 0, -1, 144, b, &info, &noread), COVER_DEC_ABORTED);
    dec_cb_t first = {.stop_after = -1, .reads_left = 0};
    CHECK_EQ_INT(decode_path(DATA("s420_600x600.jpg"), 0, -1, 144, b, &info, &first), COVER_DEC_ABORTED);
    remove(TMP("cover_track.bin"));
    remove(TMP("cover_big.jpg"));
    free(big);
    free(track);
    free(jpg);
    free(a);
    free(b);
}

TEST(cover_decode_corrupt_data) {
    // Random damage anywhere in the file (headers, tables, scan data, markers) and random
    // truncation: every decode ends with a result, none crashes or hangs.
    static const char *const names[] = {"s420_600x600.jpg", "s444_160x120.jpg", "gray_333x217.jpg",
                                        "s420_rst_1301x1250.jpg"};
    uint16_t *out = malloc(144 * 144 * 2);
    int results[COVER_DEC_BAD_ARGS + 1] = {0}, bad = 0;
    for (size_t k = 0; k < sizeof names / sizeof names[0]; k++) {
        char path[512];
        snprintf(path, sizeof path, "%s/%s", COVER_DATA_DIR, names[k]);
        size_t n = 0;
        uint8_t *orig = read_all(path, &n);
        CHECK(orig != NULL);
        if (!orig) continue;
        uint8_t *buf = malloc(n);
        static const int rounds_of[] = {40, 100, 80, 6};
        int rounds = rounds_of[k];
        for (int it = 0; it < rounds; it++) {
            memcpy(buf, orig, n);
            size_t len = n;
            int hits = 1 + (int)(rnd() % 8);
            for (int j = 0; j < hits; j++) {
                size_t pos = rnd() % n;
                if (it % 3 == 0) pos = 2 + rnd() % (n < 700 ? n - 2 : 700);  // the headers
                buf[pos] = (it % 5 == 0) ? 0xFF : (uint8_t)rnd();
            }
            if (it % 4 == 1) len = 3 + rnd() % (n - 3);
            CHECK(write_bytes(TMP("cover_fuzz.jpg"), buf, len));
            cover_dec_info_t info;
            uint16_t side = (it & 1) ? 144 : 40;  // the IDCT path and the DC-only 1/8 path
            cover_dec_result_t r = decode_path(TMP("cover_fuzz.jpg"), 0, -1, side, out, &info, NULL);
            if ((int)r < 0 || r > COVER_DEC_BAD_ARGS || r == COVER_DEC_BAD_ARGS || r == COVER_DEC_ABORTED) {
                bad++;
            } else {
                results[r]++;
            }
        }
        free(buf);
        free(orig);
    }
    CHECK_EQ_INT(bad, 0);
    CHECK(results[COVER_DEC_CORRUPT] + results[COVER_DEC_UNSUPPORTED] > 0);
    remove(TMP("cover_fuzz.jpg"));
    free(out);
}

// --------------------------------------------------------------- cover caches ----
static cover_req_t req(const char *path, uint64_t off, uint32_t size, uint16_t side) {
    cover_req_t r;
    memset(&r, 0, sizeof r);
    CHECK(cover_req_set(&r, path, off, size, side));
    return r;
}

TEST(cover_lru) {
    CHECK_EQ_INT(cover_lru_cap_for(144, 192 * 1024), 4);
    CHECK_EQ_INT(cover_lru_cap_for(200, 192 * 1024), 2);
    CHECK_EQ_INT(cover_lru_cap_for(512, 192 * 1024), 1);
    CHECK_EQ_INT(cover_lru_cap_for(0, 192 * 1024), 1);
    cover_req_t r;
    CHECK(!cover_req_set(&r, "", 0, 0, 144));
    char longp[CORE_PATH_MAX + 8];
    memset(longp, 'a', sizeof longp - 1);
    longp[sizeof longp - 1] = 0;
    CHECK(!cover_req_set(&r, longp, 0, 0, 144));

    cover_lru_t l;
    cover_lru_init(&l, 3);
    enum { SIDE = 4, PX = SIDE * SIDE };
    uint16_t bufs[6][PX];
    cover_req_t a = req("/sdcard/A/01.flac", 100, 5000, SIDE), b = req("/sdcard/B/01.flac", 0, 0, SIDE),
                c = req("/sdcard/C/01.mp3", 64, 9000, SIDE), d = req("/sdcard/D/01.flac", 100, 5000, SIDE);
    CHECK(cover_lru_get(&l, &a) == NULL);
    uint16_t *px;
    size_t bytes;
    cover_req_t *reqs[] = {&a, &b, &c};
    for (int i = 0; i < 3; i++) {
        for (int k = 0; k < PX; k++) bufs[i][k] = (uint16_t)(i * 100 + k);
        px = bufs[i];
        bytes = sizeof bufs[i];
        cover_lru_put(&l, reqs[i], true, &px, &bytes);
        CHECK(px == NULL);  // empty slots held no buffer
        CHECK_EQ_INT(bytes, 0);
    }
    const cover_lru_entry_t *e = cover_lru_get(&l, &b);
    CHECK(e && e->ok && e->px == bufs[1] && e->px[3] == 103);
    // Same path, other offset or side: another picture.
    cover_req_t a2 = req("/sdcard/A/01.flac", 101, 5000, SIDE), a3 = req("/sdcard/A/01.flac", 100, 5000, SIDE + 1);
    CHECK(cover_lru_get(&l, &a2) == NULL);
    CHECK(cover_lru_get(&l, &a3) == NULL);
    CHECK(cover_lru_get(&l, &c) != NULL);
    // Full: d replaces the least recently used (a); its buffer comes back for reuse.
    px = bufs[3];
    bytes = sizeof bufs[3];
    cover_lru_put(&l, &d, true, &px, &bytes);
    CHECK(px == bufs[0]);
    CHECK_EQ_INT(bytes, sizeof bufs[0]);
    CHECK(cover_lru_get(&l, &a) == NULL);
    CHECK(cover_lru_get(&l, &d) != NULL && cover_lru_get(&l, &d)->px == bufs[3]);
    // A negative entry keeps the slot's buffer and the caller's.
    px = bufs[4];
    cover_lru_put(&l, &a, false, &px, &bytes);
    CHECK(px == bufs[4]);
    e = cover_lru_get(&l, &a);
    CHECK(e && !e->ok);
    // Storing a picture for an entry replaces it in place (no second entry).
    px = bufs[5];
    bytes = sizeof bufs[5];
    cover_lru_put(&l, &a, true, &px, &bytes);
    e = cover_lru_get(&l, &a);
    CHECK(e && e->ok && e->px == bufs[5]);
    int found = 0;
    for (uint32_t i = 0; i < l.cap; i++) found += l.e[i].used && cover_req_equal(&l.e[i].req, &a);
    CHECK_EQ_INT(found, 1);
    // Invalidate forgets everything; the buffers stay for the next pictures.
    cover_lru_invalidate(&l);
    CHECK(cover_lru_get(&l, &a) == NULL && cover_lru_get(&l, &d) == NULL);
    int held = 0;
    for (uint32_t i = 0; i < COVER_LRU_MAX; i++) held += cover_lru_take_buffer(&l, i) != NULL;
    CHECK_EQ_INT(held, 3);
    CHECK(cover_lru_take_buffer(&l, COVER_LRU_MAX) == NULL);
}

static int s_pace_calls, s_pace_stop_at;
static bool pace_cb(void *user, bool write) {
    (void)user;
    (void)write;
    return ++s_pace_calls != s_pace_stop_at;
}

TEST(cover_card_cache) {
    char key[COVER_KEY_MAX + 1], key2[COVER_KEY_MAX + 1], file[512], tmp[512];
    cover_src_t src = {.path = "/sdcard/Музыка/A/01.flac", .offset = 1234, .size = 56789, .mtime = 1700000000,
                       .side = 144};
    size_t klen = cover_src_key(&src, key, sizeof key);
    CHECK(klen > 0 && klen == strlen(key));
    CHECK(strstr(key, "\n1234 56789 1700000000 144") != NULL);
    src.mtime = 1700000002;  // the file was replaced: another key
    CHECK(cover_src_key(&src, key2, sizeof key2) > 0 && strcmp(key, key2) != 0);
    CHECK_EQ_INT(cover_src_key(&src, key2, 10), 0);
    CHECK(cover_cache_file("/sdcard/.player/covers", key, false, file, sizeof file));
    CHECK_EQ_INT(strlen(file), strlen("/sdcard/.player/covers/") + 12);
    CHECK(strcmp(file + strlen(file) - 4, ".bin") == 0);
    CHECK(cover_cache_file("/x", key, true, tmp, sizeof tmp) && strcmp(tmp + strlen(tmp) - 4, ".tmp") == 0);
    CHECK(!cover_cache_file("/sdcard/.player/covers", key, false, file, 20));

    // Round trip in the build folder; any mismatch or damage reads as a miss.
    enum { SIDE = 70 };  // 9800 bytes of pixels: three 4 KiB chunks
    uint16_t px[SIDE * SIDE], back[SIDE * SIDE];
    for (int i = 0; i < SIDE * SIDE; i++) px[i] = (uint16_t)rnd();
    CHECK(cover_cache_file(TEST_TMP_DIR, key, false, file, sizeof file));
    CHECK(cover_cache_file(TEST_TMP_DIR, key, true, tmp, sizeof tmp));
    remove(file);
    CHECK(!cover_cache_load(file, key, SIDE, back, NULL, NULL));
    CHECK_EQ_INT(cover_cache_store(file, key, SIDE, px, NULL, NULL), CORE_OK);
    CHECK(file_size(tmp) < 0);
    memset(back, 0, sizeof back);
    CHECK(cover_cache_load(file, key, SIDE, back, NULL, NULL));
    CHECK(memcmp(px, back, sizeof px) == 0);
    CHECK(!cover_cache_load(file, key2, SIDE, back, NULL, NULL));  // another picture
    CHECK(!cover_cache_load(file, key, SIDE + 1, back, NULL, NULL));
    // Damage: a pixel, the key, a truncated and an extended file.
    size_t n = 0;
    uint8_t *raw = read_all(file, &n);
    CHECK(raw && n == COVER_FILE_HEADER + klen + sizeof px);
    if (raw) {
        size_t spots[] = {n - 1, COVER_FILE_HEADER + 3, 13, 5};
        for (size_t i = 0; i < sizeof spots / sizeof spots[0]; i++) {
            raw[spots[i]] ^= 0x10;
            CHECK(write_bytes(file, raw, n));
            CHECK(!cover_cache_load(file, key, SIDE, back, NULL, NULL));
            raw[spots[i]] ^= 0x10;
        }
        CHECK(write_bytes(file, raw, n - 1));
        CHECK(!cover_cache_load(file, key, SIDE, back, NULL, NULL));
        uint8_t *longer = malloc(n + 1);
        memcpy(longer, raw, n);
        longer[n] = 0;
        CHECK(write_bytes(file, longer, n + 1));
        CHECK(!cover_cache_load(file, key, SIDE, back, NULL, NULL));
        free(longer);
        CHECK(write_bytes(file, raw, n));
        CHECK(cover_cache_load(file, key, SIDE, back, NULL, NULL));
        free(raw);
    }
    // Storing over an invalid file replaces it.
    CHECK(write_bytes(file, (const uint8_t *)"junk", 4));
    CHECK_EQ_INT(cover_cache_store(file, key, SIDE, px, NULL, NULL), CORE_OK);
    CHECK(cover_cache_load(file, key, SIDE, back, NULL, NULL));
    // Pacing: the write is given up at any point and leaves no file behind; the load too.
    remove(file);
    for (int stop = 1; stop <= 4; stop++) {
        s_pace_calls = 0;
        s_pace_stop_at = stop;
        CHECK_EQ_INT(cover_cache_store(file, key, SIDE, px, pace_cb, NULL), CORE_EAGAIN);
        CHECK(file_size(file) < 0);
        CHECK(file_size(tmp) < 0);
    }
    s_pace_calls = 0;
    s_pace_stop_at = -1;
    CHECK_EQ_INT(cover_cache_store(file, key, SIDE, px, pace_cb, NULL), CORE_OK);
    CHECK_EQ_INT(s_pace_calls, 4);
    s_pace_calls = 0;
    s_pace_stop_at = 2;
    CHECK(!cover_cache_load(file, key, SIDE, back, pace_cb, NULL));
    s_pace_stop_at = -1;
    CHECK(cover_cache_load(file, key, SIDE, back, pace_cb, NULL));
    CHECK_EQ_INT(cover_cache_store("/no/such/dir/x.bin", key, SIDE, px, NULL, NULL), CORE_EIO);
    CHECK_EQ_INT(cover_cache_store(TMP("x.jpg"), key, SIDE, px, NULL, NULL), CORE_EINVAL);
    remove(file);
}

TEST_MAIN(RUN(version_board_tag) RUN(version_tag_matches) RUN(boot_action) RUN(image_check)
              RUN(dsp_config_from_settings) RUN(settings_load_policy) RUN(settings_merge_edits) RUN(battery_policy)
                  RUN(auto_off) RUN(auto_off_hold) RUN(cpu_boost) RUN(scan_pacing) RUN(paths)
                      RUN(eq_preset_names) RUN(utf8_complete_len) RUN(ra_next_read) RUN(ra_ring_basic)
                          RUN(ra_ring_model) RUN(cover_scaler_matches_reference) RUN(cover_scaler_colors)
                              RUN(cover_scaler_limits) RUN(cover_scale_choice) RUN(tjpgd_descaling)
                                  RUN(cover_decode_layouts)
                                  RUN(cover_decode_embedded_and_refused) RUN(cover_decode_corrupt_data)
                                      RUN(cover_lru) RUN(cover_card_cache))
