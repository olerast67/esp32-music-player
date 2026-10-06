// SPDX-License-Identifier: Apache-2.0
// Fake player: the whole core/player.h API over the demo catalogue. Commands act
// immediately and post the same events as the real engine; position advances with
// the fake clock (fake_player_advance). No audio is produced.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/events.h"
#include "fake.h"

#define VOL_MIN_DB (-80.0f)

struct player {
    queue_item_t *q, *orig;
    uint32_t n, cap;
    uint32_t index;
    player_state_t state;
    uint32_t pos_ms;
    float vol_db, vol_max_db, vol_step;
    bool shuffle, gapless;
    repeat_mode_t repeat;
    uint32_t sleep_left_ms;
    dsp_config_t dsp;
    output_mode_t mode;
    bool bt_connected;
    uint32_t pos_event_ms;
    uint32_t rng;
    audio_sink_t *sink;
};

static player_t *s_instance;

player_t *fake_player_instance(void) { return s_instance; }

static void post(core_event_type_t t, int32_t a) { core_event_post_simple(t, a, 0); }

static uint32_t rnd(player_t *p) {
    p->rng = p->rng * 1664525u + 1013904223u;
    return p->rng >> 8;
}

static bool reserve(player_t *p, uint32_t n) {
    if (n <= p->cap) return true;
    uint32_t cap = p->cap ? p->cap : 64;
    while (cap < n) cap *= 2;
    if (cap > PLAYER_QUEUE_MAX) cap = PLAYER_QUEUE_MAX;
    if (n > cap) return false;
    queue_item_t *q = realloc(p->q, cap * sizeof *q);
    if (!q) return false;
    p->q = q;
    queue_item_t *o = realloc(p->orig, cap * sizeof *o);
    if (!o) return false;
    p->orig = o;
    p->cap = cap;
    return true;
}

player_t *player_create(const player_config_t *cfg) {
    player_t *p = calloc(1, sizeof *p);
    if (!p) return NULL;
    p->vol_db = cfg ? cfg->volume_default_db : -20.0f;
    p->vol_max_db = cfg ? cfg->volume_max_db : 0.0f;
    p->vol_step = (cfg && cfg->volume_step_db > 0.0f) ? cfg->volume_step_db : 1.0f;
    p->sink = cfg ? cfg->sink : NULL;
    p->gapless = true;
    p->rng = 12345u;
    dsp_config_defaults(&p->dsp);
    s_instance = p;
    return p;
}

void player_destroy(player_t *p) {
    if (!p) return;
    if (s_instance == p) s_instance = NULL;
    free(p->q);
    free(p->orig);
    free(p);
}

// ---- current track helpers ---------------------------------------------------------
static const fake_track_t *item_track(const queue_item_t *it) {
    if (it->track_id != LIB_ID_NONE) return fake_track(it->track_id);
    lib_id_t id = fake_track_by_path(it->path);
    return id == LIB_ID_NONE ? NULL : fake_track(id);
}

static uint32_t item_duration(const queue_item_t *it) {
    if (it->end_ms > it->start_ms) return it->end_ms - it->start_ms;
    const fake_track_t *t = item_track(it);
    if (it->start_ms) return 600000u;  // last CUE track: until the end of the image
    return t ? t->duration_ms : 180000u;
}

static void shuffle_range(player_t *p, uint32_t from) {
    for (uint32_t i = p->n; i > from + 1; i--) {
        uint32_t j = from + rnd(p) % (i - from);
        queue_item_t tmp = p->q[i - 1];
        p->q[i - 1] = p->q[j];
        p->q[j] = tmp;
    }
}

static void start_track(player_t *p, uint32_t index, bool play) {
    p->index = index;
    p->pos_ms = 0;
    p->pos_event_ms = 0;
    if (play) p->state = PLAYER_PLAYING;
    post(EV_TRACK_CHANGED, (int32_t)index);
    post(EV_PLAYER_STATE, p->state);
}

// ---- commands -----------------------------------------------------------------------
void player_cmd_play_items(player_t *p, const queue_item_t *items, uint32_t n, uint32_t start, bool shuffle) {
    if (!p || !items || n == 0) return;
    if (n > PLAYER_QUEUE_MAX) n = PLAYER_QUEUE_MAX;
    if (!reserve(p, n)) return;
    memcpy(p->q, items, n * sizeof *items);
    memcpy(p->orig, items, n * sizeof *items);
    p->n = n;
    if (start >= n) start = 0;
    p->shuffle = shuffle;
    if (shuffle) {
        queue_item_t first = p->q[start];
        p->q[start] = p->q[0];
        p->q[0] = first;
        shuffle_range(p, 1);
        start = 0;
    }
    post(EV_QUEUE_CHANGED, (int32_t)n);
    start_track(p, start, true);
}

