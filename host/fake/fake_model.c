// SPDX-License-Identifier: Apache-2.0
// ui_model_t for the simulator: settings in RAM, fake Bluetooth/Wi-Fi/battery/storage,
// generated cover art with a background "decode" (load_cover never blocks, EV_COVER_READY
// follows) and a few text files (licenses, AutoEQ profiles).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/events.h"
#include "fake.h"

#define BT_MAX 8

typedef struct {
    char path[CORE_PATH_MAX];
    uint64_t offset;
    uint32_t size;
    uint16_t side;
} fake_cover_req_t;

typedef struct {
    uint32_t now;
    settings_t settings;
    player_t *player;
    library_t *library;
    bool library_ready;
    bool card;
    uint32_t saves;
    uint8_t backlight;
    bool power_off;
    battery_status_t battery;
    // bluetooth
    bt_status_t bt;
    bt_device_t dev[BT_MAX];
    uint32_t ndev;
    uint32_t bt_scan_until, bt_connect_until;
    char bt_connect_addr[18];
    // wi-fi
    wifi_status_t wifi;
    uint32_t wifi_ready_at;
    // scan
    uint32_t scan_until, scan_last_event;
    // mode switch
    uint32_t mode_at;
    output_mode_t mode_target;
    // cover art: one decoded picture and one queued request, like the device
    struct {
        fake_cover_req_t done, want;
        bool done_valid, done_ok, want_valid;
        uint32_t due;
        uint32_t calls, decodes;
    } cover;
} fake_t;

static fake_t F;

uint32_t fake_now(void) { return F.now; }

// ---------------------------------------------------------------------------
// Bluetooth
// ---------------------------------------------------------------------------
static void bt_add(const char *name, const char *addr, int8_t rssi, bool paired, bool connected) {
    if (F.ndev >= BT_MAX) return;
    bt_device_t *d = &F.dev[F.ndev++];
    memset(d, 0, sizeof *d);
    core_strlcpy(d->name, name, sizeof d->name);
    core_strlcpy(d->addr, addr, sizeof d->addr);
    d->rssi = rssi;
    d->paired = paired;
    d->connected = connected;
}

static void bt_set_connected(const char *addr) {
    for (uint32_t i = 0; i < F.ndev; i++) {
        F.dev[i].connected = addr && strcmp(F.dev[i].addr, addr) == 0;
        if (F.dev[i].connected) {
            F.dev[i].paired = true;
            core_strlcpy(F.bt.device_name, F.dev[i].name, sizeof F.bt.device_name);
        }
    }
    if (addr) {
        F.bt.state = BT_STATE_CONNECTED;
        core_strlcpy(F.bt.codec, F.settings.bt_sbc_xq ? "SBC-XQ" : "SBC", sizeof F.bt.codec);
        core_strlcpy(F.bt.mode, F.settings.bt_sbc_xq ? "Dual Channel" : "Joint Stereo", sizeof F.bt.mode);
        F.bt.bitpool = F.settings.bt_sbc_xq ? 38 : 53;
        F.bt.bitrate_kbps = F.settings.bt_sbc_xq ? 452 : 328;
        F.bt.sample_rate = 44100;
    } else {
        F.bt.state = F.settings.mode == OUTPUT_MODE_BLUETOOTH ? BT_STATE_IDLE : BT_STATE_OFF;
        F.bt.device_name[0] = F.bt.codec[0] = F.bt.mode[0] = '\0';
        F.bt.bitpool = 0;
        F.bt.bitrate_kbps = 0;
    }
    fake_player_apply_settings(&F.settings, F.bt.state == BT_STATE_CONNECTED);
}

static void m_bt_status(bt_status_t *out) {
    if (!out) return;
    *out = F.bt;
    if (F.settings.mode != OUTPUT_MODE_BLUETOOTH) out->state = BT_STATE_OFF;
}

static void m_bt_scan(bool start) {
    if (F.settings.mode != OUTPUT_MODE_BLUETOOTH) return;
    if (start) {
        F.bt.state = BT_STATE_SCANNING;
        F.bt_scan_until = F.now + 2500;
    } else {
        F.bt_scan_until = 0;
        bt_set_connected(NULL);
        for (uint32_t i = 0; i < F.ndev; i++)
            if (F.dev[i].connected) bt_set_connected(F.dev[i].addr);
    }
    core_event_post_simple(EV_BT_STATE, F.bt.state, 0);
}

