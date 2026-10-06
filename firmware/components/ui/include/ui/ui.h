// SPDX-License-Identifier: Apache-2.0
// Player UI on LVGL 9 for a 320x240 landscape screen, driven by a wheel and buttons.
//
// Navigation model: the UI does NOT use LVGL focus groups. Screens form a stack;
// each screen gets semantic input events (ui_input_t) and draws itself. Lists are
// virtualized: only visible rows exist as LVGL objects, data comes from the model.
// All calls must come from one thread (the UI task), including ui_on_event().
#pragma once

#include "lvgl.h"
#include "ui/ui_model.h"

#ifdef __cplusplus
extern "C" {
#endif

#define UI_WIDTH 320
#define UI_HEIGHT 240

typedef enum {
    UI_IN_ROTATE = 0,     // steps: +N clockwise, -N counter-clockwise (already accelerated;
                          // value editors such as the volume clamp them per event)
    UI_IN_SELECT,         // wheel center / encoder push
    UI_IN_SELECT_LONG,    // context menu
    UI_IN_BACK,           // tilt up / back button
    UI_IN_BACK_LONG,      // go to main menu
    UI_IN_PLAY,           // play/pause
    UI_IN_PLAY_LONG,      // power menu
    UI_IN_NEXT,
    UI_IN_PREV,
    UI_IN_NEXT_LONG,      // fast forward (repeat while held)
    UI_IN_PREV_LONG,      // rewind
    UI_IN_VOL_UP,
    UI_IN_VOL_DOWN,
    UI_IN_HOLD_ON,
    UI_IN_HOLD_OFF,
    UI_IN_WAKE,           // any key while the screen is off
} ui_input_type_t;

typedef struct {
    ui_input_type_t type;
    int16_t steps;        // UI_IN_ROTATE only
} ui_input_t;

// Create all UI state on the given display. The model must outlive the UI.
void ui_init(lv_display_t *disp, const ui_model_t *model);
// Feed one input event. Returns false when the input was ignored: HOLD blocked it (or the
// UI is not initialised). Such an input is not user activity: the platform must not let it
// delay the auto power-off. Every other input returns true, handled or not.
bool ui_input(const ui_input_t *in);
// Deliver an event from the core/platform (see core/events.h).
void ui_on_event(const core_event_t *ev);
// Periodic work (status bar, progress, timeouts). Call every 20-50 ms.
void ui_tick(uint32_t now_ms);
// Screen state for the platform's power logic.
bool ui_screen_is_on(void);
void ui_screen_wake(void);
// Re-apply theme/language after settings change.
void ui_apply_settings(void);

// Test/simulator hooks: open a screen by name ("home", "now_playing", "artists",
// "settings", "bluetooth", "queue", ...; "boot" replays the start-up screens). Returns
// false if unknown.
bool ui_debug_open(const char *screen_name);

#ifdef __cplusplus
}
#endif
