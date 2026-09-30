// SPDX-License-Identifier: Apache-2.0
// Simulator core: display, fake clock, event queue, script interpreter, PNG output.
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/events.h"
#include "fake.h"
#include "sim.h"
#include "ui/ui.h"
#include "ui_priv.h"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wmissing-field-initializers"
#pragma clang diagnostic ignored "-Wunused-function"
#endif
#include "stb_image_write.h"
#if defined(__clang__)
#pragma clang diagnostic pop
#endif

#define EVQ 512
#define STEP_MS 10

static uint16_t s_fb[UI_WIDTH * UI_HEIGHT];
static lv_display_t *s_disp;
static core_event_t s_q[EVQ];
static uint32_t s_qhead, s_qtail;
static int s_scale = 2;
static bool s_inited;
static bool s_verbose;

void sim_set_verbose(bool on) { s_verbose = on; }

static void on_event(const core_event_t *ev, void *user) {
    (void)user;
    uint32_t next = (s_qtail + 1) % EVQ;
    if (next == s_qhead) return;  // queue full: drop, like a full FreeRTOS queue
    s_q[s_qtail] = *ev;
    s_qtail = next;
}

static void pump(void) {
    // Events posted while handling are delivered in the same pump (bounded).
    for (int guard = 0; guard < EVQ && s_qhead != s_qtail; guard++) {
        core_event_t ev = s_q[s_qhead];
        s_qhead = (s_qhead + 1) % EVQ;
        ui_on_event(&ev);
    }
}

static void flush_cb(lv_display_t *disp, const lv_area_t *area, uint8_t *px) {
    (void)area;
    (void)px;
    lv_display_flush_ready(disp);  // direct mode: the draw buffer is the framebuffer
}

static uint32_t tick_cb(void) { return fake_now(); }

bool sim_init(void) {
    if (s_inited) return true;
    lv_init();
    lv_tick_set_cb(tick_cb);
    s_disp = lv_display_create(UI_WIDTH, UI_HEIGHT);
    if (!s_disp) return false;
    lv_display_set_color_format(s_disp, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(s_disp, s_fb, NULL, sizeof s_fb, LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_flush_cb(s_disp, flush_cb);
    fake_init();
    core_events_set_sink(on_event, NULL);
    ui_init(s_disp, fake_model());
    s_inited = true;
    sim_step(20);
    return true;
}

void sim_deinit(void) {
    if (!s_inited) return;
    core_events_set_sink(NULL, NULL);
    lv_deinit();
    s_inited = false;
    s_qhead = s_qtail = 0;
}

void sim_step(uint32_t ms) {
    for (uint32_t t = 0; t < ms; t += STEP_MS) {
        fake_advance(STEP_MS);
        pump();
        ui_tick(fake_now());
        pump();
        lv_timer_handler();
    }
    pump();
}

const uint16_t *sim_framebuffer(void) { return s_fb; }

void sim_set_scale(int scale) { s_scale = scale < 1 ? 1 : (scale > 4 ? 4 : scale); }

bool sim_save_png(const char *path) {
    lv_refr_now(s_disp);
    int w = UI_WIDTH * s_scale, h = UI_HEIGHT * s_scale;
    uint8_t *rgb = malloc((size_t)w * h * 3);
    if (!rgb) return false;
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            uint16_t c = s_fb[(y / s_scale) * UI_WIDTH + x / s_scale];
            uint8_t *o = &rgb[((size_t)y * w + x) * 3];
            uint8_t r = (uint8_t)((c >> 11) & 0x1F), g = (uint8_t)((c >> 5) & 0x3F), b = (uint8_t)(c & 0x1F);
            o[0] = (uint8_t)((r << 3) | (r >> 2));
            o[1] = (uint8_t)((g << 2) | (g >> 4));
            o[2] = (uint8_t)((b << 3) | (b >> 2));
        }
    }
    int ok = stbi_write_png(path, w, h, 3, rgb, w * 3);
    free(rgb);
    return ok != 0;
}

const char *sim_top_screen(void) {
    ui_screen_t *s = ui_top();
    return s ? s->ops->name : "";
}

uint32_t sim_stack_depth(void) { return (uint32_t)ui_debug_depth(); }