static uint32_t m_bt_devices(bt_device_t *out, uint32_t max) {
    uint32_t n = F.ndev < max ? F.ndev : max;
    if (out) memcpy(out, F.dev, n * sizeof *out);
    return F.ndev;
}

static void m_bt_connect(const char *addr) {
    if (!addr || F.settings.mode != OUTPUT_MODE_BLUETOOTH) return;
    core_strlcpy(F.bt_connect_addr, addr, sizeof F.bt_connect_addr);
    F.bt.state = BT_STATE_CONNECTING;
    for (uint32_t i = 0; i < F.ndev; i++)
        if (strcmp(F.dev[i].addr, addr) == 0) core_strlcpy(F.bt.device_name, F.dev[i].name, sizeof F.bt.device_name);
    F.bt_connect_until = F.now + 1200;
    core_event_post_simple(EV_BT_STATE, F.bt.state, 0);
}

static void m_bt_disconnect(void) {
    bt_set_connected(NULL);
    core_event_post_simple(EV_BT_STATE, F.bt.state, 0);
}

static void m_bt_forget(const char *addr) {
    for (uint32_t i = 0; i < F.ndev; i++) {
        if (strcmp(F.dev[i].addr, addr) != 0) continue;
        bool was_connected = F.dev[i].connected;
        memmove(&F.dev[i], &F.dev[i + 1], (F.ndev - i - 1) * sizeof F.dev[0]);
        F.ndev--;
        if (was_connected) bt_set_connected(NULL);
        break;
    }
    core_event_post_simple(EV_BT_STATE, F.bt.state, 0);
}

// ---------------------------------------------------------------------------
// Other platform services
// ---------------------------------------------------------------------------
static player_t *m_player(void) { return F.player; }
static library_t *m_library(void) { return (F.library_ready && F.card) ? F.library : NULL; }

static void m_library_rescan(bool full) {
    (void)full;
    F.scan_until = F.now + 4000;
    F.scan_last_event = 0;
    core_event_post_simple(EV_SCAN_PROGRESS, 0, (int32_t)fake_track_count());
}

static settings_t *m_settings(void) { return &F.settings; }

static void m_settings_changed(void) {
    F.saves++;
    fake_player_apply_settings(&F.settings, F.bt.state == BT_STATE_CONNECTED);
}

static void apply_mode(output_mode_t mode) {
    F.settings.mode = mode;
    if (mode == OUTPUT_MODE_BLUETOOTH) {
        // Reconnect to the last device.
        bt_set_connected(F.ndev ? F.dev[0].addr : NULL);
    } else {
        for (uint32_t i = 0; i < F.ndev; i++) F.dev[i].connected = false;
        bt_set_connected(NULL);
    }
    if (mode == OUTPUT_MODE_WIFI) {
        F.wifi.state = WIFI_STATE_STARTING;
        F.wifi_ready_at = F.now + 1500;
    } else {
        F.wifi.state = WIFI_STATE_OFF;
    }
    fake_player_apply_settings(&F.settings, F.bt.state == BT_STATE_CONNECTED);
}

static void m_set_mode(output_mode_t mode) {
    F.mode_target = mode;
    F.mode_at = F.now + 600;
}

void fake_set_mode(output_mode_t mode) {
    apply_mode(mode);
    if (mode == OUTPUT_MODE_WIFI) {
        F.wifi.state = WIFI_STATE_AP;
        F.wifi_ready_at = 0;
    }
    core_event_post_simple(EV_MODE_CHANGED, mode, 0);
}

static void m_wifi_status(wifi_status_t *out) {
    if (!out) return;
    *out = F.wifi;
    if (F.wifi.state == WIFI_STATE_OFF) {
        out->ssid[0] = out->password[0] = out->address[0] = '\0';
        out->clients = 0;
    }
}

static void m_battery(battery_status_t *out) {
    if (out) *out = F.battery;
}

