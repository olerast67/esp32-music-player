// SPDX-License-Identifier: Apache-2.0
// Events from the core and the platform to the UI. The producer calls the sink
// installed with core_events_set_sink(); on the device the sink posts into a
// FreeRTOS queue read by the UI task, in the simulator it calls the UI directly.
#pragma once

#include "core/base.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    EV_NONE = 0,
    // player
    EV_PLAYER_STATE,        // a = player_state_t
    EV_TRACK_CHANGED,       // a = queue index
    EV_POSITION,            // a = position ms (about 4 times per second)
    EV_VOLUME,              // f = volume dB
    EV_QUEUE_CHANGED,
    EV_PLAYBACK_ERROR,      // a = core_err_t, text = file name
    EV_SLEEP_TIMER,         // a = seconds left (0 = fired and paused, -1 = cancelled)
    // library
    EV_SCAN_PROGRESS,       // a = files seen, b = files total (0 = unknown)
    EV_SCAN_DONE,           // a = tracks in library
    // platform
    EV_BATTERY,             // a = percent, b = 1 if charging, f = volts
    EV_STORAGE,             // a = 1 mounted, 0 not mounted; b = 1 mount failed (card error), 0 removed
    EV_HEADPHONES,          // a = 1 plugged
    EV_HOLD,                // a = 1 hold on
    EV_MODE_CHANGED,        // a = output mode (settings.h)
    EV_BT_STATE,            // a = bt_state_t (ui_model.h)
    EV_BT_DEVICE_FOUND,     // text = device name
    EV_WIFI_STATE,          // a = wifi_state_t (ui_model.h), text = address
    EV_USB,                 // a = 1 host connected (USB card reader mode on Pro)
    EV_TOAST,               // text = short message for the user
    EV_COVER_READY,         // a = 1 decoded, 0 no usable image; text = track file name (ui_model.h load_cover)
} core_event_type_t;

typedef struct {
    core_event_type_t type;
    int32_t a;
    int32_t b;
    float f;
    char text[64];
} core_event_t;

typedef void (*core_event_sink_t)(const core_event_t *ev, void *user);
void core_events_set_sink(core_event_sink_t sink, void *user);
void core_event_post(const core_event_t *ev);
void core_event_post_simple(core_event_type_t type, int32_t a, int32_t b);
void core_event_post_text(core_event_type_t type, int32_t a, const char *text);

#ifdef __cplusplus
}
#endif
