// SPDX-License-Identifier: Apache-2.0
// Now Playing: cover (or a generated placeholder), title, artist, album, position in
// the queue, progress with times, volume and the active processing. The wheel
// changes volume or seeks (setting; a short press on the centre swaps it for the
// visit); a long press opens the quick menu.
#include "ui_priv.h"

#define COVER 144
#define COVER_X UI_PAD
#define COVER_Y 8
#define COL_X (COVER_X + COVER + 12)
#define COL_W (UI_WIDTH - UI_PAD - COL_X)
#define BAR_Y 166
#define BAR_H 4
#define TIMES_Y 174
#define BOTTOM_Y 196
#define SEEK_STEP_MS 5000

typedef struct {
    lv_obj_t *empty;
    lv_obj_t *cover_box, *cover_img, *cover_letter;
    lv_obj_t *title, *artist, *album, *pos;
    lv_obj_t *bar, *fill, *t_left, *t_right, *t_mid;
    lv_obj_t *vol_icon, *vol;
    lv_obj_t *badges[3];
    lv_obj_t *shuffle, *repeat, *repeat_one;
    // cached state
    uint32_t track_sig;
    bool track_sig_valid;
    uint32_t shown_sec, shown_dur, fill_w;
    int shown_state;
    float shown_vol;
    uint32_t shown_flags;
    bool seek_mode;
    bool has_track;
} np_st_t;

// ---------------------------------------------------------------------------
// Cover cache (one image, kept across visits)
// ---------------------------------------------------------------------------
// load_cover never blocks (ui_model.h): it returns the picture when the platform has
// already decoded it, else it queues a decode in the background and the platform posts
// EV_COVER_READY when that is over. The placeholder is shown meanwhile.
//
//   NONE --request--> WAIT --EV_COVER_READY a=1, load_cover true--> OK
//                       \---EV_COVER_READY a=0----------------------> NO (placeholder)
//
// A new album starts at NONE; WAIT and NO ask once more when Now Playing opens.
//
// The cache holds one album. Every load_cover call for it counts, and after
// COVER_CALLS_MAX the album keeps its placeholder, so a platform that keeps answering
// "ready" without an image can never make the UI ask in a loop.
#define COVER_CALLS_MAX 4

typedef enum { COVER_NONE = 0, COVER_WAIT, COVER_OK, COVER_NO } cover_state_t;

static uint16_t *s_cover_px;
static lv_image_dsc_t s_cover_dsc;
static char s_cover_key[CORE_PATH_MAX + 24];
static cover_state_t s_cover_state;
static uint8_t s_cover_calls;  // load_cover calls for s_cover_key
// The track the pending request is for: a track of the album in s_cover_key.
static char s_cover_path[CORE_PATH_MAX];
static uint64_t s_cover_offset;
static uint32_t s_cover_size;

// Tracks of one album share the picture: the folder (cover.jpg) and the size of the
// embedded image identify it, so an album is decoded once instead of at every track.
static void cover_key(const player_status_t *ps, char *key, size_t n) {
    char dir[CORE_PATH_MAX];
    core_path_dirname(ps->path, dir, sizeof dir);
    snprintf(key, n, "%s#%lu", dir, ps->cover_offset ? (unsigned long)ps->cover_size : 0ul);
}

// Asks the platform for the picture of the pending request. Non-blocking.
static bool cover_fetch(void) {
    const ui_model_t *m = ui_model();
    if (!m->load_cover || !s_cover_px || s_cover_calls >= COVER_CALLS_MAX) {
        s_cover_state = COVER_NO;
        return false;
    }
    s_cover_calls++;
    if (!m->load_cover(s_cover_path, s_cover_offset, s_cover_size, s_cover_px, COVER)) {
        s_cover_state = COVER_WAIT;  // decoding in the background: EV_COVER_READY follows
        return false;
    }
    s_cover_state = COVER_OK;
    memset(&s_cover_dsc, 0, sizeof s_cover_dsc);
    s_cover_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    s_cover_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    s_cover_dsc.header.w = COVER;
    s_cover_dsc.header.h = COVER;
    s_cover_dsc.header.stride = COVER * 2;
    s_cover_dsc.data_size = COVER * COVER * 2;
    s_cover_dsc.data = (const uint8_t *)s_cover_px;
    return true;
}

