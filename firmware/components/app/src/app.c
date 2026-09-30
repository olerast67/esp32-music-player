// SPDX-License-Identifier: Apache-2.0
// Temporary skeleton: replaced by the real startup sequence.
#include "app.h"
#include "board.h"
#include "core/base.h"
#include "esp_log.h"

void platform_app_start(void) {
    const board_config_t *b = board_get();
    ESP_LOGI("app", "board %s", b->name);
}
