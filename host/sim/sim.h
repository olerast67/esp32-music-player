// SPDX-License-Identifier: Apache-2.0
// Headless UI simulator: LVGL renders into a 320x240 RGB565 framebuffer, the fake
// platform (host/fake) supplies the player and the library, and a small script
// language drives the UI and saves PNG screenshots. Used by player_sim and the UI tests.
//
// Script commands (one per line, '#' starts a comment):
//   open <screen>            ui_debug_open(): home, now_playing, artists, settings, ...
//   folder <path>            folder browser at a path
//   key <name> [count]       select, select_long, back, back_long, play, play_long, next,
//                            prev, next_long, prev_long, vol_up, vol_down, hold_on, hold_off, wake
//   rotate <steps>           wheel, negative = counter-clockwise
//   wait <ms>                advance the fake clock, run the UI tick and LVGL timers
//   shot <name>              save <out>/<name>.png at the current scale
//   theme <dark|light|contrast>, lang <ru|en>, scale <1|2>
//   mode <wired|bluetooth|wifi>   switch output mode immediately
//   set <key> <value>        change a setting (settings_set_string) and apply it
//   battery <percent> [charging], card <0|1>
//   event <type> <a> <b> [text]   post a core event (EV_TOAST or TOAST, ...)
//   expect <screen>          fail unless the top screen has this name
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

bool sim_init(void);
void sim_deinit(void);
void sim_step(uint32_t ms);
// Execute one script line. Errors are printed; returns false on failure.
bool sim_command(const char *line, const char *out_dir);
// Run a script file. Returns the number of failed commands (or -1 if unreadable).
int sim_run_script(const char *path, const char *out_dir);
bool sim_save_png(const char *path);
const uint16_t *sim_framebuffer(void);
void sim_set_scale(int scale);
void sim_set_verbose(bool on);  // echo every script line
const char *sim_top_screen(void);
uint32_t sim_stack_depth(void);

#ifdef __cplusplus
}
#endif