// True when the picture of ps's album is in s_cover_px. With request = false (dark
// screen) it only looks: nothing is queued for a screen nobody sees.
static bool cover_lookup(const player_status_t *ps, bool request) {
    char key[sizeof s_cover_key];
    cover_key(ps, key, sizeof key);
    if (s_cover_state != COVER_NONE && strcmp(key, s_cover_key) == 0) return s_cover_state == COVER_OK;
    if (!request) return false;
    core_strlcpy(s_cover_key, key, sizeof s_cover_key);
    s_cover_state = COVER_NO;
    s_cover_calls = 0;
    if (!ui_model()->load_cover || !ps->path[0]) return false;
    if (!s_cover_px) {
        s_cover_px = core_malloc((size_t)COVER * COVER * sizeof(uint16_t));
        if (!s_cover_px) return false;
    }
    core_strlcpy(s_cover_path, ps->path, sizeof s_cover_path);
    s_cover_offset = ps->cover_offset;
    s_cover_size = ps->cover_size;
    return cover_fetch();
}

// The event names the track by its file name, cut to the size of the event text (maybe
// at a character boundary, so up to 3 bytes shorter).
static bool cover_event_matches(const char *text, const char *path) {
    const char *base = core_path_basename(path);
    size_t n = strlen(text);
    if (n == 0) return false;
    if (strcmp(text, base) == 0) return true;
    return n + 4 >= sizeof(((core_event_t *)0)->text) && strncmp(text, base, n) == 0;
}

// EV_COVER_READY, from ui_on_event for every screen state: the request may finish while
// Now Playing is covered by another screen or the display is dark. Copying a decoded
// picture costs no card access, so it is taken at once and shown when the screen is.
void ui_cover_ready(const core_event_t *ev) {
    // Another track's decode (a request this cache already replaced) changes nothing. Two
    // albums can share a file name ("01.flac"): such an event makes one extra call at most.
    if (!ev || s_cover_state != COVER_WAIT || !cover_event_matches(ev->text, s_cover_path)) return;
    if (!ev->a) {
        s_cover_state = COVER_NO;  // no usable picture: keep the placeholder, ask no more
        return;
    }
    cover_fetch();
}

void ui_cover_reset(void) {
    s_cover_state = COVER_NONE;
    s_cover_key[0] = '\0';
}

// Opening Now Playing asks once more for a picture still on its way (its EV_COVER_READY may
// have been lost in a full event queue) or one that came back without a picture: the platform
// answers a = 0 for a card error or a memory shortage too and tries again when asked again.
// A known "no picture" costs the platform a look into its RAM cache. COVER_CALLS_MAX bounds it.
static void cover_repoll(const player_status_t *ps) {
    char key[sizeof s_cover_key];
    cover_key(ps, key, sizeof key);
    if ((s_cover_state == COVER_WAIT || s_cover_state == COVER_NO) && strcmp(key, s_cover_key) == 0) cover_fetch();
}

// ---------------------------------------------------------------------------
// Building blocks
// ---------------------------------------------------------------------------
static lv_obj_t *lbl(lv_obj_t *parent, const lv_font_t *font, lv_color_t color) {
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_remove_style_all(l);
    lv_obj_set_scrollable(l, false);
    lv_obj_set_clickable(l, false);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, color, 0);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_CLIP);
    lv_label_set_text_static(l, "");
    return l;
}

static lv_obj_t *box(lv_obj_t *parent) {
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_scrollable(o, false);
    lv_obj_set_clickable(o, false);
    return o;
}

static int32_t baseline_y(const lv_font_t *font, int32_t base) {
    return base - (lv_font_get_line_height(font) - font->base_line);
}

