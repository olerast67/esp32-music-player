// SPDX-License-Identifier: Apache-2.0
// player_sim: run a UI script headless and write screenshots.
//   player_sim <script.txt> [out_dir] [--scale N] [--verbose]
// Example (from the repository root; the output directory must exist):
//   C:/builds/emp/host/player_sim host/sim/scripts/tour.txt C:/builds/emp/shots
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sim.h"

int main(int argc, char **argv) {
    const char *script = NULL, *out = ".";
    setvbuf(stdout, NULL, _IONBF, 0);  // keep output in order with stderr (and on a crash)
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--verbose") == 0) {
            sim_set_verbose(true);
        } else if (strcmp(argv[i], "--scale") == 0 && i + 1 < argc) {
            sim_set_scale(atoi(argv[++i]));
        } else if (!script) {
            script = argv[i];
        } else {
            out = argv[i];
        }
    }
    if (!script) {
        fprintf(stderr, "usage: player_sim <script.txt> [out_dir] [--scale N]\n");
        return 2;
    }
    if (!sim_init()) {
        fprintf(stderr, "player_sim: init failed\n");
        return 1;
    }
    int failures = sim_run_script(script, out);
    sim_deinit();
    if (failures) fprintf(stderr, "player_sim: %d command(s) failed\n", failures);
    return failures ? 1 : 0;
}