void player_cmd_play_tracks(player_t *p, const lib_id_t *ids, uint32_t n, uint32_t start, bool shuffle) {
    if (!p || !ids || n == 0) return;
    if (n > PLAYER_QUEUE_MAX) n = PLAYER_QUEUE_MAX;
    queue_item_t *items = calloc(n, sizeof *items);
    if (!items) return;
    for (uint32_t i = 0; i < n; i++) items[i].track_id = ids[i];
    player_cmd_play_items(p, items, n, start, shuffle);
    free(items);
}

void player_cmd_enqueue(player_t *p, const queue_item_t *items, uint32_t n, bool play_next) {
    if (!p || !items || n == 0) return;
    if (p->n + n > PLAYER_QUEUE_MAX) n = PLAYER_QUEUE_MAX - p->n;
    if (n == 0 || !reserve(p, p->n + n)) return;
    bool was_empty = p->n == 0;
    uint32_t at = (play_next && !was_empty) ? p->index + 1 : p->n;
    memmove(&p->q[at + n], &p->q[at], (p->n - at) * sizeof *p->q);
    memcpy(&p->q[at], items, n * sizeof *items);
    memcpy(&p->orig[p->n], items, n * sizeof *items);
    p->n += n;
    post(EV_QUEUE_CHANGED, (int32_t)p->n);
    if (was_empty) start_track(p, 0, false);
}

void player_cmd_queue_remove(player_t *p, uint32_t index) {
    if (!p || index >= p->n) return;
    memmove(&p->q[index], &p->q[index + 1], (p->n - index - 1) * sizeof *p->q);
    p->n--;
    if (p->n == 0) {
        p->state = PLAYER_STOPPED;
        p->index = 0;
        p->pos_ms = 0;
        post(EV_QUEUE_CHANGED, 0);
        post(EV_PLAYER_STATE, p->state);
        return;
    }
    post(EV_QUEUE_CHANGED, (int32_t)p->n);
    if (index < p->index) {
        p->index--;
    } else if (index == p->index) {
        if (p->index >= p->n) p->index = p->n - 1;
        start_track(p, p->index, false);
    }
}

void player_cmd_queue_jump(player_t *p, uint32_t index) {
    if (!p || index >= p->n) return;
    start_track(p, index, true);
}

void player_cmd_queue_clear(player_t *p) {
    if (!p) return;
    p->n = 0;
    p->index = 0;
    p->pos_ms = 0;
    p->state = PLAYER_STOPPED;
    post(EV_QUEUE_CHANGED, 0);
    post(EV_PLAYER_STATE, p->state);
}

void player_cmd_toggle_pause(player_t *p) {
    if (!p || p->n == 0) return;
    p->state = p->state == PLAYER_PLAYING ? PLAYER_PAUSED : PLAYER_PLAYING;
    post(EV_PLAYER_STATE, p->state);
}

void player_cmd_pause(player_t *p) {
    if (!p || p->state != PLAYER_PLAYING) return;
    p->state = PLAYER_PAUSED;
    post(EV_PLAYER_STATE, p->state);
}

void player_cmd_resume(player_t *p) {
    if (!p || p->n == 0) return;
    p->state = PLAYER_PLAYING;
    post(EV_PLAYER_STATE, p->state);
}

void player_cmd_stop(player_t *p) {
    if (!p) return;
    p->state = PLAYER_STOPPED;
    p->pos_ms = 0;
    post(EV_PLAYER_STATE, p->state);
}

void player_cmd_next(player_t *p) {
    if (!p || p->n == 0) return;
    if (p->index + 1 < p->n)
        start_track(p, p->index + 1, p->state == PLAYER_PLAYING);
    else if (p->repeat == REPEAT_ALL)
        start_track(p, 0, p->state == PLAYER_PLAYING);
}

void player_cmd_prev(player_t *p) {
    if (!p || p->n == 0) return;
    if (p->pos_ms > 3000 || p->index == 0) {
        p->pos_ms = 0;
        post(EV_POSITION, 0);
        return;
    }
    start_track(p, p->index - 1, p->state == PLAYER_PLAYING);
}

void player_cmd_seek_ms(player_t *p, uint32_t ms) {
    if (!p || p->n == 0) return;
    uint32_t dur = item_duration(&p->q[p->index]);
    p->pos_ms = ms < dur ? ms : dur - 1;
    post(EV_POSITION, (int32_t)p->pos_ms);
}

