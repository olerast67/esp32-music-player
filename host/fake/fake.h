// SPDX-License-Identifier: Apache-2.0
// Fake platform for the UI simulator and UI tests: a demo music library, a player
// that "plays" against a fake clock, Bluetooth/Wi-Fi/battery/storage stubs and a
// generated cover art, decoded "in the background" like on the device (load_cover
// returns false at first and EV_COVER_READY follows FAKE_COVER_DECODE_MS later).
// Implements the public core APIs the UI calls (player.h, library.h, fsbrowse.h,
// playlist.h) and the ui_model_t table.
// Everything is deterministic so screenshots are reproducible.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "core/fsbrowse.h"
#include "core/library.h"
#include "core/player.h"
#include "core/playlist.h"
#include "core/settings.h"
#include "ui/ui_model.h"

#ifdef __cplusplus
extern "C" {
#endif

#define FAKE_COVER_DECODE_MS 150  // time of one background cover decode on the fake clock

// ---- lifecycle and clock ------------------------------------------------------------
void fake_init(void);                // demo data, settings defaults, player, library
const ui_model_t *fake_model(void);
uint32_t fake_now(void);             // fake milliseconds (also installed as core_now_ms)
void fake_advance(uint32_t ms);      // moves the clock: playback, timers, BT/Wi-Fi state changes

// ---- scenario controls (simulator script, tests) --------------------------------------
void fake_set_mode(output_mode_t mode);  // immediate, without the async delay
void fake_set_battery(uint8_t percent, bool charging);
void fake_set_usb_power(bool on);         // external power without charging (read on the next poll)
void fake_set_card(bool mounted);         // posts EV_STORAGE like the platform
void fake_card_present(bool mounted);     // only the state: a mount that has not reported yet
void fake_set_library_ready(bool ready);  // false: model->library() returns NULL
bool fake_power_off_requested(void);
uint32_t fake_settings_saves(void);        // number of settings_changed() calls
uint8_t fake_backlight(void);
uint32_t fake_cover_loads(void);           // load_cover() calls so far
uint32_t fake_cover_decodes(void);         // background decodes so far (one EV_COVER_READY each)
uint32_t fake_find_path_calls(void);       // library_find_path() calls so far

// ---- demo catalogue (fake_data.c) ---------------------------------------------------------
typedef struct {
    const char *title;
    const char *artist;       // track artist (= album artist in the demo)
    uint32_t album;           // index into the album table
    uint16_t track_no;
    uint32_t duration_ms;
    char path[CORE_PATH_MAX];
    uint32_t mtime;
} fake_track_t;

typedef struct {
    const char *title;
    const char *artist;
    uint32_t artist_id;
    uint16_t year;
    const char *genre;
    uint32_t genre_id;
    uint32_t first_track, track_count;
    uint32_t duration_ms;
    codec_id_t codec;
    audio_format_t fmt;
    uint32_t kbps;
    bool has_cover;
    bool book;
    char dir[CORE_PATH_MAX];
} fake_album_t;

typedef struct {
    const char *name;
    uint32_t album_count;
} fake_named_t;

void fake_data_build(void);
uint32_t fake_track_count(void);
const fake_track_t *fake_track(uint32_t id);
uint32_t fake_album_count(void);
const fake_album_t *fake_album(uint32_t id);
uint32_t fake_artist_count(void);
const fake_named_t *fake_artist(uint32_t id);
uint32_t fake_genre_count(void);
const fake_named_t *fake_genre(uint32_t id);
lib_id_t fake_track_by_path(const char *path);
// Collation used by the fake index: case-insensitive, ё = е, digits and symbols first,
// Latin before Cyrillic. Returns <0, 0, >0.
int fake_collate(const char *a, const char *b);
uint32_t fake_index_letter(const char *s);

// ---- player internals (fake_player.c) -----------------------------------------------------
player_t *fake_player_instance(void);
void fake_player_advance(uint32_t ms);
void fake_player_apply_settings(const settings_t *s, bool bt_connected);

// ---- library snapshots (fake_library.c) -----------------------------------------------------
// A rescan in the real index renumbers artists, albums and genres. This moves their ids by
// shift (tracks keep theirs); post EV_SCAN_DONE afterwards like the scan task does.
void fake_library_renumber(uint32_t shift);

// ---- file tree (fake_library.c) -------------------------------------------------------------
// Extra files shown by fs_list_dir (saved playlists appear in the state folder).
void fake_fs_add_file(const char *path);
void fake_playlists_seed(void);  // demo playlists on the card and in the state folder

#ifdef __cplusplus
}
#endif
