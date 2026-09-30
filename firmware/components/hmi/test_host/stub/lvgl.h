// SPDX-License-Identifier: Apache-2.0
// Stand-in for lvgl.h in the hmi host tests: ui/ui.h only needs the display type name,
// the tested code uses nothing else from LVGL.
#pragma once

typedef struct _lv_display_t lv_display_t;
