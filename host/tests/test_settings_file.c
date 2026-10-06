// SPDX-License-Identifier: Apache-2.0
// settings.ini: defaults, round trip, unknown keys, garbage, atomic save, key API.
#include <stdlib.h>

#include "core/settings.h"
#include "test.h"

static bool file_exists(const char *path) {
    FILE *f = fopen(path, "rb");
    if (f) fclose(f);
    return f != NULL;
}

static void write_file(const char *path, const char *data, size_t len) {
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fwrite(data, 1, len, f);
    fclose(f);
}

static char *read_file(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    static char buf[16384];
    const size_t n = fread(buf, 1, sizeof buf - 1, f);
    buf[n] = 0;
    fclose(f);
    return buf;
}

static void cleanup(const char *path) {
    char tmp[300];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    remove(path);
    remove(tmp);
}

static void get(const settings_t *s, const char *key, char *out) {
    out[0] = 0;
    CHECK_EQ_INT(settings_get_string(s, key, out, 256), CORE_OK);
}

TEST(defaults) {
    settings_t s;
    settings_defaults(&s);
    CHECK_EQ_INT(s.mode, OUTPUT_MODE_WIRED);
    CHECK(s.volume_db == -20.0f && s.volume_max_db == -6.0f && s.volume_start_max_db == -20.0f);
    CHECK(s.gapless && s.resume_on_start && !s.shuffle && s.repeat == REPEAT_OFF);
    CHECK(s.dsp.rg_mode == RG_OFF && !s.dsp.crossfeed_enabled && !s.dsp.eq_enabled);
    CHECK_STR(s.dsp.eq.name, "Flat");
    CHECK_EQ_INT(s.brightness, 60);
    CHECK(s.auto_brightness);
    CHECK_EQ_INT(s.screen_timeout_s, 15);
    CHECK_EQ_INT(s.theme, THEME_DARK);
    CHECK_EQ_INT(s.lang, LANG_RU);
    CHECK(s.bt_sbc_xq && s.bt_auto_reconnect && s.wifi_ap_mode);
    CHECK_STR(s.device_name, "player");
    CHECK_EQ_INT(s.sleep_timer_default_min, 30);
    CHECK_EQ_INT(s.auto_off_min, 20);
    CHECK(s.scrobble_log);
    CHECK(!s.first_boot_done);
    CHECK(s.version >= 1);
    char v[256];
    get(&s, "volume_db", v);
    CHECK_STR(v, "-20.0");
    get(&s, "mode", v);
    CHECK_STR(v, "wired");
    get(&s, "dsp.crossfeed_level_db", v);
    CHECK_STR(v, "4.5");
    get(&s, "dsp.eq.band1", v);
    CHECK_STR(v, "");
}

static void fill_custom(settings_t *s) {
    settings_defaults(s);
    s->mode = OUTPUT_MODE_BLUETOOTH;
    s->volume_db = -33.5f;
    s->volume_max_db = -3.0f;
    s->shuffle = true;
    s->repeat = REPEAT_ONE;
    s->dsp.eq_enabled = true;
    core_strlcpy(s->dsp.eq.name, "Sennheiser HD 600", sizeof s->dsp.eq.name);
    s->dsp.eq.preamp_db = -6.2f;
    s->dsp.eq.band_count = 3;
    s->dsp.eq.bands[0] = (peq_band_t){PEQ_LOW_SHELF, 105.0f, 5.5f, 0.7f, true};
    s->dsp.eq.bands[1] = (peq_band_t){PEQ_PEAK, 2878.0f, -2.4f, 2.15f, false};
    s->dsp.eq.bands[2] = (peq_band_t){PEQ_HIGH_PASS, 20.0f, 0.0f, 0.5f, true};
    s->dsp.rg_mode = RG_AUTO;
    s->dsp.rg_preamp_db = 3.0f;
    s->dsp.crossfeed_enabled = true;
    s->dsp.crossfeed_fcut_hz = 650;
    s->dsp.crossfeed_level_db = 9.5f;
    s->dsp.out_bits = 16;
    core_strlcpy(s->eq_preset_file, "/sdcard/.player/eq/HD 600.txt", sizeof s->eq_preset_file);
    core_strlcpy(s->bt_last_device, "a0:b1:c2:d3:e4:f5", sizeof s->bt_last_device);
    core_strlcpy(s->bt_last_name, "  WH-1000XM4 \"blue\"  ", sizeof s->bt_last_name);
    core_strlcpy(s->wifi_ssid, "Дом 5G", sizeof s->wifi_ssid);
    core_strlcpy(s->wifi_pass, "p#ss = w0rd;", sizeof s->wifi_pass);
    s->wifi_ap_mode = false;
    core_strlcpy(s->device_name, "my-player", sizeof s->device_name);
    s->brightness = 100;
    s->auto_brightness = false;
    s->screen_timeout_s = 0;
    s->theme = THEME_CONTRAST;
    s->lang = LANG_EN;
    s->wheel_reverse = true;
    s->wheel_role = WHEEL_ROLE_SEEK;
    s->hold_allows_volume = true;
    s->headset_buttons = false;
    s->sleep_timer_default_min = 45;
    s->auto_off_min = 0;
    s->scrobble_log = false;
    s->library_ignore_articles = true;
    s->first_boot_done = true;
}