static void np_build_track(np_st_t *st, lv_obj_t *root) {
    const ui_theme_colors_t *t = theme();
    st->cover_box = box(root);
    lv_obj_set_pos(st->cover_box, COVER_X, COVER_Y);
    lv_obj_set_size(st->cover_box, COVER, COVER);
    lv_obj_set_style_radius(st->cover_box, 10, 0);
    lv_obj_set_style_clip_corner(st->cover_box, true, 0);
    lv_obj_set_style_bg_opa(st->cover_box, LV_OPA_COVER, 0);
    st->cover_img = lv_image_create(st->cover_box);
    lv_obj_remove_style_all(st->cover_img);
    lv_obj_set_pos(st->cover_img, 0, 0);
    lv_obj_set_size(st->cover_img, COVER, COVER);
    lv_obj_set_hidden(st->cover_img, true);
    st->cover_letter = lbl(st->cover_box, UI_FONT_LETTER, t->text);

    st->title = lbl(root, UI_FONT_TITLE, t->text);
    st->artist = lbl(root, UI_FONT_BODY, t->text);
    st->album = lbl(root, UI_FONT_SMALL, t->text_dim);
    st->pos = lbl(root, UI_FONT_SMALL, t->text_dim);

    st->bar = box(root);
    lv_obj_set_pos(st->bar, UI_PAD, BAR_Y);
    lv_obj_set_size(st->bar, UI_WIDTH - 2 * UI_PAD, BAR_H);
    lv_obj_set_style_radius(st->bar, BAR_H / 2, 0);
    lv_obj_set_style_bg_color(st->bar, t->track, 0);
    lv_obj_set_style_bg_opa(st->bar, LV_OPA_COVER, 0);
    st->fill = box(st->bar);
    lv_obj_set_pos(st->fill, 0, 0);
    lv_obj_set_size(st->fill, 0, BAR_H);
    lv_obj_set_style_radius(st->fill, BAR_H / 2, 0);
    lv_obj_set_style_bg_color(st->fill, t->accent, 0);
    lv_obj_set_style_bg_opa(st->fill, LV_OPA_COVER, 0);

    st->t_left = lbl(root, UI_FONT_SMALL, t->text_dim);
    lv_obj_set_pos(st->t_left, UI_PAD, TIMES_Y);
    st->t_right = lbl(root, UI_FONT_SMALL, t->text_dim);
    lv_obj_set_style_text_align(st->t_right, LV_TEXT_ALIGN_RIGHT, 0);
    st->t_mid = lbl(root, UI_FONT_SMALL, t->text_dim);
    lv_obj_set_style_text_align(st->t_mid, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(st->t_mid, 140);
    lv_obj_set_pos(st->t_mid, (UI_WIDTH - 140) / 2, TIMES_Y);

    int32_t base = BOTTOM_Y + lv_font_get_line_height(UI_FONT_BODY) - UI_FONT_BODY->base_line;
    st->vol_icon = lbl(root, UI_FONT_BODY, t->text_dim);
    lv_obj_set_pos(st->vol_icon, UI_PAD, BOTTOM_Y);
    st->vol = lbl(root, UI_FONT_BODY, t->text);
    lv_obj_set_pos(st->vol, UI_PAD + 24, BOTTOM_Y);
    for (int i = 0; i < 3; i++) {
        st->badges[i] = lbl(root, UI_FONT_STATUS, t->text);
        lv_obj_set_style_radius(st->badges[i], 4, 0);
        lv_obj_set_style_pad_hor(st->badges[i], 5, 0);
        lv_obj_set_style_pad_ver(st->badges[i], 2, 0);
        lv_obj_set_style_border_width(st->badges[i], 1, 0);
        lv_obj_set_style_border_color(st->badges[i], t->text_dim, 0);
        lv_obj_set_y(st->badges[i], base - 15);
    }
    st->shuffle = lbl(root, UI_FONT_BODY, t->text_dim);
    lv_label_set_text_static(st->shuffle, ICON_SHUFFLE);
    lv_obj_set_y(st->shuffle, BOTTOM_Y);
    st->repeat = lbl(root, UI_FONT_BODY, t->text_dim);
    lv_label_set_text_static(st->repeat, ICON_REPEAT);
    lv_obj_set_y(st->repeat, BOTTOM_Y);
    st->repeat_one = lbl(root, UI_FONT_STATUS, t->accent);
    lv_label_set_text_static(st->repeat_one, "1");
    lv_obj_set_y(st->repeat_one, baseline_y(UI_FONT_STATUS, base) + 6);
}

// ---------------------------------------------------------------------------
// Updates
// ---------------------------------------------------------------------------
static void layout_texts(np_st_t *st, const player_status_t *ps) {
    char buf[2 * TAG_TEXT_MAX + 16];
    int32_t y = COVER_Y - 3;  // optical alignment of the cap height with the cover top
    const char *title = ps->title[0] ? ps->title : core_path_basename(ps->path);
    int lines = ui_text_wrap(UI_FONT_TITLE, title, COL_W, 2, buf, sizeof buf);
    ui_set_text(st->title, buf);
    lv_obj_set_pos(st->title, COL_X, y);
    lv_obj_set_width(st->title, COL_W + 4);
    lv_obj_set_style_text_line_space(st->title, -1, 0);
    y += lines * (lv_font_get_line_height(UI_FONT_TITLE) - 1) + 6;

    ui_text_fit(UI_FONT_BODY, ps->artist[0] ? ps->artist : tr(TR_UNKNOWN_ARTIST), COL_W, buf, sizeof buf);
    ui_set_text(st->artist, buf);
    lv_obj_set_pos(st->artist, COL_X, y);
    lv_obj_set_width(st->artist, COL_W + 2);
    y += lv_font_get_line_height(UI_FONT_BODY) + 2;

    char album[TAG_TEXT_MAX + 16];
    if (ps->album[0] && ps->year)
        snprintf(album, sizeof album, "%s " UI_MIDDOT " %u", ps->album, (unsigned)ps->year);
    else if (ps->album[0])
        core_strlcpy(album, ps->album, sizeof album);
    else if (ps->year)
        snprintf(album, sizeof album, "%u", (unsigned)ps->year);
    else
        album[0] = '\0';
    ui_text_wrap(UI_FONT_SMALL, album, COL_W, 2, buf, sizeof buf);
    ui_set_text(st->album, buf);
    lv_obj_set_pos(st->album, COL_X, y);
    lv_obj_set_width(st->album, COL_W + 2);

    if (ps->queue_length > 0) {
        char a[16], b[16];
        snprintf(a, sizeof a, "%u", (unsigned)(ps->queue_index + 1));
        tr_number(ps->queue_length, b, sizeof b);
        snprintf(buf, sizeof buf, tr(TR_TRACK_OF_FMT), a, b);
    } else {
        buf[0] = '\0';
    }
    ui_set_text(st->pos, buf);
    lv_obj_set_pos(st->pos, COL_X, COVER_Y + COVER - lv_font_get_line_height(UI_FONT_SMALL) + 3);
}

// The picture when it is ready, else the placeholder. Never waits for a decoder: a picture
// that is not ready yet arrives with EV_COVER_READY (np_event).
static void update_cover(np_st_t *st, const player_status_t *ps) {
    const ui_theme_colors_t *t = theme();
    bool ok = cover_lookup(ps, ui_screen_is_on());
    if (ok) {
        lv_image_set_src(st->cover_img, &s_cover_dsc);
        lv_obj_invalidate(st->cover_img);
        lv_obj_set_hidden(st->cover_img, false);
        lv_obj_set_hidden(st->cover_letter, true);
        return;
    }
    // Placeholder: a calm colour per album and its first letter.
    const char *name = ps->album[0] ? ps->album : (ps->title[0] ? ps->title : core_path_basename(ps->path));
    lv_obj_set_hidden(st->cover_img, true);
    lv_obj_set_style_bg_color(st->cover_box, theme_cover_color(ui_hash(name)), 0);
    char letter[5];
    ui_letter_utf8(ui_text_letter(name), letter);
    ui_set_text(st->cover_letter, letter);
    lv_obj_set_style_text_color(st->cover_letter, t->dark ? lv_color_hex(0xF2F3F5) : t->text, 0);
    lv_obj_set_style_text_opa(st->cover_letter, LV_OPA_80, 0);
    lv_obj_set_hidden(st->cover_letter, false);
    lv_obj_align(st->cover_letter, LV_ALIGN_CENTER, 0, 0);
}

static void update_progress(np_st_t *st, const player_status_t *ps, bool force) {
    uint32_t pos = ps->position_ms, dur = ps->duration_ms;
    if (dur && pos > dur) pos = dur;
    int32_t bar_w = UI_WIDTH - 2 * UI_PAD;
    uint32_t w = dur ? (uint32_t)((uint64_t)pos * (uint32_t)bar_w / dur) : 0;
    if (force || w != st->fill_w) {
        st->fill_w = w;
        lv_obj_set_width(st->fill, (int32_t)w);
    }
    uint32_t sec = pos / 1000u;
    if (!force && sec == st->shown_sec && dur == st->shown_dur) return;
    st->shown_sec = sec;
    st->shown_dur = dur;
    char a[24], b[24];
    tr_duration(pos, a, sizeof a);
    if (dur) {
        char r[20];
        tr_duration(dur - (sec * 1000u < dur ? sec * 1000u : dur), r, sizeof r);
        snprintf(b, sizeof b, UI_MINUS "%s", r);
    } else {
        b[0] = '\0';
    }
    ui_set_text(st->t_left, a);
    ui_set_text(st->t_right, b);
    int32_t rw = ui_text_width(UI_FONT_SMALL, b);
    lv_obj_set_width(st->t_right, rw + 1);
    lv_obj_set_pos(st->t_right, UI_WIDTH - UI_PAD - rw, TIMES_Y);
}

static void update_mode_colors(np_st_t *st) {
    const ui_theme_colors_t *t = theme();
    lv_obj_set_style_text_color(st->t_left, st->seek_mode ? t->text : t->text_dim, 0);
    lv_obj_set_style_text_color(st->t_right, st->seek_mode ? t->text : t->text_dim, 0);
    lv_obj_set_height(st->bar, st->seek_mode ? BAR_H + 2 : BAR_H);
    lv_obj_set_y(st->bar, st->seek_mode ? BAR_Y - 1 : BAR_Y);
    lv_obj_set_height(st->fill, st->seek_mode ? BAR_H + 2 : BAR_H);
    lv_obj_set_style_text_color(st->vol, st->seek_mode ? t->text_dim : t->text, 0);
}

static void update_bottom(np_st_t *st, const player_status_t *ps, bool force) {
    const ui_theme_colors_t *t = theme();
    uint32_t flags = (ps->dsp_flags & (DSP_FLAG_EQ | DSP_FLAG_RG | DSP_FLAG_CROSSFEED)) | (ps->shuffle ? 0x100u : 0) |
                     ((uint32_t)ps->repeat << 9) | ((uint32_t)ps->state << 12);
    float vol = ps->volume_db;
    if (!force && flags == st->shown_flags && vol == st->shown_vol) return;
    st->shown_flags = flags;
    st->shown_vol = vol;

    char vbuf[32];
    ui_fmt_db(vol, vbuf, sizeof vbuf);
    ui_set_text(st->vol, vbuf);
    ui_set_text(st->vol_icon, vol <= -60.0f ? ICON_VOL_OFF : (vol < -30.0f ? ICON_VOL_DOWN : ICON_VOL_UP));

    // Right to left: repeat, shuffle, then the processing badges.
    int32_t x = UI_WIDTH - UI_PAD;
    bool one = ps->repeat == REPEAT_ONE;
    if (one) {
        x -= ui_text_width(UI_FONT_STATUS, "1");
        lv_obj_set_x(st->repeat_one, x);
        lv_obj_set_hidden(st->repeat_one, false);
        x -= 1;
    } else {
        lv_obj_set_hidden(st->repeat_one, true);
    }
    x -= ui_text_width(UI_FONT_BODY, ICON_REPEAT);
    lv_obj_set_x(st->repeat, x);
    lv_obj_set_style_text_color(st->repeat, ps->repeat != REPEAT_OFF ? t->accent : t->icon_off, 0);
    x -= 12 + ui_text_width(UI_FONT_BODY, ICON_SHUFFLE);
    lv_obj_set_x(st->shuffle, x);
    lv_obj_set_style_text_color(st->shuffle, ps->shuffle ? t->accent : t->icon_off, 0);
    x -= 14;
    static const struct {
        uint32_t flag;
        tr_id_t text;
    } names[3] = {{DSP_FLAG_CROSSFEED, TR_CROSSFEED_SHORT}, {DSP_FLAG_RG, TR_RG_SHORT}, {DSP_FLAG_EQ, TR_EQ_SHORT}};
    for (int i = 0; i < 3; i++) {
        lv_obj_t *b = st->badges[i];
        if (!(ps->dsp_flags & names[i].flag)) {
            lv_obj_set_hidden(b, true);
            continue;
        }
        const char *txt = tr(names[i].text);
        ui_set_text(b, txt);
        int32_t w = ui_text_width(UI_FONT_STATUS, txt) + 12;
        x -= w;
        lv_obj_set_x(b, x);
        lv_obj_set_style_text_color(b, t->text_dim, 0);
        lv_obj_set_style_border_color(b, t->track, 0);
        lv_obj_set_hidden(b, false);
        x -= 6;
    }
    // Paused: say so between the times.
    ui_set_text(st->t_mid, ps->state == PLAYER_PAUSED ? tr(TR_PAUSED) : "");
}

static void np_update(np_st_t *st, bool force) {
    const player_status_t *ps = ui_status();
    if (!st->has_track) return;
    // Signature of everything the upper part shows; redraw it only when it changes.
    uint32_t sig = ui_hash(ps->path);
    sig = sig * 31u + ui_hash(ps->title);
    sig = sig * 31u + ui_hash(ps->artist);
    sig = sig * 31u + ui_hash(ps->album);
    sig = sig * 31u + ps->year;
    sig = sig * 31u + ps->queue_index;
    sig = sig * 31u + ps->queue_length;
    if (force || !st->track_sig_valid || sig != st->track_sig) {
        st->track_sig = sig;
        st->track_sig_valid = true;
        layout_texts(st, ps);
        update_cover(st, ps);
        force = true;
    }
    update_progress(st, ps, force);
    update_bottom(st, ps, force);
}

// ---------------------------------------------------------------------------
// Quick menu
// ---------------------------------------------------------------------------
enum { QM_BRIGHT = 1, QM_SHUFFLE, QM_REPEAT, QM_EQ, QM_SLEEP, QM_PLAYLIST, QM_ARTIST, QM_ALBUM, QM_PATH };

// Library id of the playing track. Folders and playlists queue plain paths (a long playlist
// is not looked up entry by entry), so such a track is found by its path here, once, when
// the user opens the menu or picks an entry of it.
static lib_id_t quick_track_id(const player_status_t *ps) {
    library_t *lib = ui_library();
    if (!lib || !ps->queue_length) return LIB_ID_NONE;
    if (ps->track_id != LIB_ID_NONE) return ps->track_id;
    return ps->path[0] ? library_find_path(lib, ps->path) : LIB_ID_NONE;
}

static const char *repeat_text(repeat_mode_t r) {
    return tr(r == REPEAT_ALL ? TR_REPEAT_ALL : r == REPEAT_ONE ? TR_REPEAT_ONE : TR_REPEAT_OFF);
}

static void quick_cb(void *user, int id, ui_sheet_item_t *item) {
    (void)user;
    player_t *p = ui_player();
    settings_t *s = ui_settings();
    const player_status_t *ps = ui_status();
    switch (id) {
    case QM_BRIGHT:
        ui_menu_number_open(&ui_num_brightness);
        break;
    case QM_SHUFFLE:
        if (p) player_cmd_set_shuffle(p, !ps->shuffle);
        if (s) {
            s->shuffle = !ps->shuffle;
            ui_settings_save();
        }
        item->on = !ps->shuffle;
        ui_status_refresh();
        break;
    case QM_REPEAT: {
        repeat_mode_t r = ps->repeat == REPEAT_OFF ? REPEAT_ALL : ps->repeat == REPEAT_ALL ? REPEAT_ONE : REPEAT_OFF;
        if (p) player_cmd_set_repeat(p, r);
        if (s) {
            s->repeat = r;
            ui_settings_save();
        }
        core_strlcpy(item->value, repeat_text(r), sizeof item->value);
        ui_status_refresh();
        break;
    }
    case QM_EQ:
        if (s) {
            s->dsp.eq_enabled = !s->dsp.eq_enabled;
            ui_settings_save();
            item->on = s->dsp.eq_enabled;
        }
        break;
    case QM_SLEEP:
        ui_menu_choice_open(&ui_choice_sleep);
        break;
    case QM_PLAYLIST:
        ui_add_current_to_playlist();
        break;
    case QM_ARTIST:
    case QM_ALBUM: {
        library_t *lib = ui_library();
        lib_id_t track = quick_track_id(ps);
        lib_track_t *t = core_malloc(sizeof *t);
        if (lib && t && track != LIB_ID_NONE && library_get_track(lib, track, t) == CORE_OK) {
            if (id == QM_ARTIST)
                ui_open_library(LIB_VIEW_ARTIST_ALBUMS, t->artist_id,
                                t->tags.album_artist[0] ? t->tags.album_artist
                                                        : (t->tags.artist[0] ? t->tags.artist : tr(TR_UNKNOWN_ARTIST)),
                                t->album_id);
            else
                ui_open_library(LIB_VIEW_ALBUM_TRACKS, t->album_id,
                                t->tags.album[0] ? t->tags.album : tr(TR_UNKNOWN_ALBUM), track);
        }
        core_free(t);
        break;
    }
    case QM_PATH:
        ui_push(&scr_signal_ops, NULL);
        break;
    default:
        break;
    }
}

static void open_quick_menu(void) {
    const player_status_t *ps = ui_status();
    const settings_t *s = ui_settings();
    ui_sheet_item_t it[9];
    memset(it, 0, sizeof it);
    uint32_t n = 0;
#define ITEM(ic, t, i)                                               \
    do {                                                             \
        it[n].icon = ic;                                             \
        core_strlcpy(it[n].text, tr(t), sizeof it[n].text);          \
        it[n].id = i;                                                \
        n++;                                                         \
    } while (0)
    ITEM(ICON_SUN, TR_BRIGHTNESS, QM_BRIGHT);
    ui_fmt_percent(s ? s->brightness : 50, it[n - 1].value, sizeof it[n - 1].value);
    ITEM(ICON_SHUFFLE, TR_SHUFFLE, QM_SHUFFLE);
    it[n - 1].kind = UI_ROW_TOGGLE;
    it[n - 1].on = ps->shuffle;
    it[n - 1].keep_open = true;
    ITEM(ICON_REPEAT, TR_REPEAT, QM_REPEAT);
    core_strlcpy(it[n - 1].value, repeat_text(ps->repeat), sizeof it[n - 1].value);
    it[n - 1].keep_open = true;
    ITEM(ICON_SLIDERS, TR_EQUALIZER, QM_EQ);
    it[n - 1].kind = UI_ROW_TOGGLE;
    it[n - 1].on = s && s->dsp.eq_enabled;
    it[n - 1].keep_open = true;
    ITEM(ICON_MOON, TR_SLEEP_TIMER, QM_SLEEP);
    if (ps->sleep_left_s)
        tr_duration_words(ps->sleep_left_s, it[n - 1].value, sizeof it[n - 1].value);
    else
        core_strlcpy(it[n - 1].value, tr(TR_OFF), sizeof it[n - 1].value);
    if (ps->queue_length) {
        ITEM(ICON_PLUS, TR_ADD_TO_PLAYLIST, QM_PLAYLIST);
        if (quick_track_id(ps) != LIB_ID_NONE) {
            ITEM(ICON_USER, TR_GO_TO_ARTIST, QM_ARTIST);
            ITEM(ICON_DISC, TR_GO_TO_ALBUM, QM_ALBUM);
        }
    }
    ITEM(ICON_STREAM, TR_SIGNAL_PATH, QM_PATH);
#undef ITEM
    ui_sheet_open(ps->queue_length ? (ps->title[0] ? ps->title : core_path_basename(ps->path)) : tr(TR_NOW_PLAYING),
                  it, n, 0, quick_cb, NULL);
}

// ---------------------------------------------------------------------------
// Screen ops
// ---------------------------------------------------------------------------
static void np_build(ui_screen_t *s, lv_obj_t *root) {
    np_st_t *st = s->st;
    const player_status_t *ps = ui_status();
    const settings_t *set = ui_settings();
    st->seek_mode = set && set->wheel_role == WHEEL_ROLE_SEEK;
    st->track_sig_valid = false;
    st->has_track = ps->queue_length > 0;
    if (!st->has_track) {
        st->empty = ui_empty_build(root, 0, UI_CONTENT_H, ICON_MUSIC, tr(TR_NOTHING_PLAYING),
                                   tr(TR_NOTHING_PLAYING_HINT));
        return;
    }
    st->empty = NULL;
    np_build_track(st, root);
    update_mode_colors(st);
    if (ui_screen_is_on()) cover_repoll(ps);
    np_update(st, true);
}

static void np_unbuild(ui_screen_t *s) {
    np_st_t *st = s->st;
    memset(st, 0, sizeof *st);
}

static bool np_input(ui_screen_t *s, const ui_input_t *in) {
    np_st_t *st = s->st;
    player_t *p = ui_player();
    switch (in->type) {
    case UI_IN_ROTATE:
        if (!p || !st->has_track) return true;
        if (st->seek_mode)
            player_cmd_seek_relative_ms(p, (int32_t)in->steps * SEEK_STEP_MS);
        else
            player_cmd_volume_step(p, ui_value_steps(in->steps, 1));  // 1 dB per event, never a jump
        return true;
    case UI_IN_SELECT:
        if (!st->has_track) return true;
        st->seek_mode = !st->seek_mode;
        update_mode_colors(st);
        ui_toast(tr(st->seek_mode ? TR_WHEEL_NOW_SEEK : TR_WHEEL_NOW_VOLUME));
        return true;
    case UI_IN_SELECT_LONG:
        open_quick_menu();
        return true;
    default:
        return false;
    }
}

static void np_event(ui_screen_t *s, const core_event_t *ev) {
    np_st_t *st = s->st;
    // A dark screen draws nothing (no layout, no cover from the card); waking it sends
    // EV_NONE, which brings everything up to date.
    if (!ui_screen_is_on()) return;
    const player_status_t *ps = ui_status();
    bool has = ps->queue_length > 0;
    if (has != st->has_track) {
        ui_rebuild_visible();  // switch between the empty state and the player
        return;
    }
    if (!st->has_track) return;
    switch (ev->type) {
    case EV_NONE:
        np_update(st, true);
        break;
    case EV_TRACK_CHANGED:
    case EV_QUEUE_CHANGED:
    case EV_PLAYER_STATE:
    case EV_POSITION:
    case EV_VOLUME:
    case EV_SLEEP_TIMER:
        np_update(st, false);
        break;
    case EV_COVER_READY:  // the cache took it already (ui_cover_ready)
        update_cover(st, ps);
        break;
    default:
        break;
    }
}

static void np_tick(ui_screen_t *s, uint32_t now) {
    (void)now;
    np_st_t *st = s->st;
    const player_status_t *ps = ui_status();
    if ((ps->queue_length > 0) != st->has_track) {
        ui_rebuild_visible();
        return;
    }
    np_update(st, false);
}

const ui_screen_ops_t scr_now_ops = {
    .name = "now_playing",
    .state_size = sizeof(np_st_t),
    .build = np_build,
    .unbuild = np_unbuild,
    .input = np_input,
    .event = np_event,
    .tick = np_tick,
};