static void m_storage(storage_status_t *out) {
    if (!out) return;
    memset(out, 0, sizeof *out);
    out->mounted = F.card;
    if (!F.card) return;
    out->total_bytes = 63864569856ull;   // "64 GB" card
    out->free_bytes = 22871838720ull;
    core_strlcpy(out->fs_type, "FAT32", sizeof out->fs_type);  // the firmware has no exFAT
}

static void m_system_info(system_info_t *out) {
    if (!out) return;
    memset(out, 0, sizeof *out);
    core_strlcpy(out->firmware_version, "0.1.0", sizeof out->firmware_version);
    core_strlcpy(out->board_name, "Pro, WROVER-E", sizeof out->board_name);
    core_strlcpy(out->dac_name, "CS43131", sizeof out->dac_name);
    core_strlcpy(out->idf_version, "v6.1", sizeof out->idf_version);
    out->free_internal = 86 * 1024;
    out->min_free_internal = 61 * 1024;
    out->free_psram = 2410 * 1024;
    out->uptime_s = 3 * 3600 + 27 * 60 + F.now / 1000u;
}

static void m_set_backlight(uint8_t percent) { F.backlight = percent; }

static int m_format_card(void) { return 0; }
static void m_power_off(void) { F.power_off = true; }
static void m_reboot(void) {}

static const char k_licenses[] =
    "Прошивка: Apache License 2.0.\n"
    "\n"
    "LVGL 9.6 — MIT License. Copyright (c) 2021 LVGL Kft.\n"
    "\n"
    "Inter 4.1 — SIL Open Font License 1.1. Copyright (c) 2016 The Inter Project Authors.\n"
    "\n"
    "Font Awesome Free 5 — icons CC BY 4.0, font SIL OFL 1.1. Copyright (c) Fonticons, Inc.\n"
    "\n"
    "dr_flac — public domain (Unlicense) or MIT-0. David Reid.\n"
    "\n"
    "minimp3 — CC0 1.0. lieff.\n"
    "\n"
    "stb_vorbis — public domain or MIT. Sean Barrett.\n"
    "\n"
    "ESP-IDF — Apache License 2.0. Copyright (c) Espressif Systems (Shanghai) Co. Ltd.\n"
    "\n"
    "The full license texts are in the LICENSES folder of the source repository and on the card "
    "in .player/licenses.txt after the first start. Permission is hereby granted, free of charge, to any person "
    "obtaining a copy of this software and associated documentation files, to deal in the Software without "
    "restriction, subject to the conditions of the respective licenses listed above.\n";

static const char k_autoeq_hd600[] =
    "Preamp: -6.4 dB\n"
    "Filter 1: ON LSC Fc 105 Hz Gain 6.2 dB Q 0.70\n"
    "Filter 2: ON PK Fc 180 Hz Gain -1.9 dB Q 0.63\n"
    "Filter 3: ON PK Fc 2400 Hz Gain 2.8 dB Q 1.80\n"
    "Filter 4: ON PK Fc 3300 Hz Gain -2.1 dB Q 3.00\n"
    "Filter 5: ON PK Fc 6100 Hz Gain -3.4 dB Q 4.20\n"
    "Filter 6: ON HSC Fc 10000 Hz Gain 2.5 dB Q 0.70\n";

static char *m_read_text_file(const char *path, size_t max_len) {
    const char *src = NULL;
    if (path && core_str_ends_with_ci(path, "LICENSES.txt")) src = k_licenses;
    if (path && strstr(path, "/eq/")) src = k_autoeq_hd600;
    if (!src) return NULL;
    size_t n = strlen(src);
    if (max_len && n > max_len) n = max_len;
    char *out = malloc(n + 1);
    if (!out) return NULL;
    memcpy(out, src, n);
    out[n] = '\0';
    return out;
}

static uint32_t m_eq_presets(char (*names)[DSP_PRESET_NAME_MAX], uint32_t max) {
    static const char *const k[] = {"Sennheiser HD 600", "Sony WH-1000XM4", "Moondrop Blessing 2"};
    uint32_t n = 3;
    for (uint32_t i = 0; i < n && i < max && names; i++) core_strlcpy(names[i], k[i], DSP_PRESET_NAME_MAX);
    return n;
}

