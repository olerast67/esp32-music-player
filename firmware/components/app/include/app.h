// SPDX-License-Identifier: Apache-2.0
// Firmware entry: brings up the board, storage, settings, library, player, UI and
// services, then returns (all work happens in tasks).
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

void platform_app_start(void);

#ifdef __cplusplus
}
#endif
