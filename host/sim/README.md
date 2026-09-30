# UI simulator

`player_sim` runs the real UI (`firmware/components/ui`) on the PC without a window: LVGL 9.6 renders into a 320×240 RGB565 framebuffer, a fake platform from `host/fake` plays a demo library against a fake clock, and a script drives the UI and saves PNG screenshots. Everything is deterministic, so the same script gives the same pictures.

```bash
cmake -S host -B host/build -G Ninja -DCMAKE_TOOLCHAIN_FILE=host/cmake/zig-toolchain.cmake
cmake --build host/build --target player_sim
host/build/player_sim host/sim/scripts/tour.txt docs/screenshots       # or: --target screenshots
ctest --test-dir host/build -R test_ui --output-on-failure
```

Options: `--scale N` (1–4, nearest neighbour), `--verbose` (echo every script line).

## Script

One command per line, `#` starts a comment.

| Command | Effect |
|---|---|
| `open <screen>` | `home`, `now_playing`, `music`, `artists`, `albums`, `tracks`, `genres`, `recent`, `audiobooks`, `folders`, `playlists`, `queue`, `bluetooth`, `settings`, `sound`, `eq`, `display`, `controls`, `system`, `card`, `about`, `wifi`, `signal_path`; system screens `splash`, `no_card`, `card_error`, `usb`, `low_battery`, `efuse` |
| `folder <path>` | folder browser at a path, e.g. `folder /sdcard/Music/Pink Floyd` |
| `key <name> [count]` | `select`, `select_long`, `back`, `back_long`, `play`, `play_long`, `next`, `prev`, `next_long`, `prev_long`, `vol_up`, `vol_down`, `hold_on`, `hold_off`, `wake` |
| `rotate <steps>` | wheel; negative is counter-clockwise, 4 and more count as fast scrolling |
| `wait <ms>` | advance the clock: playback, timers, overlays, Bluetooth and Wi-Fi state changes |
| `shot <name>` | save `<out>/<name>.png` |
| `theme <dark\|light\|contrast>`, `lang <ru\|en>`, `scale <n>` | look and output size |
| `mode <wired\|bluetooth\|wifi>` | switch the output mode immediately |
| `set <key> <value>` | any key of `settings.ini`, e.g. `set dsp.eq_enabled true` |
| `battery <percent> [charging]`, `card <0\|1>` | platform state |
| `event <type> <a> <b> [text]` | post a core event, e.g. `event TOAST 0 0 Привет` |
| `expect <screen>` | fail unless the top screen has this name (for tests) |

## Files

- `sim_core.c`, `sim.h`: display, event queue (events reach the UI in the loop, like the FreeRTOS queue on the device), script interpreter, PNG writer (`third_party/stb_image_write.h`, public domain / MIT).
- `sim_main.c`: the `player_sim` command.
- `lv_conf.h`: LVGL for the host. Object and heap integrity checks are on, so misuse of LVGL objects fails loudly here rather than on the device.
- `scripts/tour.txt`: the screenshots in `docs/screenshots`.
- `tests/test_ui_text.c`: strings, plurals, numbers, UTF-8, ellipsis and word wrap with the real fonts.
- `tests/test_ui_screens.c`: scenarios (playback from the library, quick menu, playlists, queue, settings, screen timeout, Hold, card and USB events, Bluetooth, audiobook resume), a leak check and 4000 random key presses.
- `../fake/`: demo catalogue (about 60 artists, 117 albums, two audiobooks, playlists), fake player, library, folders, playlists and the `ui_model_t` stubs, generated cover art.
