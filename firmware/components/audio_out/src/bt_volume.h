// SPDX-License-Identifier: Apache-2.0
// Volume of the Bluetooth sink: the AVRCP absolute volume scale (0..127) against the player
// volume in dB, and the linear gain the sink applies itself to headphones without absolute
// volume. Pure C: covered by audio_out/test_host. The two bt_audio_volume_* functions are
// also declared in audio_out.h (the app maps the headphones' own volume changes with them).
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define BT_VOLUME_RANGE_DB 60.0f  // 1..127 cover -60..0 dB in equal steps, 0 = mute

// 0 (and below) = mute (-100 dB), 127 (and above) = 0 dB, linear in dB in between.
float bt_audio_volume_to_db(int v127);
// Inverse: the nearest step (exact for every value bt_audio_volume_to_db returns). -60 dB and
// lower, NAN and -inf give 0; 0 dB and more give 127.
uint8_t bt_audio_volume_from_db(float db);
// Linear gain in Q30 (1 << 30 = unity) for db (<= 0; positive = unity). Below -120 dB, NAN
// or -inf: 0.
int32_t bt_volume_gain_q30(float db);

#ifdef __cplusplus
}
#endif