// ---------------------------------------------------------------------------
// Script
// ---------------------------------------------------------------------------
static const struct {
    const char *name;
    ui_input_type_t type;
} k_keys[] = {
    {"select", UI_IN_SELECT},       {"select_long", UI_IN_SELECT_LONG}, {"back", UI_IN_BACK},
    {"back_long", UI_IN_BACK_LONG}, {"play", UI_IN_PLAY},               {"play_long", UI_IN_PLAY_LONG},
    {"next", UI_IN_NEXT},           {"prev", UI_IN_PREV},               {"next_long", UI_IN_NEXT_LONG},
    {"prev_long", UI_IN_PREV_LONG}, {"vol_up", UI_IN_VOL_UP},           {"vol_down", UI_IN_VOL_DOWN},
    {"hold_on", UI_IN_HOLD_ON},     {"hold_off", UI_IN_HOLD_OFF},       {"wake", UI_IN_WAKE},
};

static const struct {
    const char *name;
    core_event_type_t type;
} k_events[] = {
    {"PLAYER_STATE", EV_PLAYER_STATE}, {"TRACK_CHANGED", EV_TRACK_CHANGED}, {"POSITION", EV_POSITION},
    {"VOLUME", EV_VOLUME},             {"QUEUE_CHANGED", EV_QUEUE_CHANGED}, {"PLAYBACK_ERROR", EV_PLAYBACK_ERROR},
    {"SLEEP_TIMER", EV_SLEEP_TIMER},   {"SCAN_PROGRESS", EV_SCAN_PROGRESS}, {"SCAN_DONE", EV_SCAN_DONE},
    {"BATTERY", EV_BATTERY},           {"STORAGE", EV_STORAGE},             {"HEADPHONES", EV_HEADPHONES},
    {"HOLD", EV_HOLD},                 {"MODE_CHANGED", EV_MODE_CHANGED},   {"BT_STATE", EV_BT_STATE},
    {"BT_DEVICE_FOUND", EV_BT_DEVICE_FOUND}, {"WIFI_STATE", EV_WIFI_STATE}, {"USB", EV_USB},
    {"TOAST", EV_TOAST},
};

static void input(ui_input_type_t type, int16_t steps) {
    ui_input_t in = {type, steps};
    ui_input(&in);
    sim_step(STEP_MS);
}

static char *next_word(char **p) {
    char *s = *p;
    while (*s == ' ' || *s == '\t') s++;
    if (!*s) {
        *p = s;
        return NULL;
    }
    char *w = s;
    while (*s && *s != ' ' && *s != '\t') s++;
    if (*s) *s++ = '\0';
    *p = s;
    return w;
}

static void apply_settings_change(void) {
    const ui_model_t *m = fake_model();
    m->settings_changed();
    ui_apply_settings();
    sim_step(STEP_MS);
}