static bool same_by_keys(const settings_t *a, const settings_t *b) {
    bool same = true;
    for (uint32_t i = 0; settings_key_at(i); i++) {
        char va[256], vb[256];
        settings_get_string(a, settings_key_at(i), va, sizeof va);
        settings_get_string(b, settings_key_at(i), vb, sizeof vb);
        if (strcmp(va, vb) != 0) {
            printf("  %s: \"%s\" vs \"%s\"\n", settings_key_at(i), va, vb);
            same = false;
        }
    }
    return same;
}

TEST(save_load_round_trip) {
    const char *path = "test_settings_rt.ini";
    cleanup(path);
    settings_t s, t;
    fill_custom(&s);
    CHECK_EQ_INT(settings_save(&s, path), CORE_OK);
    CHECK(file_exists(path));
    CHECK(!file_exists("test_settings_rt.ini.tmp"));
    CHECK_EQ_INT(settings_load(&t, path), CORE_OK);
    CHECK(same_by_keys(&s, &t));
    // Field-level checks for the tricky ones.
    CHECK_STR(t.bt_last_name, "  WH-1000XM4 \"blue\"  ");
    CHECK_STR(t.wifi_pass, "p#ss = w0rd;");
    CHECK_STR(t.wifi_ssid, "Дом 5G");
    CHECK_STR(t.dsp.eq.name, "Sennheiser HD 600");
    CHECK_EQ_INT(t.dsp.eq.band_count, 3);
    CHECK(t.dsp.eq.bands[0].type == PEQ_LOW_SHELF && t.dsp.eq.bands[0].freq_hz == 105.0f &&
          t.dsp.eq.bands[0].gain_db == 5.5f && t.dsp.eq.bands[0].q == 0.7f && t.dsp.eq.bands[0].enabled);
    CHECK(!t.dsp.eq.bands[1].enabled && t.dsp.eq.bands[1].q == 2.15f);
    CHECK(t.dsp.eq.bands[2].type == PEQ_HIGH_PASS && t.dsp.eq.bands[2].q == 0.5f);
    CHECK(t.dsp.eq.preamp_db == -6.2f && t.volume_db == -33.5f);
    CHECK_EQ_INT(t.dsp.out_bits, 16);
    CHECK_EQ_INT(t.dsp.crossfeed_fcut_hz, 650);
    CHECK_EQ_INT(t.theme, THEME_CONTRAST);
    CHECK(t.first_boot_done && t.hold_allows_volume && !t.headset_buttons);
    // The file is readable text with the AutoEQ band syntax.
    const char *text = read_file(path);
    CHECK(text && strstr(text, "dsp.eq.band1 = ON LSC Fc 105 Hz Gain 5.5 dB Q 0.70\n"));
    CHECK(text && strstr(text, "mode = bluetooth\n"));
    CHECK(text && strstr(text, "bt_last_name = \"  WH-1000XM4 \"blue\"  \"\n"));
    CHECK(text && !strstr(text, "dsp.eq.band4"));
    // Saving the loaded settings again gives the same file.
    char first[16384];
    core_strlcpy(first, text ? text : "", sizeof first);
    CHECK_EQ_INT(settings_save(&t, path), CORE_OK);
    CHECK_STR(read_file(path), first);
    cleanup(path);
}