void player_cmd_seek_relative_ms(player_t *p, int32_t delta_ms) {
    if (!p || p->n == 0) return;
    int64_t pos = (int64_t)p->pos_ms + delta_ms;
    if (pos < 0) pos = 0;
    player_cmd_seek_ms(p, (uint32_t)pos);
}

static void set_volume(player_t *p, float db) {
    if (db > p->vol_max_db) db = p->vol_max_db;
    if (db < VOL_MIN_DB) db = VOL_MIN_DB;
    p->vol_db = db;
    core_event_t ev;
    memset(&ev, 0, sizeof ev);
    ev.type = EV_VOLUME;
    ev.f = db;
    core_event_post(&ev);
}

void player_cmd_set_volume_db(player_t *p, float db) {
    if (p) set_volume(p, db);
}

void player_cmd_volume_step(player_t *p, int steps) {
    if (p) set_volume(p, p->vol_db + (float)steps * p->vol_step);
}

void player_cmd_set_shuffle(player_t *p, bool on) {
    if (!p || p->shuffle == on) return;
    p->shuffle = on;
    if (p->n == 0) return;
    if (on) {
        // Keep the current track first, shuffle the rest after it.
        queue_item_t cur = p->q[p->index];
        memmove(&p->q[1], &p->q[0], p->index * sizeof *p->q);
        p->q[0] = cur;
        p->index = 0;
        shuffle_range(p, 1);
    } else {
        // Restore the original order and find the current track in it.
        queue_item_t cur = p->q[p->index];
        memcpy(p->q, p->orig, p->n * sizeof *p->q);
        for (uint32_t i = 0; i < p->n; i++) {
            if (p->q[i].track_id == cur.track_id && strcmp(p->q[i].path, cur.path) == 0 &&
                p->q[i].start_ms == cur.start_ms) {
                p->index = i;
                break;
            }
        }
    }
    post(EV_QUEUE_CHANGED, (int32_t)p->n);
}

void player_cmd_set_repeat(player_t *p, repeat_mode_t mode) {
    if (p) p->repeat = mode;
    post(EV_PLAYER_STATE, p ? p->state : 0);
}

void player_cmd_set_dsp(player_t *p, const dsp_config_t *cfg) {
    if (p && cfg) p->dsp = *cfg;
}

void player_cmd_set_gapless(player_t *p, bool on) {
    if (p) p->gapless = on;
}

void player_cmd_set_sleep_timer(player_t *p, uint32_t minutes) {
    if (!p) return;
    p->sleep_left_ms = minutes * 60000u;
    post(EV_SLEEP_TIMER, (int32_t)(minutes * 60u));
}

void player_cmd_set_volume_limit(player_t *p, float max_db) {
    if (!p) return;
    p->vol_max_db = max_db;
    if (p->vol_db > max_db) set_volume(p, max_db);
}

void player_cmd_set_sink(player_t *p, audio_sink_t *sink) {
    if (p) p->sink = sink;
}

