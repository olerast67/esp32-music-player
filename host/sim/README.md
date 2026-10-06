# UI simulator

`player_sim` runs the real UI (`firmware/components/ui`) on the PC without a window: LVGL 9.6 renders into a 320×240 RGB565 framebuffer, a fake platform from `host/fake` plays a demo library against a fake clock, and a script drives the UI and saves PNG screenshots. Everything is deterministic, so the same script gives the same pictures.

```bash
cmake -S host -B C:/builds/emp/host -G Ninja -DCMAKE_TOOLCHAIN_FILE="$PWD/host/cmake/zig-toolchain.cmake"
cmake --build C:/builds/emp/host --target player_sim
mkdir -p C:/builds/emp/shots     # player_sim does not create the output directory
C:/builds/emp/host/player_sim host/sim/scripts/tour.txt C:/builds/emp/shots   # look at the PNGs first
ctest --test-dir C:/builds/emp/host -R test_ui --output-on-failure
```

The build directory lives outside the repository, on drive C on the author's machine (CLAUDE.md); on Linux and macOS any directory works, and the toolchain file is not needed there. Render the tour into the build directory, compare the pictures with `docs/screenshots` and copy only the ones that changed on purpose. `cmake --build C:/builds/emp/host --target screenshots` writes straight into `docs/screenshots`.

`load_cover` works as on the device: the first call for a picture returns false and queues a decode, `EV_COVER_READY` follows 150 ms of fake time later (`FAKE_COVER_DECODE_MS` in `host/fake/fake.h`), and the next call returns the picture. A script needs a `wait` of at least that much after opening Now Playing before a `shot`.

Options: `--scale N` (1–4, nearest neighbour), `--verbose` (echo every script line).

## Script

One command per line, `#` starts a comment.

| Command | Effect |
|---|---|
| `open <screen>` | `home`, `now_playing`, `music`, `artists`, `albums`, `tracks`, `genres`, `recent`, `audiobooks`, `folders`, `playlists`, `queue`, `bluetooth`, `settings`, `sound`, `eq`, `display`, `controls`, `system`, `card`, `about`, `wifi`, `signal_path`; system screens `splash`, `no_card`, `card_error`, `usb`, `low_battery`, `efuse`; `boot` replays the start-up (splash until the first card report) |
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
- `tests/test_ui_text.c`: strings, plurals, numbers, UTF-8, ellipsis and word wrap with the real fonts; every text colour of the three themes keeps 4.5:1 contrast.
- `tests/test_ui_screens.c`: scenarios (playback from the library, quick menu, playlists and CUE sheets, a 5 000-entry playlist queued by path, queue, settings, screen timeout, Hold, boot and card events, a full screen stack, USB and battery, Bluetooth, audiobook bookmarks, library screens across a rescan, covers with the screen off, covers decoded in the background, scan progress, queue windows), a leak check and 4000 random key presses.
- `../fake/`: demo catalogue (about 60 artists, 117 albums, two audiobooks, playlists), fake player, library, folders, playlists and the `ui_model_t` stubs, generated cover art. `fake_cover_loads()`, `fake_cover_decodes()` and `fake_find_path_calls()` count the calls the device would pay for (cover requests, decodes, index lookups by path). `fake_library_renumber()` moves artist, album and genre ids the way a rescan of the real index does; `fake_card_present()` sets the card state without the storage event.