bool sim_command(const char *line_in, const char *out_dir) {
    char line[512];
    snprintf(line, sizeof line, "%s", line_in);
    char *hash = strchr(line, '#');
    if (hash) *hash = '\0';
    size_t len = strlen(line);
    while (len && (line[len - 1] == '\n' || line[len - 1] == '\r' || line[len - 1] == ' ')) line[--len] = '\0';
    char *p = line;
    char *cmd = next_word(&p);
    if (!cmd) return true;
    settings_t *set = fake_model()->settings();

    if (strcmp(cmd, "open") == 0) {
        char *name = next_word(&p);
        if (!name || !ui_debug_open(name)) {
            fprintf(stderr, "sim: unknown screen '%s'\n", name ? name : "");
            return false;
        }
        sim_step(STEP_MS);
        return true;
    }
    if (strcmp(cmd, "folder") == 0) {
        // Open the folder browser at a path (rest of the line, spaces allowed).
        while (*p == ' ') p++;
        if (!*p || !ui_debug_open("folders")) return false;
        ui_push(&scr_folders_ops, p);
        sim_step(STEP_MS);
        return true;
    }
    if (strcmp(cmd, "key") == 0) {
        char *name = next_word(&p);
        char *count = next_word(&p);
        int n = count ? atoi(count) : 1;
        for (size_t i = 0; name && i < sizeof k_keys / sizeof k_keys[0]; i++) {
            if (strcmp(k_keys[i].name, name) == 0) {
                for (int k = 0; k < (n > 0 ? n : 1); k++) input(k_keys[i].type, 0);
                return true;
            }
        }
        fprintf(stderr, "sim: unknown key '%s'\n", name ? name : "");
        return false;
    }
    if (strcmp(cmd, "rotate") == 0) {
        char *n = next_word(&p);
        input(UI_IN_ROTATE, (int16_t)(n ? atoi(n) : 1));
        return true;
    }
    if (strcmp(cmd, "wait") == 0) {
        char *n = next_word(&p);
        sim_step(n ? (uint32_t)atoi(n) : 100u);
        return true;
    }
    if (strcmp(cmd, "shot") == 0) {
        char *name = next_word(&p);
        if (!name) return false;
        char path[1024];
        snprintf(path, sizeof path, "%s/%s.png", out_dir ? out_dir : ".", name);
        if (!sim_save_png(path)) {
            fprintf(stderr, "sim: cannot write %s\n", path);
            return false;
        }
        printf("shot %s\n", path);
        return true;
    }
    if (strcmp(cmd, "scale") == 0) {
        char *n = next_word(&p);
        sim_set_scale(n ? atoi(n) : 1);
        return true;
    }
    if (strcmp(cmd, "theme") == 0) {
        char *t = next_word(&p);
        if (!t) return false;
        set->theme = strcmp(t, "light") == 0 ? THEME_LIGHT : strcmp(t, "contrast") == 0 ? THEME_CONTRAST : THEME_DARK;
        apply_settings_change();
        return true;
    }
    if (strcmp(cmd, "lang") == 0) {
        char *l = next_word(&p);
        set->lang = (l && strcmp(l, "en") == 0) ? LANG_EN : LANG_RU;
        apply_settings_change();
        return true;
    }
    if (strcmp(cmd, "mode") == 0) {
        char *m = next_word(&p);
        output_mode_t mode = OUTPUT_MODE_WIRED;
        if (m && strcmp(m, "bluetooth") == 0) mode = OUTPUT_MODE_BLUETOOTH;
        if (m && strcmp(m, "wifi") == 0) mode = OUTPUT_MODE_WIFI;
        fake_set_mode(mode);
        sim_step(STEP_MS * 2);
        return true;
    }
    if (strcmp(cmd, "set") == 0) {
        char *key = next_word(&p);
        while (*p == ' ') p++;
        if (!key || !*p || settings_set_string(set, key, p) != CORE_OK) {
            fprintf(stderr, "sim: cannot set '%s' = '%s'\n", key ? key : "", p);
            return false;
        }
        apply_settings_change();
        return true;
    }
    if (strcmp(cmd, "battery") == 0) {
        char *pct = next_word(&p);
        char *chg = next_word(&p);
        fake_set_battery((uint8_t)(pct ? atoi(pct) : 50), chg && strcmp(chg, "charging") == 0);
        sim_step(STEP_MS);
        return true;
    }
    if (strcmp(cmd, "card") == 0) {
        char *v = next_word(&p);
        fake_set_card(v && atoi(v) != 0);
        sim_step(STEP_MS);
        return true;
    }
    if (strcmp(cmd, "event") == 0) {
        char *type = next_word(&p);
        char *a = next_word(&p);
        char *b = next_word(&p);
        while (*p == ' ') p++;
        if (!type) return false;
        const char *tn = strncmp(type, "EV_", 3) == 0 ? type + 3 : type;
        for (size_t i = 0; i < sizeof k_events / sizeof k_events[0]; i++) {
            if (strcmp(k_events[i].name, tn) != 0) continue;
            core_event_t ev;
            memset(&ev, 0, sizeof ev);
            ev.type = k_events[i].type;
            ev.a = a ? atoi(a) : 0;
            ev.b = b ? atoi(b) : 0;
            ev.f = (float)ev.a;
            snprintf(ev.text, sizeof ev.text, "%s", p);
            core_event_post(&ev);
            sim_step(STEP_MS);
            return true;
        }
        fprintf(stderr, "sim: unknown event '%s'\n", type);
        return false;
    }
    if (strcmp(cmd, "expect") == 0) {
        char *name = next_word(&p);
        if (!name || strcmp(name, sim_top_screen()) != 0) {
            fprintf(stderr, "sim: expected screen '%s', top is '%s'\n", name ? name : "", sim_top_screen());
            return false;
        }
        return true;
    }
    if (strcmp(cmd, "echo") == 0) {
        printf("%s\n", p);
        return true;
    }
    fprintf(stderr, "sim: unknown command '%s'\n", cmd);
    return false;
}

int sim_run_script(const char *path, const char *out_dir) {
    FILE *f = fopen(path, "rb");
    if (!f) {
        fprintf(stderr, "sim: cannot open %s\n", path);
        return -1;
    }
    char line[512];
    int failures = 0, lineno = 0;
    while (fgets(line, sizeof line, f)) {
        lineno++;
        if (s_verbose) printf("%d: %s", lineno, line);
        if (!sim_command(line, out_dir)) {
            fprintf(stderr, "sim: %s:%d failed\n", path, lineno);
            failures++;
        }
    }
    fclose(f);
    return failures;
}