// ---- queries --------------------------------------------------------------------------
void player_get_status(player_t *p, player_status_t *out) {
    if (!out) return;
    memset(out, 0, sizeof *out);
    out->track_id = LIB_ID_NONE;
    if (!p) return;
    out->state = p->state;
    out->queue_length = p->n;
    out->queue_index = p->index;
    out->volume_db = p->vol_db;
    out->volume_max_db = p->vol_max_db;
    out->shuffle = p->shuffle;
    out->repeat = p->repeat;
    out->sleep_left_s = (p->sleep_left_ms + 999u) / 1000u;
    core_strlcpy(out->sink_name, p->mode == OUTPUT_MODE_BLUETOOTH ? "bluetooth" : "wired", sizeof out->sink_name);
    if (p->n == 0) return;
    const queue_item_t *it = &p->q[p->index];
    const fake_track_t *t = item_track(it);
    out->position_ms = p->pos_ms;
    out->duration_ms = item_duration(it);
    if (t) {
        const fake_album_t *a = fake_album(t->album);
        core_strlcpy(out->path, t->path, sizeof out->path);
        core_strlcpy(out->title, t->title, sizeof out->title);
        core_strlcpy(out->artist, t->artist, sizeof out->artist);
        core_strlcpy(out->album, a->title, sizeof out->album);
        out->year = a->year;
        out->track_no = t->track_no;
        out->track_id = it->track_id;  // like the engine: a path entry keeps LIB_ID_NONE
        out->cover_offset = a->has_cover ? 4096u : 0u;
        out->cover_size = a->has_cover ? 65536u : 0u;
        out->codec = a->codec;
        out->bitrate_kbps = a->kbps;
        out->src_fmt = a->fmt;
    } else {
        core_strlcpy(out->path, it->path, sizeof out->path);
        const char *base = core_path_basename(it->path);
        core_strlcpy(out->title, base, sizeof out->title);
        char *dot = strrchr(out->title, '.');
        if (dot && dot != out->title) *dot = '\0';
        out->codec = codec_from_extension(core_path_ext(it->path));
        out->src_fmt.sample_rate = 44100;
        out->src_fmt.bits = 16;
        out->src_fmt.channels = 2;
    }
    uint32_t flags = 0;
    if (p->dsp.eq_enabled) flags |= DSP_FLAG_EQ;
    if (p->dsp.rg_mode != RG_OFF) flags |= DSP_FLAG_RG;
    if (p->dsp.crossfeed_enabled) flags |= DSP_FLAG_CROSSFEED;
    if (out->src_fmt.dop) flags = 0;  // DoP bypasses everything
    if (p->mode == OUTPUT_MODE_BLUETOOTH) {
        uint32_t rate = (out->src_fmt.sample_rate % 48000u == 0) ? 48000u : 44100u;
        out->out_fmt.sample_rate = rate;
        out->out_fmt.bits = 16;
        out->out_fmt.channels = 2;
        if (out->src_fmt.sample_rate != rate || out->src_fmt.dop) flags |= DSP_FLAG_RESAMPLE;
        flags |= DSP_FLAG_DITHER;
        out->bitperfect = false;
        core_strlcpy(out->sink_detail, p->bt_connected ? "SBC-XQ 452 kbps" : "", sizeof out->sink_detail);
    } else {
        out->out_fmt = out->src_fmt;
        out->bitperfect = (flags & (DSP_FLAG_EQ | DSP_FLAG_RG | DSP_FLAG_CROSSFEED)) == 0;
        core_strlcpy(out->sink_detail, "CS43131", sizeof out->sink_detail);
    }
    out->dsp_flags = flags;
}

uint32_t player_queue_count(player_t *p) { return p ? p->n : 0; }

int player_queue_get(player_t *p, uint32_t index, queue_item_t *out) {
    if (!p || !out || index >= p->n) return CORE_ENOTFOUND;
    *out = p->q[index];
    return CORE_OK;
}

int player_save_state(player_t *p) { return p ? CORE_OK : CORE_EINVAL; }
int player_restore_state(player_t *p, bool autoplay) {
    (void)autoplay;
    return p ? CORE_OK : CORE_EINVAL;
}

int32_t player_run_once(player_t *p) {
    (void)p;
    return 0;
}
uint32_t player_wait_hint_ms(player_t *p) {
    (void)p;
    return 100;
}
void player_set_chunk_frames(player_t *p, uint32_t frames) {
    (void)p;
    (void)frames;
}

// ---- simulation ---------------------------------------------------------------------------
void fake_player_apply_settings(const settings_t *s, bool bt_connected) {
    player_t *p = s_instance;
    if (!p || !s) return;
    p->dsp = s->dsp;
    p->gapless = s->gapless;
    p->mode = s->mode;
    p->bt_connected = bt_connected;
    if (p->vol_max_db != s->volume_max_db) player_cmd_set_volume_limit(p, s->volume_max_db);
}

void fake_player_advance(uint32_t ms) {
    player_t *p = s_instance;
    if (!p) return;
    if (p->sleep_left_ms) {
        if (p->sleep_left_ms <= ms) {
            p->sleep_left_ms = 0;
            player_cmd_pause(p);
            post(EV_SLEEP_TIMER, 0);
        } else {
            p->sleep_left_ms -= ms;
        }
    }
    if (p->state != PLAYER_PLAYING || p->n == 0) return;
    p->pos_ms += ms;
    p->pos_event_ms += ms;
    uint32_t dur = item_duration(&p->q[p->index]);
    if (p->pos_ms >= dur) {
        if (p->repeat == REPEAT_ONE) {
            start_track(p, p->index, true);
        } else if (p->index + 1 < p->n) {
            start_track(p, p->index + 1, true);
        } else if (p->repeat == REPEAT_ALL) {
            start_track(p, 0, true);
        } else {
            p->state = PLAYER_STOPPED;
            p->pos_ms = 0;
            post(EV_PLAYER_STATE, p->state);
        }
        return;
    }
    if (p->pos_event_ms >= 1000u) {
        p->pos_event_ms = 0;
        post(EV_POSITION, (int32_t)p->pos_ms);
    }
}