TEST(unknown_keys_preserved) {
    const char *path = "test_settings_unknown.ini";
    cleanup(path);
    const char *old =
        "# written by a newer firmware\n"
        "version = 7\n"
        "brightness = 42\n"
        "future.feature = 42\n"
        "zzz = hello world  \n"
        "dsp.eq.band11 = ON PK Fc 1000 Hz Gain 1.0 dB Q 1.00\n"
        "theme = light\n";
    write_file(path, old, strlen(old));
    settings_t s;
    CHECK_EQ_INT(settings_load(&s, path), CORE_OK);
    CHECK_EQ_INT(s.brightness, 42);
    CHECK_EQ_INT(s.theme, THEME_LIGHT);
    CHECK_EQ_INT(s.version, 7);  // the caller can see the file came from a newer format
    s.brightness = 77;
    CHECK_EQ_INT(settings_save(&s, path), CORE_OK);
    const char *text = read_file(path);
    CHECK(text && strstr(text, "future.feature = 42\n"));
    CHECK(text && strstr(text, "zzz = hello world\n"));
    CHECK(text && strstr(text, "dsp.eq.band11 = ON PK Fc 1000 Hz Gain 1.0 dB Q 1.00\n"));
    CHECK(text && strstr(text, "brightness = 77\n"));
    CHECK(text && !strstr(text, "brightness = 42"));
    CHECK(text && strstr(text, "version = 1\n"));  // this firmware's format
    // Kept once, not duplicated by repeated saves.
    CHECK_EQ_INT(settings_load(&s, path), CORE_OK);
    CHECK_EQ_INT(settings_save(&s, path), CORE_OK);
    CHECK_EQ_INT(settings_save(&s, path), CORE_OK);
    text = read_file(path);
    const char *first = text ? strstr(text, "future.feature") : NULL;
    CHECK(first && !strstr(first + 1, "future.feature"));
    cleanup(path);
}

TEST(garbage_tolerance) {
    const char *path = "test_settings_garbage.ini";
    cleanup(path);
    static char data[8192];
    size_t n = 0;
#define ADD(str)                                                                                                     \
    do {                                                                                                             \
        memcpy(data + n, str, sizeof(str) - 1);                                                                      \
        n += sizeof(str) - 1;                                                                                        \
    } while (0)
    ADD("\xEF\xBB\xBF# comment\r\n");
    ADD("[section]\r\n");
    ADD("brightness = 80\r\n");
    ADD("this line has no equals sign\r\n");
    ADD("= value without key\r\n");
    ADD("bad key! = 5\r\n");
    ADD("mode = spaceship\r\n");          // invalid enum: default stays
    ADD("volume_db = 5\r\n");             // out of range: clamped to 0
    ADD("volume_max_db = -12 dB\r\n");    // unit tolerated
    ADD("screen_timeout_s = abc\r\n");    // invalid number
    ADD("gapless=off\r\n");               // no spaces
    ADD("   theme   =   LIGHT   \r\n");   // spaces and case
    ADD("lang = en\n");
    ADD("lang = ru\n");                   // last one wins
    ADD("dsp.out_bits = 20\n");           // unsupported
    ADD("device_name = bad name!\n");     // invalid hostname
    ADD("bt_last_device = AA-BB-CC-DD-EE-FF\n");
    ADD("dsp.eq.band2 = ON PK Fc 1000 Hz Gain -3.0 dB Q 1.41\n");  // band1 missing
    ADD("dsp.eq.band5 = total nonsense\n");
    ADD("\x01\x02\x03\xff\xfe binary junk \x7f\n");
    memcpy(data + n, "wifi_ssid = a\0b\n", 16);  // NUL byte inside a line
    n += 16;
    for (int i = 0; i < 1500; i++) data[n++] = 'x';  // overlong line
    ADD(" = 1\n");
    ADD("auto_off_min = 5\n");
    ADD("scrobble_log = off");            // no newline at the end
    write_file(path, data, n);

    settings_t s;
    CHECK_EQ_INT(settings_load(&s, path), CORE_OK);
    CHECK_EQ_INT(s.brightness, 80);
    CHECK_EQ_INT(s.mode, OUTPUT_MODE_WIRED);
    CHECK(s.volume_db == 0.0f);
    CHECK(s.volume_max_db == -12.0f);
    CHECK_EQ_INT(s.screen_timeout_s, 15);
    CHECK(!s.gapless);
    CHECK_EQ_INT(s.theme, THEME_LIGHT);
    CHECK_EQ_INT(s.lang, LANG_RU);
    CHECK_EQ_INT(s.dsp.out_bits, 32);
    CHECK_STR(s.device_name, "player");
    CHECK_STR(s.bt_last_device, "aa:bb:cc:dd:ee:ff");
    CHECK_EQ_INT(s.dsp.eq.band_count, 2);
    CHECK(!s.dsp.eq.bands[0].enabled && s.dsp.eq.bands[0].gain_db == 0.0f);  // placeholder
    CHECK(s.dsp.eq.bands[1].freq_hz == 1000.0f && s.dsp.eq.bands[1].gain_db == -3.0f);
    CHECK_STR(s.wifi_ssid, "");
    CHECK_EQ_INT(s.auto_off_min, 5);
    CHECK(!s.scrobble_log);
    // Saving drops the garbage and keeps what was valid.
    CHECK_EQ_INT(settings_save(&s, path), CORE_OK);
    settings_t t;
    CHECK_EQ_INT(settings_load(&t, path), CORE_OK);
    CHECK(same_by_keys(&s, &t));
    const char *text = read_file(path);
    CHECK(text && !strstr(text, "junk") && !strstr(text, "spaceship"));

    // Random bytes never crash the loader.
    srand(77);
    for (int round = 0; round < 300; round++) {
        const size_t len = (size_t)(rand() % 3000);
        for (size_t i = 0; i < len; i++) {
            const char alphabet[] = "abcdefghijklmnopqrstuvwxyz_.= \n\r\t#0123456789-\"";
            data[i] = (rand() % 3) ? alphabet[rand() % (int)(sizeof alphabet - 1)] : (char)(rand() % 256);
        }
        write_file(path, data, len);
        settings_t r;
        CHECK_EQ_INT(settings_load(&r, path), CORE_OK);
        CHECK(r.brightness >= 1 && r.brightness <= 100);
        CHECK(r.dsp.eq.band_count <= DSP_MAX_BANDS);
        CHECK(r.volume_db <= 0.0f);
    }
    cleanup(path);
}

