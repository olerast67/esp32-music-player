// SPDX-License-Identifier: Apache-2.0
// Stand-in for the generated sdkconfig.h in the hmi host tests: selects the Lite board
// table (components/board/src/board_lite.c), which the tests check against.
#pragma once

#define CONFIG_PLAYER_BOARD_LITE 1
