// SPDX-License-Identifier: Apache-2.0
// Host tests for the portable parts of the app component: version tags and image header
// checks, DSP configuration, power policies, scan pacing, path checks, UTF-8 truncation,
// readahead chunk alignment and ring buffer (against a reference model), album-art scaler
// (against a direct box-filter reference).
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app_logic.h"
#include "core/settings.h"
#include "cover_scale.h"
#include "ra_ring.h"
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

TEST_MAIN(RUN(version_board_tag) RUN(version_tag_matches) RUN(boot_action) RUN(image_check)
              RUN(dsp_config_from_settings) RUN(battery_policy) RUN(auto_off) RUN(auto_off_hold) RUN(cpu_boost)
                  RUN(scan_pacing) RUN(paths)
                  RUN(eq_preset_names) RUN(utf8_complete_len) RUN(ra_next_read) RUN(ra_ring_basic)
                      RUN(ra_ring_model) RUN(cover_scaler_matches_reference) RUN(cover_scaler_colors)
                          RUN(cover_scaler_limits))