TEST(atomic_save_recovery) {
    const char *path = "test_settings_atomic.ini";
    const char *tmp = "test_settings_atomic.ini.tmp";
    cleanup(path);
    settings_t s;
    CHECK_EQ_INT(settings_load(&s, path), CORE_ENOTFOUND);
    CHECK_EQ_INT(s.brightness, 60);  // defaults
    // Power lost after the old file was removed but before the rename:
    // only the complete .tmp exists. Load reads it, save puts things in place.
    write_file(tmp, "brightness = 33\nfuture.key = kept\n", 34);
    CHECK_EQ_INT(settings_load(&s, path), CORE_OK);
    CHECK_EQ_INT(s.brightness, 33);
    CHECK_EQ_INT(settings_save(&s, path), CORE_OK);
    CHECK(file_exists(path));
    CHECK(!file_exists(tmp));
    const char *text = read_file(path);
    CHECK(text && strstr(text, "future.key = kept\n"));
    // A stale .tmp next to a good file is ignored and overwritten.
    write_file(tmp, "brightness = 1\n", 15);
    CHECK_EQ_INT(settings_load(&s, path), CORE_OK);
    CHECK_EQ_INT(s.brightness, 33);
    CHECK_EQ_INT(settings_save(&s, path), CORE_OK);
    CHECK(!file_exists(tmp));
    // Bad arguments.
    CHECK_EQ_INT(settings_save(NULL, path), CORE_EINVAL);
    CHECK_EQ_INT(settings_save(&s, NULL), CORE_EINVAL);
    CHECK_EQ_INT(settings_save(&s, "no_such_dir/x/settings.ini"), CORE_EIO);
    CHECK_EQ_INT(settings_load(NULL, path), CORE_EINVAL);
    cleanup(path);
}

// A file that exists but cannot be opened now (card error, no free handle; here: locked
// by another program or no permission) is not "no settings file": the caller must not write
// defaults over it, and a save must not drop its unknown keys.
#if defined(_WIN32)
#include <fcntl.h>
#include <io.h>
#include <share.h>
#include <sys/stat.h>
static int lock_file(const char *path) {
    int fd = -1;
    _sopen_s(&fd, path, _O_RDONLY | _O_BINARY, _SH_DENYRW, _S_IREAD);
    return fd;
}
static void unlock_file(const char *path, int fd) {
    (void)path;
    if (fd >= 0) _close(fd);
}
#else
#include <sys/stat.h>
static int lock_file(const char *path) { return chmod(path, 0) == 0 ? 0 : -1; }
static void unlock_file(const char *path, int fd) {
    if (fd >= 0) chmod(path, 0644);
}
#endif