// Generated cover art: a two-colour diagonal gradient with soft circles, seeded by
// the album directory, so every album has a stable and distinct picture.
static uint16_t rgb565(uint32_t r, uint32_t g, uint32_t b) {
    return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

static uint32_t mix(uint32_t a, uint32_t b, uint32_t t, uint32_t max) { return (a * (max - t) + b * t) / max; }

uint32_t fake_cover_loads(void) { return F.cover.calls; }
uint32_t fake_cover_decodes(void) { return F.cover.decodes; }

static void draw_cover(const char *path, uint16_t *out, uint16_t side) {
    char dir[CORE_PATH_MAX];
    core_path_dirname(path, dir, sizeof dir);
    uint32_t h = 2166136261u;
    for (const char *p = dir; *p; p++) h = (h ^ (uint8_t)*p) * 16777619u;
    static const uint32_t palette[][3] = {
        {0x1F, 0x3B, 0x73}, {0xE0, 0x6C, 0x3C}, {0x2A, 0x9D, 0x8F}, {0xE9, 0xC4, 0x6A}, {0x26, 0x46, 0x53},
        {0x8E, 0x44, 0xAD}, {0xC0, 0x39, 0x2B}, {0x16, 0xA0, 0x85}, {0xF3, 0x9C, 0x12}, {0x2C, 0x3E, 0x50},
        {0xD3, 0x54, 0x00}, {0x7F, 0x8C, 0x8D}, {0x6C, 0x5B, 0x7B}, {0x35, 0x5C, 0x7D}, {0xF6, 0x72, 0x80},
    };
    const uint32_t np = sizeof palette / sizeof palette[0];
    const uint32_t *c1 = palette[h % np];
    const uint32_t *c2 = palette[(h / np + 3) % np];
    const uint32_t *c3 = palette[(h / (np * np) + 7) % np];
    int32_t cx = (int32_t)(side / 4 + (h >> 8) % (side / 2)), cy = (int32_t)(side / 4 + (h >> 16) % (side / 2));
    int32_t r = (int32_t)(side / 5 + (h >> 4) % (side / 4));
    int32_t cx2 = (int32_t)((h >> 3) % side), cy2 = (int32_t)(side - (h >> 11) % (side / 3));
    int32_t r2 = (int32_t)(side / 3);
    bool stripes = (h & 0x100) != 0;
    for (uint32_t y = 0; y < side; y++) {
        for (uint32_t x = 0; x < side; x++) {
            uint32_t t = x + y;
            uint32_t R = mix(c1[0], c2[0], t, 2u * side), G = mix(c1[1], c2[1], t, 2u * side),
                     B = mix(c1[2], c2[2], t, 2u * side);
            int32_t dx = (int32_t)x - cx, dy = (int32_t)y - cy;
            int32_t d2 = dx * dx + dy * dy;
            if (d2 < r * r) {
                uint32_t k = (uint32_t)(d2 * 100 / (r * r));  // soft edge
                uint32_t a = k > 80 ? (100 - k) * 5 : 100;
                R = mix(R, c3[0], a, 100);
                G = mix(G, c3[1], a, 100);
                B = mix(B, c3[2], a, 100);
            }
            dx = (int32_t)x - cx2;
            dy = (int32_t)y - cy2;
            if (dx * dx + dy * dy < r2 * r2) {
                R = R * 3 / 4;
                G = G * 3 / 4;
                B = B * 3 / 4;
            }
            if (stripes && ((x + 2 * y) / 9) % 7 == 0) {
                R = mix(R, 255, 18, 100);
                G = mix(G, 255, 18, 100);
                B = mix(B, 255, 18, 100);
            }
            out[y * side + x] = rgb565(R, G, B);
        }
    }
}

static bool cover_req_eq(const fake_cover_req_t *a, const fake_cover_req_t *b) {
    return a->offset == b->offset && a->size == b->size && a->side == b->side && strcmp(a->path, b->path) == 0;
}

// The ui_model.h contract: never blocks. A picture decoded for exactly this request is
// copied out; anything else (also a known "no usable picture") queues a decode, the newest
// request replacing an older one, and fake_advance finishes it with EV_COVER_READY. So a UI
// that asks again after a = 0 keeps the fake decoding, which the tests can see.
static bool m_load_cover(const char *path, uint64_t offset, uint32_t size, uint16_t *out, uint16_t side) {
    F.cover.calls++;
    if (!path || !*path || !out || side == 0) return false;
    fake_cover_req_t r;
    memset(&r, 0, sizeof r);
    core_strlcpy(r.path, path, sizeof r.path);
    r.offset = offset;
    r.size = size;
    r.side = side;
    if (F.cover.done_valid && F.cover.done_ok && cover_req_eq(&r, &F.cover.done)) {
        draw_cover(path, out, side);  // the device copies its decoded picture
        return true;
    }
    if (!F.cover.want_valid || !cover_req_eq(&r, &F.cover.want)) {
        F.cover.want = r;
        F.cover.want_valid = true;
        F.cover.due = F.now + FAKE_COVER_DECODE_MS;
    }
    return false;
}

static void cover_advance(void) {
    if (!F.cover.want_valid || (int32_t)(F.now - F.cover.due) < 0) return;
    F.cover.want_valid = false;
    F.cover.done = F.cover.want;
    F.cover.done_valid = true;
    F.cover.done_ok = F.cover.done.offset != 0;  // the demo albums have embedded pictures only
    F.cover.decodes++;
    core_event_post_text(EV_COVER_READY, F.cover.done_ok ? 1 : 0, core_path_basename(F.cover.done.path));
}

static const ui_model_t k_model = {
    .player = m_player,
    .library = m_library,
    .library_rescan = m_library_rescan,
    .settings = m_settings,
    .settings_changed = m_settings_changed,
    .set_mode = m_set_mode,
    .bt_status = m_bt_status,
    .bt_scan = m_bt_scan,
    .bt_devices = m_bt_devices,
    .bt_connect = m_bt_connect,
    .bt_disconnect = m_bt_disconnect,
    .bt_forget = m_bt_forget,
    .wifi_status = m_wifi_status,
    .battery = m_battery,
    .storage = m_storage,
    .system_info = m_system_info,
    .set_backlight = m_set_backlight,
    .format_card = m_format_card,
    .power_off = m_power_off,
    .reboot = m_reboot,
    .read_text_file = m_read_text_file,
    .eq_presets = m_eq_presets,
    .load_cover = m_load_cover,
    .music_root = "/sdcard",
    .state_dir = "/sdcard/.player",
};

const ui_model_t *fake_model(void) { return &k_model; }

// ---------------------------------------------------------------------------
// Init, clock, scenario controls
// ---------------------------------------------------------------------------
static uint32_t core_clock(void) { return F.now; }

void fake_init(void) {
    memset(&F, 0, sizeof F);
    core_set_clock(core_clock);
    fake_data_build();
    fake_playlists_seed();
    settings_defaults(&F.settings);
    F.settings.screen_timeout_s = 0;  // the simulator never turns the screen off by itself
    F.settings.first_boot_done = true;
    F.card = true;
    F.library_ready = true;
    F.backlight = F.settings.brightness;
    F.battery.present = true;
    F.battery.percent = 76;
    F.battery.volts = 3.92f;
    F.battery.hours_left_estimate = 21;

    player_config_t pc;
    memset(&pc, 0, sizeof pc);
    pc.volume_default_db = -18.0f;
    pc.volume_max_db = F.settings.volume_max_db;
    pc.volume_step_db = 1.0f;
    pc.state_dir = k_model.state_dir;
    F.player = player_create(&pc);
    library_config_t lc;
    memset(&lc, 0, sizeof lc);
    lc.music_root = k_model.music_root;
    lc.db_dir = "/sdcard/.player/db";
    F.library = library_open(&lc);

    bt_add("Sony WH-1000XM4", "38:18:4c:1a:2b:3c", -48, true, false);
    bt_add("AirPods Pro", "f0:c3:71:8e:22:10", -63, true, false);
    bt_add("JBL Tune 510BT", "00:42:79:aa:13:9d", -71, true, false);
    F.bt.state = BT_STATE_OFF;

    core_strlcpy(F.wifi.ssid, "Player-3F2A", sizeof F.wifi.ssid);
    core_strlcpy(F.wifi.password, "melody-4821", sizeof F.wifi.password);
    core_strlcpy(F.wifi.address, "http://player.local", sizeof F.wifi.address);
    F.wifi.clients = 1;
    F.wifi.state = WIFI_STATE_OFF;

    fake_player_apply_settings(&F.settings, false);

    // Something is playing at start: "The Great Gig in the Sky", 1:23 in.
    for (uint32_t a = 0; a < fake_album_count(); a++) {
        const fake_album_t *al = fake_album(a);
        if (strcmp(al->title, "The Dark Side of the Moon") != 0) continue;
        lib_id_t ids[16];
        uint32_t n = al->track_count < 16 ? al->track_count : 16;
        for (uint32_t i = 0; i < n; i++) ids[i] = al->first_track + i;
        player_cmd_play_tracks(F.player, ids, n, 4, false);
        player_cmd_seek_ms(F.player, 83000);
        break;
    }
}

void fake_advance(uint32_t ms) {
    F.now += ms;
    fake_player_advance(ms);
    cover_advance();
    if (F.mode_at && (int32_t)(F.now - F.mode_at) >= 0) {
        F.mode_at = 0;
        apply_mode(F.mode_target);
        core_event_post_simple(EV_MODE_CHANGED, F.mode_target, 0);
    }
    if (F.wifi_ready_at && (int32_t)(F.now - F.wifi_ready_at) >= 0) {
        F.wifi_ready_at = 0;
        if (F.settings.mode == OUTPUT_MODE_WIFI) {
            F.wifi.state = WIFI_STATE_AP;
            core_event_post_text(EV_WIFI_STATE, F.wifi.state, F.wifi.address);
        }
    }
    if (F.bt_scan_until && (int32_t)(F.now - F.bt_scan_until) >= 0) {
        F.bt_scan_until = 0;
        bt_add("Marshall Major IV", "2c:4d:79:10:ee:01", -66, false, false);
        bt_add("Xiaomi Buds 4 Pro", "9c:5a:81:37:0b:4f", -74, false, false);
        core_event_post_text(EV_BT_DEVICE_FOUND, 0, "Marshall Major IV");
        bool connected = false;
        for (uint32_t i = 0; i < F.ndev; i++) connected |= F.dev[i].connected;
        F.bt.state = connected ? BT_STATE_CONNECTED : BT_STATE_IDLE;
        core_event_post_simple(EV_BT_STATE, F.bt.state, 0);
    }
    if (F.bt_connect_until && (int32_t)(F.now - F.bt_connect_until) >= 0) {
        F.bt_connect_until = 0;
        bt_set_connected(F.bt_connect_addr);
        core_event_post_simple(EV_BT_STATE, F.bt.state, 0);
    }
    if (F.scan_until) {
        if ((int32_t)(F.now - F.scan_until) >= 0) {
            F.scan_until = 0;
            core_event_post_simple(EV_SCAN_DONE, (int32_t)library_track_count(F.library), 0);
        } else if (F.now - F.scan_last_event >= 500) {
            F.scan_last_event = F.now;
            uint32_t left = F.scan_until - F.now;
            uint32_t total = fake_track_count();
            core_event_post_simple(EV_SCAN_PROGRESS, (int32_t)(total - total * left / 4000u), (int32_t)total);
        }
    }
}

void fake_set_battery(uint8_t percent, bool charging) {
    F.battery.percent = percent;
    F.battery.charging = charging;
    core_event_t ev;
    memset(&ev, 0, sizeof ev);
    ev.type = EV_BATTERY;
    ev.a = percent;
    ev.b = charging;
    ev.f = 3.3f + 0.009f * (float)percent;
    core_event_post(&ev);
}

void fake_set_usb_power(bool on) { F.battery.usb_power = on; }

void fake_set_card(bool mounted) {
    F.card = mounted;
    core_event_post_simple(EV_STORAGE, mounted ? 1 : 0, 0);
}

void fake_card_present(bool mounted) { F.card = mounted; }

void fake_set_library_ready(bool ready) { F.library_ready = ready; }
bool fake_power_off_requested(void) { return F.power_off; }
uint32_t fake_settings_saves(void) { return F.saves; }
uint8_t fake_backlight(void) { return F.backlight; }
