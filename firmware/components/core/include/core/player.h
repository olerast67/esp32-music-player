// SPDX-License-Identifier: Apache-2.0
// Playback engine: queue, gapless transitions, DSP, output negotiation, resume.
//
// Threading model. The player never creates threads. Any thread may call the
// player_cmd_* functions; they only enqueue a command (thread-safe, non-blocking).
// One audio thread calls player_run_once() in a loop: it applies commands,
// decodes, processes and writes to the sink (the sink write paces the loop).
// On the host, tests call player_run_once() directly with a memory sink.
//
// Gapless: when the current track has less than ~2 s left, the next decoder is
// opened; if its format matches, frames continue without a gap. If the sample
// rate family changes the sink is reopened (short mute).
#pragma once

#include "core/decoder.h"
#include "core/dsp.h"
#include "core/library.h"
#include "core/sink.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum { PLAYER_STOPPED = 0, PLAYER_PLAYING, PLAYER_PAUSED } player_state_t;
typedef enum { REPEAT_OFF = 0, REPEAT_ALL, REPEAT_ONE } repeat_mode_t;

// Queue capacity. Internally entries are stored compactly (library id, or a path in
// a string pool in PSRAM), so a 20 000-track queue costs well under 1 MB.
#define PLAYER_QUEUE_MAX 20000

// One queue entry. Either a library track (track_id) or a plain path (folders,
// playlists). start_ms/end_ms describe CUE virtual tracks (0/0 = whole file).
typedef struct {
    lib_id_t track_id;         // LIB_ID_NONE for files outside the library
    char path[CORE_PATH_MAX];
    uint32_t start_ms;
    uint32_t end_ms;
} queue_item_t;

typedef struct {
    player_state_t state;
    uint32_t queue_index;      // valid when queue_length > 0
    uint32_t queue_length;
    // current track
    char path[CORE_PATH_MAX];
    char title[TAG_TEXT_MAX];  // falls back to the file name
    char artist[TAG_TEXT_MAX];
    char album[TAG_TEXT_MAX];
    uint16_t year;
    uint16_t track_no;
    lib_id_t track_id;
    uint64_t cover_offset;     // embedded cover in the file (0 = none)
    uint32_t cover_size;
    uint32_t position_ms;
    uint32_t duration_ms;      // 0 if unknown
    codec_id_t codec;
    uint32_t bitrate_kbps;
    audio_format_t src_fmt;    // decoded format
    audio_format_t out_fmt;    // format sent to the sink
    bool bitperfect;           // samples reach the sink unchanged (DSP bypass, no resample, hw volume)
    uint32_t dsp_flags;        // DSP_FLAG_* incl. DSP_FLAG_RESAMPLE
    float volume_db;           // current volume (hardware or software)
    float volume_max_db;       // user limit (hearing protection)
    bool shuffle;
    repeat_mode_t repeat;
    uint32_t sleep_left_s;     // 0 = off
    uint32_t underruns;
    char sink_name[16];
    char sink_detail[48];
} player_status_t;

typedef struct {
    audio_sink_t *sink;           // may be NULL at start; set later with player_set_sink
    library_t *library;           // optional: faster metadata and RG from the index
    // Open a stream for a path (platform: readahead buffer in PSRAM). NULL = file stream.
    core_stream_t *(*open_stream)(const char *path, void *user);
    void *open_stream_user;
    const char *state_dir;        // resume state, queue.m3u8, .scrobbler.log live here
    bool scrobble_log;            // write Rockbox-format .scrobbler.log
    float volume_default_db;
    float volume_max_db;
    float volume_step_db;         // default 1.0
} player_config_t;

typedef struct player player_t;

player_t *player_create(const player_config_t *cfg);
void player_destroy(player_t *p);

// ---- commands (any thread) -------------------------------------------------
// Replace the queue and start playing items[start]. shuffle=true shuffles the
// queue but keeps items[start] first.
void player_cmd_play_items(player_t *p, const queue_item_t *items, uint32_t n, uint32_t start, bool shuffle);
void player_cmd_play_tracks(player_t *p, const lib_id_t *ids, uint32_t n, uint32_t start, bool shuffle);
void player_cmd_enqueue(player_t *p, const queue_item_t *items, uint32_t n, bool play_next);
void player_cmd_queue_remove(player_t *p, uint32_t index);
void player_cmd_queue_jump(player_t *p, uint32_t index);
void player_cmd_queue_clear(player_t *p);
void player_cmd_toggle_pause(player_t *p);
void player_cmd_pause(player_t *p);
void player_cmd_resume(player_t *p);
void player_cmd_stop(player_t *p);
void player_cmd_next(player_t *p);
void player_cmd_prev(player_t *p);           // restart the track if more than 3 s played
void player_cmd_seek_ms(player_t *p, uint32_t ms);
void player_cmd_seek_relative_ms(player_t *p, int32_t delta_ms);
void player_cmd_set_volume_db(player_t *p, float db);
void player_cmd_volume_step(player_t *p, int steps);
void player_cmd_set_shuffle(player_t *p, bool on);
void player_cmd_set_repeat(player_t *p, repeat_mode_t mode);
void player_cmd_set_dsp(player_t *p, const dsp_config_t *cfg);
void player_cmd_set_gapless(player_t *p, bool on);
void player_cmd_set_sleep_timer(player_t *p, uint32_t minutes);  // 0 = off; fades out over 30 s
void player_cmd_set_volume_limit(player_t *p, float max_db);
// Switch output (mode change). The player stops writing to the old sink, closes it
// and continues on the new one from the same position. NULL = no output (paused).
void player_cmd_set_sink(player_t *p, audio_sink_t *sink);

// ---- queries (any thread, copies under lock) ---------------------------------
void player_get_status(player_t *p, player_status_t *out);
uint32_t player_queue_count(player_t *p);
int player_queue_get(player_t *p, uint32_t index, queue_item_t *out);  // display order

// ---- persistence -------------------------------------------------------------
// Save queue (queue.m3u8), index, position, volume, shuffle/repeat to state_dir.
int player_save_state(player_t *p);
// Load state; starts paused at the saved position unless autoplay.
int player_restore_state(player_t *p, bool autoplay);

// ---- audio thread -------------------------------------------------------------
// One iteration. Returns frames written to the sink, 0 when idle (stopped/paused/no
// sink): the caller should then wait for a command (player_wait_hint_ms()).
int32_t player_run_once(player_t *p);
uint32_t player_wait_hint_ms(player_t *p);
// Frames the audio thread tries to decode per iteration (default 1024).
void player_set_chunk_frames(player_t *p, uint32_t frames);

#ifdef __cplusplus
}
#endif