TEST(unreadable_is_not_missing) {
    const char *path = "test_settings_locked.ini";
    cleanup(path);
    write_file(path, "brightness = 42\nfuture.key = kept\n", 34);
    const int fd = lock_file(path);
    CHECK(fd >= 0);
    FILE *probe = fopen(path, "rb");
    const bool locked = probe == NULL;
    if (probe) fclose(probe);  // running as root: nothing to test
    settings_t s;
    if (locked) {
        CHECK_EQ_INT(settings_load(&s, path), CORE_EIO);
        CHECK_EQ_INT(s.brightness, 60);  // defaults, but the caller knows not to save them
        s.brightness = 10;
        CHECK_EQ_INT(settings_save(&s, path), CORE_EIO);
    }
    unlock_file(path, fd);
    CHECK_EQ_INT(settings_load(&s, path), CORE_OK);
    CHECK_EQ_INT(s.brightness, 42);
    const char *text = read_file(path);
    CHECK(text && strstr(text, "future.key = kept\n"));
    cleanup(path);
    CHECK_EQ_INT(settings_load(&s, path), CORE_ENOTFOUND);
}

TEST(key_api) {
    settings_t s;
    fill_custom(&s);
    // Every key: get -> set the same text -> nothing changes.
    uint32_t count = 0;
    for (uint32_t i = 0; settings_key_at(i); i++, count++) {
        const char *key = settings_key_at(i);
        char v1[256], v2[256];
        CHECK_EQ_INT(settings_get_string(&s, key, v1, sizeof v1), CORE_OK);
        CHECK_EQ_INT(settings_set_string(&s, key, v1), CORE_OK);
        CHECK_EQ_INT(settings_get_string(&s, key, v2, sizeof v2), CORE_OK);
        CHECK_STR(v1, v2);
        for (uint32_t j = 0; j < i; j++) CHECK(strcmp(settings_key_at(j), key) != 0);  // unique
    }
    CHECK(count >= 50);
    CHECK(settings_key_at(count) == NULL);
    CHECK(settings_key_at(UINT32_MAX) == NULL);
    bool bands = true;
    for (int b = 1; b <= 10; b++) {
        char key[32];
        snprintf(key, sizeof key, "dsp.eq.band%d", b);
        char v[256];
        if (settings_get_string(&s, key, v, sizeof v) != CORE_OK) bands = false;
    }
    CHECK(bands);

    char v[256];
    CHECK_EQ_INT(settings_get_string(&s, "no.such.key", v, sizeof v), CORE_ENOTFOUND);
    CHECK_EQ_INT(settings_set_string(&s, "no.such.key", "1"), CORE_ENOTFOUND);
    CHECK_EQ_INT(settings_set_string(NULL, "brightness", "1"), CORE_EINVAL);
    CHECK_EQ_INT(settings_set_string(&s, "brightness", NULL), CORE_EINVAL);
    // Too small an output buffer.
    char tiny[4];
    CHECK_EQ_INT(settings_get_string(&s, "device_name", tiny, sizeof tiny), CORE_EINVAL);
    CHECK_STR(tiny, "");

    // Booleans in several spellings; invalid values leave the field alone.
    CHECK_EQ_INT(settings_set_string(&s, "gapless", "YES"), CORE_OK);
    CHECK(s.gapless);
    CHECK_EQ_INT(settings_set_string(&s, "gapless", "0"), CORE_OK);
    CHECK(!s.gapless);
    CHECK_EQ_INT(settings_set_string(&s, "gapless", "maybe"), CORE_EINVAL);
    CHECK(!s.gapless);
    // Numbers clamp to their range.
    CHECK_EQ_INT(settings_set_string(&s, "brightness", "250"), CORE_OK);
    CHECK_EQ_INT(s.brightness, 100);
    CHECK_EQ_INT(settings_set_string(&s, "brightness", "-5"), CORE_OK);
    CHECK_EQ_INT(s.brightness, 1);
    CHECK_EQ_INT(settings_set_string(&s, "brightness", "5x5"), CORE_EINVAL);
    CHECK_EQ_INT(settings_set_string(&s, "dsp.crossfeed_level_db", "4,5"), CORE_OK);
    CHECK(s.dsp.crossfeed_level_db == 4.5f);
    CHECK_EQ_INT(settings_set_string(&s, "volume_db", "-1e1"), CORE_OK);
    CHECK(s.volume_db == -10.0f);
    CHECK_EQ_INT(settings_set_string(&s, "volume_db", "nan"), CORE_EINVAL);
    // Enums by name (any case) or index.
    CHECK_EQ_INT(settings_set_string(&s, "dsp.rg_mode", "Album"), CORE_OK);
    CHECK_EQ_INT(s.dsp.rg_mode, RG_ALBUM);
    CHECK_EQ_INT(settings_set_string(&s, "repeat", "2"), CORE_OK);
    CHECK_EQ_INT(s.repeat, REPEAT_ONE);
    CHECK_EQ_INT(settings_set_string(&s, "repeat", "3"), CORE_EINVAL);
    // Strings: length, control characters, validators.
    char longv[100];
    memset(longv, 'a', sizeof longv - 1);
    longv[sizeof longv - 1] = 0;
    CHECK_EQ_INT(settings_set_string(&s, "wifi_ssid", longv), CORE_EINVAL);
    CHECK_EQ_INT(settings_set_string(&s, "wifi_ssid", "line\nbreak"), CORE_EINVAL);
    CHECK_EQ_INT(settings_set_string(&s, "wifi_ssid", ""), CORE_OK);
    CHECK_STR(s.wifi_ssid, "");
    CHECK_EQ_INT(settings_set_string(&s, "device_name", "-bad"), CORE_EINVAL);
    CHECK_EQ_INT(settings_set_string(&s, "device_name", "Kitchen-2"), CORE_OK);
    CHECK_EQ_INT(settings_set_string(&s, "bt_last_device", "zz:bb:cc:dd:ee:ff"), CORE_EINVAL);
    CHECK_EQ_INT(settings_set_string(&s, "bt_last_device", ""), CORE_OK);
    CHECK_EQ_INT(settings_set_string(&s, "dsp.out_bits", "24"), CORE_OK);
    CHECK_EQ_INT(settings_set_string(&s, "dsp.out_bits", "8"), CORE_EINVAL);
    CHECK_EQ_INT(s.dsp.out_bits, 24);

    // EQ bands: set beyond the end fills the gap, empty value removes from the end.
    settings_defaults(&s);
    CHECK_EQ_INT(settings_set_string(&s, "dsp.eq.band3", "ON PK Fc 3000 Hz Gain 2 dB Q 1"), CORE_OK);
    CHECK_EQ_INT(s.dsp.eq.band_count, 3);
    get(&s, "dsp.eq.band1", v);
    CHECK_STR(v, "OFF PK Fc 1000 Hz Gain 0.0 dB Q 1.00");
    get(&s, "dsp.eq.band3", v);
    CHECK_STR(v, "ON PK Fc 3000 Hz Gain 2.0 dB Q 1.00");
    CHECK_EQ_INT(settings_set_string(&s, "dsp.eq.band3", "Filter 3: ON HSC Fc 8000 Hz Gain -1.5 dB Q 0.71"), CORE_OK);
    CHECK_EQ_INT(s.dsp.eq.bands[2].type, PEQ_HIGH_SHELF);
    CHECK_EQ_INT(settings_set_string(&s, "dsp.eq.band2", "garbage"), CORE_EINVAL);
    CHECK_EQ_INT(settings_set_string(&s, "dsp.eq.band3", ""), CORE_OK);
    CHECK_EQ_INT(s.dsp.eq.band_count, 0);  // band 3 removed, placeholders 1-2 trimmed
    CHECK_EQ_INT(settings_set_string(&s, "dsp.eq.band7", ""), CORE_OK);
    CHECK_EQ_INT(s.dsp.eq.band_count, 0);
}

TEST_MAIN(RUN(defaults) RUN(save_load_round_trip) RUN(unknown_keys_preserved) RUN(garbage_tolerance)
              RUN(atomic_save_recovery) RUN(unreadable_is_not_missing) RUN(key_api))
