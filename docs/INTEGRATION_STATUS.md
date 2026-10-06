# Integration status

State of the firmware after the first full integration build (2026-09-30, ESP-IDF v6.1, firmware 0.1.0), updated on 2026-10-06 after the second and third review waves (see "Changes in the second review wave" and "Changes in the third review wave"). Everything below is built and host-tested; nothing has run on a board yet. The last sections are the checklist for the first power-on at the bench and the known issues.

## Build results

Host build with the UI (zig toolchain, `cmake -S host`), rerun on 2026-10-06: 22 of 22 ctest suites pass. They cover core (base, decoders incl. fuzz and vectors, DSP chain/EQ/resampler, library browse/index/perf/tags/text, player engine/queue/state, settings), UI (screens, texts) and the host tests of the components app, audio_out, hmi and net.

Firmware, both boards link without warnings. Both columns are clean builds of 2026-10-06 after the third review wave, with the default version (`0.1.0+lite`, `0.1.0+pro`):

| | Lite (8 MB flash) | Pro (16 MB flash) |
|---|---|---|
| App image | 0x29FB70 = 2 751 344 B | 0x2A10E0 = 2 756 832 B |
| App slot | 3 MB, 394 384 B (12.5 %) free | 4 MB, 1 437 472 B (34.3 %) free |
| IRAM | 109 455 of 131 072 B (83.5 %), 21 617 B left | same |
| DRAM static | 51 695 B (.data 27 743, .bss 23 952) of 124 580 B | 51 863 B (.data 27 775, .bss 24 088) |
| PSRAM .bss | 26 000 B | 26 000 B |
| Bootloader | 0x6550 B, 10 % free | same |

The wired FIFO (300 KiB at 192 kHz on Lite) is allocated in PSRAM when the wired sink is created, so it does not show in these static numbers; the feeder task takes 2.5 KB of internal RAM for its stack.

Largest flash users on Lite (`idf.py size-components`, first build): ui 383 KB (fonts in .rodata), bt 299 KB, LVGL 296 KB, core 226 KB, merged string literals about 204 KB (listed under esp_stdio), net80211 168 KB, PSA crypto 119 KB, btdm 93 KB, lwIP 91 KB, wpa_supplicant 79 KB, app 75 KB. The largest internal DRAM users are spi_flash 6.9 KB, freertos 5.0 KB, bt 4.7 KB, btdm 3.7 KB, audio_out 3.6 KB and ui 3.0 KB.

The 73 KB left in the static DRAM segment and the upper DRAM regions become heap at boot. Task stacks, the display buffers, the readahead bounce buffer, I2S DMA and LVGL objects come out of it. The app agent's estimate from the map file is 55 to 70 KB of internal heap free in wired mode. It is not measured yet: the telemetry line (below) prints it.

## What works end to end in code

Start-up, `app_main()` → `platform_app_start()` on the main task:

1. Core hooks (PSRAM allocator with internal fallback, recursive FreeRTOS mutexes, esp_timer clock, log to ESP_LOG), NVS (erased on a layout change), board table, rollback state.
2. `hmi_init` (I2C bus, button expander), board outputs (Pro: card power, card mux, DAC reset on the expander, eFuse check), output mode state.
3. UI task: `display_init` and `ui_init` run on it and draw the boot screen; the main task waits for the first frame (at most 5 s).
4. Core event sink → UI task queue (and the scan progress to the web API), `battery_init`, `input_init` (its queue joins the UI queue set), `power_init` (DFS, automatic light sleep).
5. Readahead (reader task, two PSRAM rings, internal DMA bounce buffer), storage state, audio task, scan task, cover task (paused until a card session is up), first mode request, service task. The main task returns.

The service task mounts the card, loads `/.player/settings.ini` (and retries every few seconds while the file exists but cannot be read), opens the library, creates the player (readahead streams, wake hook, chunk size), restores the queue and position paused, applies DSP, volume limit and gapless settings, gives the player the sink of the current mode and starts an incremental scan. It then runs card presence checks, debounced settings saves, player state saves, mode switches, the USB card reader (Pro), the rollback confirmation, headphone polling (Pro) and a telemetry line every minute while playing.

Tasks as built:

| Task | Core | Prio | Stack | Stack memory | Source |
|---|---|---|---|---|---|
| audio | 1 | 20 | 24 KB (`PLAYER_AUDIO_STACK_KB`) | internal, PSRAM fallback | app/audio_task.c |
| i2s_feed | 1 | 21 | 2.5 KB | internal | audio_out/wired.c (wired output only, while the wired sink exists) |
| reader | 0 | 15 | 5 KB | internal | app/readahead.c |
| input | 0 | 10 | 4 KB | internal | hmi/input.c |
| ui | 0 | 5 | 10 KB | internal | app/ui_task.c |
| svc | 0 | 4 | 8 KB | internal (writes flash for card updates) | app/app.c |
| scan | 0 | 1 | 8 KB | PSRAM, internal fallback | app/scan.c |
| cover | 0 | 2 | 8 KB | PSRAM, internal fallback | app/cover.c (album art: JPEG decode, RAM and card caches) |
| bt_audio | 0 | see bt.c | see bt.c | PSRAM, internal fallback | audio_out/bt.c |
| httpd, net | 0 | 5 | net | internal | net/http_server.c, net.c |

Core 1 runs only the audio task and the wired feeder i2s_feed (and IDF's IPC and idle tasks): Bluetooth controller, Bluedroid, Wi-Fi, lwIP and esp_timer are pinned to core 0. The feeder runs one priority above the audio task, so the I2S DMA is refilled before the player decodes the next chunk.

Playback path: UI, web API or headset buttons → `player_cmd_*` → command ring → wake hook notifies the audio task → `player_run_once()`: decoder on a readahead stream → DSP → wired sink (PSRAM FIFO of `PLAYER_WIRED_FIFO_MS` = 200 ms, which i2s_feed moves into the I2S DMA; PCM5102A or CS4313x) or Bluetooth sink (PSRAM FIFO, 16-bit TPDF, SBC). The signal is dithered at most once: an active DSP dithers for the wired sink to the negotiated bits, at least 24 (the 32-bit I2S slots carry them to the DAC), and passes Q31 without dither to the Bluetooth sink, which reduces it to 16 bits with its own TPDF (`SINK_CAP_DITHERS`). Events go to the UI task queue; the UI reads status copies under the player lock.

Mode switches (svc): release the sink from the player and wait for it (up to 15 s; while the player still holds it, nothing is torn down and the switch is retried) → tear down the old side (wired sink with its FIFO and feeder / Bluetooth stack incl. controller / Wi-Fi, HTTP, mDNS; Bluetooth waits until the Wi-Fi teardown has finished) → bring up the new one → give the sink to the player. If Bluetooth or Wi-Fi fails to start, the player falls back to wired.

Card removal: presence probe fails → readahead aborts → session teardown (unpublish, cancel the scan and the cover task, release sink, detach the audio loop, UI barrier, grace period, destroy) → unmount. A new card starts a new session. A scan that does not stop within 15 s keeps the library and closes it itself when `library_scan()` returns; no card is mounted until then.

Updates: OTA over Wi-Fi (`POST /api/ota`, board tag check) and `/sdcard/update/firmware.bin` (checked, written, renamed to `.done`), both with rollback: a new image is confirmed after the UI ran, the card was tried and 10 s passed.

## Changes made during integration

- `host/CMakeLists.txt`: `firmware/components/app/test_host` is part of the one-shot host ctest run (list `app audio_out hmi net`).
- `app/src/app.c`: the player gets `player_config_t.wake`, so every command from any task wakes the audio task. The session teardown waits for the UI task (new barrier) before the grace period. Power off and reboot park the UI task. The telemetry line gets a second line with the unused stack of the app tasks.
- `app/src/audio_task.c`: idle sleep cap raised from 200 ms to 1 s. Commands wake the task, so this costs no latency and lets the CPU light-sleep while paused.
- `app/src/ui_task.c`, `app/src/app_priv.h`: `ui_task_sync()` (barrier through the UI event queue, with a sequence number and timeout) and `ui_task_park()`, plus the event `APP_EV_SYNC`. Before this, a UI call that held the old library pointer for more than 1 s during a card removal could use freed memory.
- `app/src/storage.c`: `storage_format()` parks the UI task while it waits, so the format's own teardown does not wait 5 s for the barrier. When the card stays in the slot (USB hand-over, format), the readahead streams are aborted only after the session saved the player state. Before this, the audio loop could hit the aborted reads, skip ahead with error toasts and save the wrong track. A pulled card still aborts them first.
- `core/src/player/player_state.c`, `player_priv.h`: `player_save_state()` rewrites `queue.m3u8` only when the queue changed (generation), when the file is missing, or when the last write left entries out. Before this, the app's 30 s periodic save and every track change rewrote the whole queue file: with a large queue that is hundreds of KB of card writes per minute, competing with readahead and costing battery. `player.ini` is still written every time. New test `unchanged_queue_not_rewritten` in `host/tests/test_player_state.c`.
- `core/include/core/events.h`: documents `EV_SLEEP_TIMER` a = -1 (cancelled), which the player already sends.

## Changes in the second review wave

- Lite pin map (`board/src/board_lite.c`, hardware/lite): the encoder push moved from GPIO12 to PCF8574 P7, and the PCF8574 INT goes to GPIO39 with an external 10 kΩ pull-up to 3V3. The input task reads the expander when INT is low (with a 100 ms fallback read, and 10 ms polling when INT stays low), and INT is the deep-sleep wake line, so any key on the expander starts a powered-off player. Lite has no headphone detect any more: GPIO39 was its input. GPIO12 stays unconnected on Lite, which resolves the earlier risk that an encoder module with a pull-up on SW selects 1.8 V flash at reset. `power_off()` no longer arms a wake line that stays low (INT shorted or not connected): it logs an error and sleeps without a key wake instead of waking at once in a loop.
- Wired output (`audio_out/src/wired.c`, `wired_fifo.c`): `write()` copies into a PSRAM FIFO (`PLAYER_WIRED_FIFO_MS`, 200 ms by default, sized once for the board's highest rate: 300 KiB at 192 kHz; 100 and 50 ms when PSRAM is short; direct DMA writes when nothing can be allocated), and the new task i2s_feed moves it into the 43 ms DMA ring. File opens, tags, CUE sheets and scrobble lines at track boundaries now have 200 ms instead of 43 ms before the DAC runs dry. Software volume on the PCM5102A is heard up to 200 ms later; pause, seek and the CS4313x hardware volume act at once.
- Light sleep on pause: `wired_pause(true)` lets the DMA play out, mutes the DAC (PCM5102A XSMT; CS4313x soft mute, then its PCM path powered down) and disables the I2S channel, which releases the driver's `ESP_PM_APB_FREQ_MAX` lock. `wired_pause(false)` enables the channel with zeros in the DMA, waits for the DAC to lock and only then unmutes. The FIFO keeps the audio that has not played yet.
- One dither (`core/sink.h`, `player_engine.c`, `audio_out/src/bt_sink.c`): the new capability `SINK_CAP_DITHERS` tells the player that the sink reduces Q31 itself; the Bluetooth sink sets it, so the DSP no longer dithers to 16 bits in front of the sink's own TPDF (about 4.8 dB less noise at 16-bit level with the DSP active). The Bluetooth sink also handles the volume: AVRCP absolute volume when the headphones support it, its own gain in the 16-bit conversion otherwise.
- Mode switches (`app/src/mode.c`): the old sink is torn down only after the player released it (up to 15 s, then the switch is retried), Bluetooth does not start while the Wi-Fi teardown still runs (`net_stop()` returns `CORE_EAGAIN`), and headphones that disappear while playing pause the player with a toast.
- Version and releases (`.github/workflows/firmware.yml`, `tools/release/make_release.py`): CI passes `-DPLAYER_VERSION`, the tag without "v" for releases and `<last tag or 0.1.0>-dev+<short sha>` for other builds. `make_release.py package` reads `esp_app_desc_t.version` from the app image and refuses to package an image whose version differs from the release.
- Licenses: NOTICE carries the BSD, ISC and FatFs notices of the ESP-IDF parts in the image (lwIP, wpa_supplicant, net80211, TLSF, UBSAN hooks, SD/MMC driver, FatFs) and the MIT ones of FreeRTOS, the Xtensa HAL and http_parser; the device shows them in Settings → About → Licenses. Every release also carries `esp32-music-player-<version>-licenses.txt` with NOTICE, the license texts and `COPYING.picolibc` from ESP-IDF, which is too long for the on-device viewer.

## Changes in the third review wave

- Album art never blocks the UI (`ui/include/ui/ui_model.h`, `core/events.h`, `app/src/cover.c`, `cover_cache.c`, `cover_decode.c`, `ui/src/scr_now.c`). `load_cover()` returns a picture only when it is decoded already; otherwise it queues the request and returns false, and the UI shows its placeholder. The cover task (core 0, priority 2) keeps only the newest request, stops a decode that is still running for another track, and posts `EV_COVER_READY` (text = file name of the track, a = 1 decoded, 0 no usable picture). The UI then asks once more and gets the picture. Decoded pictures stay in a RAM LRU (4 covers of 144 px) and in one file each under `/.player/covers`, so an album is decoded once per card. The JPEG is decoded by a vendored TJpgDec R0.03 (`app/third_party/tjpgd`, with descaling; LVGL's copy is off) at the smallest scale, down to 1/8, that still gives at least 144 px. While music plays and the readahead ring is below half full, card reads wait up to 2 s and the cache write up to 30 s (then it is skipped), as the scan does. The UI asks once per album and not again after a = 0, except once each time Now Playing is opened (a = 0 also reports a card error that may have passed), at most four requests per album; it takes a picture that arrives while Now Playing is covered or the screen is dark, and forgets it on a card change. Host tests: `cover_arrives_in_the_background` and `cover_waits_for_a_lit_screen` in `host/sim/tests/test_ui_screens.c`; the simulator's fake decodes in 150 ms of fake time.
- The library scan yields (`app/src/scan.c`, `app_logic.c`): the throttle that the library calls between files and at least every 5 ms of CPU work also sleeps one tick when its last sleep is 5 ms ago, so the index sort after a scan no longer starves IDLE0 and the task watchdog.
- Scan and session teardown (`app/src/scan.c`, `app.c`, `storage.c`): the teardown waits up to 15 s for the scan. A scan that is still inside `library_scan()` then takes the library over and closes it when it returns, and `storage.c` mounts no card until it did, so the late close never touches the files of the next card.
- Settings file retry (`app/src/app.c`, `app_logic.c`): when `/.player/settings.ini` exists but cannot be read (card error, no free file handle), the player keeps its settings in RAM, never saves over the file and reads it again after 2 s, doubling to at most 60 s. Once the file is read, changes made in the meantime are copied into it.
- HOLD and auto power-off (`app/src/ui_task.c`): a key that HOLD blocks (`ui_input()` returns false) no longer counts as use, so a player in a pocket with HOLD on still powers off after `auto_off_min`.
- DoP silence (`audio_out/src/wired.c`, `wired_plan.c`): where a DoP stream would get PCM zeros (preloaded DMA at enable, the auto-clear after a drained tail, the mute ramp before the clocks stop) it gets DoP silence: the 0x69 idle pattern under markers that continue the 0x05/0xFA sequence of the last frame. The DAC stays in DSD mode without a click. The wired output still refuses DoP until the CS4313x DoP path exists.
- MCLK route as a Kconfig option (`board/Kconfig`): `CONFIG_PLAYER_WIRED_MCLK_VIA_APLL` in the "Music player" menu replaces the `#define AUDIO_OUT_MCLK_VIA_APLL` in `wired.c`. Off (default): the I2S0 MCLK goes to CLK_OUT1/GPIO0 and 176.4/192 kHz stay possible. On: the APLL goes to the pin, without 176.4/192 kHz.
- Playlists open fast (`ui/src/scr_playlists.c`): playing a playlist queues its entries by path instead of looking each one up in the index (a lookup through the block cache per entry, seconds for 5 000 entries on the card). The player reads the tags of a path entry when it opens the file. "Go to artist" and "Go to album" in the quick menu of Now Playing find the library track of the playing entry by its path, one lookup when the menu opens. Host test: `long_playlist_plays_by_path`.
- Folder listings report truncation (`core/fsbrowse.h`): `fs_listing_truncated()` is true when entries were left out (the `max_entries` limit or an allocation failure while reading); the folder screen shows its note row from it instead of comparing the count with its limit, so a folder cut short by low memory says so too. Host test: `listing_truncated_by_memory` in `host/tests/test_library_browse.c`.
- Colours: the light theme got darker accent, good and warn colours (`ui/src/theme.c`: #C63F15, #187E48, #946500), 4.5:1 or more on its backgrounds; `docs/ARCHITECTURE.md` and the light palette of the web interface (`web/www/style.css`) follow it. The web style sheet no longer needs a separate text accent.
- Licenses: TJpgDec is listed in NOTICE and THIRD_PARTY.md, and REUSE.toml marks `app/third_party/tjpgd/tjpgd*` as `LicenseRef-TJpgDec` (ChaN's terms, `LICENSES/LicenseRef-TJpgDec.txt`; no SPDX identifier covers them). `reuse lint` passes.

## Untested on hardware

Everything that touches a peripheral: display and backlight, album art decoding and the cover cache on the card, wheel and buttons, expander, fuel gauge and ADC battery, SD over SPI (Lite) and SDMMC 1-bit/4-bit (Pro), readahead under load, I2S clocks and both DAC drivers, the wired FIFO and its feeder task, the I2S channel stop and restart on pause, Bluetooth pairing, SBC-XQ and AVRCP, Wi-Fi AP/STA, the web UI on the device, OTA and card updates with rollback, eFuse burning, the USB card reader mux, light and deep sleep, the expander INT line and the wake from deep sleep. Internal heap headroom and stack margins are estimates.

## Bench checklist for the first power-on

Keep a serial monitor open for all steps (`idf.py -p COMx monitor`, 115200 baud). Watch the telemetry lines every minute while playing:

```
I (…) app: heap 71/250 KiB internal (min 58), PSRAM 3900 KiB; readahead min 62 %, 0 errors, 0 timeouts; underruns player 0, bt 0
I (…) app: stack free: audio 6200, ui 3100, svc 3900, reader 2300, input 1500, scan 5000
```

(The numbers are illustrative.) Unused stack below about 512 B for any task means its stack must grow. Internal heap minimum below about 20 KB in Bluetooth mode means Bluetooth or the readahead bounce buffer will start failing.

### 0. Before the first power-on

- Lite: GPIO12 is the MTDI strapping pin that selects the flash voltage, and nothing may be connected to it (a high level at reset selects 1.8 V flash and the WROVER-E does not boot). The encoder switch goes to PCF8574 P7. The PCF8574 INT goes to GPIO39, which has no internal pull-up: check the 10 kΩ resistor from GPIO39 to 3V3 (about 3.3 V on GPIO39 with no key pressed). Check that the board boots after a power cycle, the EN button, `esp_restart` (reboot from the menu) and a deep-sleep wake.
- Pro: GPIO12 is SD D2. Until the flash-voltage eFuse is burned, the card's D2 pull-up must not hold it high at reset (see RESEARCH.md). GPIO36 (expander INT and wake) has no internal pull-up: the board needs an external one.
- Use a current meter in the battery line for the power steps.

### 1. Boot log

Expected order (Lite; Pro prints `pro-rev-a`, TCA9535, CS43131 and SDMMC):

1. `app: esp32_music_player 0.1.0+lite on lite-devkitc` (a CI build of a branch prints `<version>-dev+<sha>.lite`). An error about a missing board tag means a wrong build.
2. `hmi.i2c: PCF8574 at 0x20, 400 kHz` (or a warning that it was not found: then the expander buttons are off).
3. `hmi.display: ST7789 320x240 on SPI3 @ 40 MHz, backlight GPIO32`, then the boot screen appears.
4. `hmi.battery: MAX17048 at 0x36, version 0x…` or the ADC fallback line or `no battery measurement on this board`.
5. `hmi.input: wheel on GPIO34/35, 4 counts per detent`, then `input ready: HOLD yes, headphone detect no, expander INT on GPIO39` (Pro: `INT on GPIO36`; its headphone detect is in the CS4313x, so this line says `no` there too). `expander polled` means the board file has no INT pin.
6. `hmi.power: DFS 40..160 MHz, light sleep on`.
7. `readahead: 2 x 1024 KiB rings in PSRAM, 16 KiB card chunks`. Smaller rings or one ring mean PSRAM is short.
8. `app: started: … KiB internal, … KiB PSRAM free`. Write the internal number down: it is the heap before the card, the session and the output.
9. `storage: card mounted: <name>, 20 MHz, SPI` (Pro: `SDMMC 1-bit` before the eFuse, `SDMMC 4-bit` after), or `no card (…)`.
10. `app: settings loaded` or `no settings file (…): writing defaults`, then `app: session up: N tracks in the library, state new|restored`.
11. `wired: PCM5102A, up to 192000 Hz, 200 ms FIFO (300 KiB PSRAM)` and `mode: mode wired in … ms`. A `PSRAM short: … ms output FIFO` warning or `writing straight to the I2S DMA` means the FIFO is smaller or missing.
12. `scan: incremental scan started`, later `scan: scan done: OK, N tracks, S s`.

There must be no `task_wdt` messages at rest and no `Guru Meditation`. A core dump is written to the `coredump` partition (`idf.py coredump-info`).

### 2. Display and input

- Every button, the encoder push (Lite: PCF8574 P7), the wheel in both directions and fast (acceleration), a long press on PLAY (power off), HOLD.
- Keys on the expander react without a noticeable delay: they are read on INT. A delay of about 0.1 s means INT does not reach GPIO39 (the 100 ms fallback read works instead); `expander INT on GPIO39 stays low` means INT is shorted or has no pull-up.
- Screen off after the timeout, wake with a key and with the wheel (the first movement only wakes).
- Backlight levels from the settings; no flicker at low levels.

### 3. Card

- Boot without a card: the UI says so; insert a card and it is mounted within about 2 s.
- Pull the card while playing: `storage: card removed`, `app: session down (card gone)`, no crash, and no `UI task busy` warning. Insert it again: the session comes back with the queue restored.
- A card without FAT: EV_STORAGE error in the UI, formatting from the settings works, then the card is mounted.
- A large library (thousands of tracks): note the scan time and whether playback stays clean during the scan (underrun counter in the telemetry line). There must be no `task_wdt` warning about IDLE0 during the index build.
- Album art: the first visit to an album shows the placeholder, then the cover within a few seconds (`cover:` lines in the log); the same album later, also after a restart, shows it at once from `/.player/covers`. Skip through tracks of different albums quickly: the UI stays responsive and only the last album is decoded. Playback must stay clean while a cover decodes.
- A playlist with thousands of entries starts playing well under a second after "Play all".
- Settings: with a card whose `settings.ini` cannot be read the log says `settings file unreadable`, and the file on the card is not replaced.

### 4. Wired output

- Lite (PCM5102A): 44.1/48/88.2/96/176.4/192 kHz WAV and FLAC at 16 and 24 bits; the first open logs the clocks (`wired: 44100 Hz: APLL …`). Listen for pops at start, pause, seek, track changes with a rate change, and at power off.
- Pro (CS43131): the same plus hardware volume, and the MCLK frequency on GPIO0 with a frequency counter (22.5792 / 24.576 MHz). If it is off, turn on `CONFIG_PLAYER_WIRED_MCLK_VIA_APLL` ("Music player" menu in `idf.py menuconfig`, or `CONFIG_PLAYER_WIRED_MCLK_VIA_APLL=y` in `sdkconfig.defaults.pro`) and rebuild; 176.4 and 192 kHz are not available on that route.
- Pause and resume, also after the CPU had time to light-sleep (pause for a minute): no pop when the clocks stop and restart, the audio continues where it stopped (the FIFO keeps it). CS4313x: the PCM path comes back after the resume.
- Volume on the PCM5102A follows the wheel with up to 200 ms of delay (software volume behind the FIFO); seek and pause act at once.
- Gapless album (no gap, one sink open in the log), CUE sheet, MP3, Vorbis, DSF (DoP only on DACs that take it; for now the wired output refuses DoP on both boards, so a DSF item is skipped with an error toast).
- Headphone jack (Pro only, DAC detector): unplug while playing pauses. Lite has no headphone detect.
- `underruns player 0` over a 24/96 FLAC album and over track changes of an album on a slow card. On underruns the log line shows the readahead level and whether the CPU was boosted; `wired: I2S write failed` means the feeder could not write into the DMA.

### 5. Bluetooth

- Switch to Bluetooth in the settings: `bt_audio: Bluetooth up as "player" (…), N free internal`. Write the free internal number down.
- Scan, pair, play; SBC-XQ result in the log; AVRCP buttons on the headphones; absolute volume.
- Out of range and back: reconnect. Power off the headphones: the player pauses with the toast "Headphones disconnected".
- Switch back to wired: `Bluetooth off, N free internal`. The number must be back near the one before Bluetooth started; repeat the switch five times and compare.

### 6. Wi-Fi and web interface

- Switch to Wi-Fi: `net: access point "…" at 192.168.4.1` (or the STA line with the router address), `net: mDNS: http://player.local`.
- Open the web UI from a phone and a laptop: status, settings, EQ, file manager (upload, rename, delete), library rescan.
- OTA with the `-app.bin` of the other build: refused for the wrong board, accepted for the right one, reboot, `update: new firmware on ota_1: confirming after the self-test`, then `firmware … confirmed` after about 10 s.
- Switch back to wired: `net: Wi-Fi mode stopped, free internal RAM …`, compare with the number before.

### 7. Power

- Current while playing wired with the screen off, while paused with the screen off, and in deep sleep (power off). Deep sleep should be well under 1 mA. Paused wired with the screen off should drop well below the playing current: the I2S channel is off and the CPU light-sleeps between the input polls. If it does not, something else holds a PM lock (an enabled PCNT unit, Wi-Fi, a boost left on).
- Wake from deep sleep with every key on the expander (Lite: PCF8574 INT on GPIO39, encoder push included; Pro: TCA9535 INT on GPIO36). The BOOT button and turning the wheel must not wake it. With INT shorted to ground, `power_off` logs `wake line GPIO39 stays low` and the player sleeps until reset instead of waking in a loop.
- Auto power-off after `auto_off_min` (default 20 min) of pause, also with HOLD on and keys pressed in a pocket; not while a client is connected to the player's hotspot, the web interface was used in the last 2 minutes (`APP_WEB_IDLE_HOLD_MS`, the only sign of use in station mode) or the USB card reader is active.
- Low battery: below 3 % or 3.40 V (three readings) the low-battery screen shows for 3 s, the state is saved and the player powers off. On a bench supply, lower the voltage slowly.

### 8. Card update and rollback

- Copy the `-app.bin` of a newer build to `/update/firmware.bin`: it is installed, renamed to `firmware.bin.done`, the player restarts and confirms the image.
- A file for the other board is renamed to `firmware.bin.bad`.
- Reset the board within 10 s after an update: the bootloader must go back to the previous image.

### 9. Pro only

- eFuse screen on the first start: confirm, `board_io: eFuse burned, restarting for SDMMC 4-bit`, then the card mounts in 4-bit mode. Test on one board first: it is irreversible.
- USB card reader: plug a PC in while nothing plays: the card goes to the reader (`storage: card handed to the USB card reader`), the PC sees it; unplug: it comes back and the session is restored.
- DAC reset through expander bit 10 before the first open (`cs4313x` log shows the chip ID).

## Known issues

- Session teardown safety: the UI task is synchronised by a barrier; the web API and the Bluetooth buttons still rely on the 1 s grace period (their calls are short and do no card I/O while holding the pointers). A scan that ignores the cancel for more than 15 s delays the next mount until it returns (it closes the old library itself).
- Album art: the first decode of a large JPEG takes seconds. One that needs more than 20 s of decoder time is stopped and reported as a = 0; the placeholder stays, and opening Now Playing again starts it once more (at most four requests per album while it plays). Progressive JPEG and PNG are not supported. A cover read waits at most 2 s for a low audio buffer and then reads anyway, which may cost an underrun on a slow card. `EV_COVER_READY` carries only the file name: when two albums have a file of the same name ("01.flac") and the user switches between them during a decode, one extra `load_cover()` call can follow, and an a = 0 for the old album can leave the new one on its placeholder until Now Playing is opened again.
- Playlists and folders queue file paths. Such entries show their file name in the queue screen (no index lookup per row), library track lists do not mark them as playing, and audiobook positions are kept only for library tracks. Restoring a saved queue at session start still looks every entry up in the index (saved id or path): a queue of thousands of entries makes the session start take seconds. Not measured on the card yet.
- Settings: while `settings.ini` exists but stays unreadable, changes made on the device live only in RAM; they reach the card once the file is read again (or are lost at power-off).
- SD reads into PSRAM buffers (FatFs work buffers are in PSRAM: `CONFIG_FATFS_ALLOC_PREFER_EXTRAM`, plain file streams, library I/O) go through a temporary DMA buffer allocated by the SD driver, up to 16 KB (`PLAYER_SD_DMA_CHUNK_KB`) per transfer. When internal DMA memory runs short (Bluetooth mode), such reads fail. The readahead itself reads into its own internal bounce buffer and is not affected. Watch the internal heap minimum.
- The 64 KB core dump partition may be too small for a full dump with PSRAM stacks and about 20 tasks; the dump then fails with a log message, the reboot still happens.
- File I/O at track boundaries runs on the audio task (next decoder, tags, CUE, scrobble line). The wired FIFO covers 200 ms of it (less when PSRAM was short at boot, see the `wired:` line); a boundary that takes longer on a slow card still underruns. The telemetry line shows it.
- Software volume on the PCM5102A (Lite) is heard up to 200 ms after the wheel moves, because it is applied in front of the wired FIFO. A smaller `PLAYER_WIRED_FIFO_MS` shortens the delay and the protection against slow track boundaries alike.
- Lite has no headphone detect: GPIO39 carries the expander INT, so pulling the plug does not pause playback.
- The Pro MCLK route (`CONFIG_PLAYER_WIRED_MCLK_VIA_APLL`) is not confirmed on a board: which route gives exactly 22.5792/24.576 MHz on GPIO0 needs a frequency counter.
- DoP: the wired output refuses DoP on both boards until the CS4313x DoP path is written (the PCM5102A has none), so DSF files are skipped on wired; the DoP silence pattern is ready for it.
- A folder longer than the listing limit (2 000 entries) or one that does not fit in memory shows the first entries read, sorted, and a note row; the rest cannot be reached from the folder screen.
- On Pro, USB power alone cannot tell a charger from a PC: plugging a charger in after boot also hands the card to the reader when nothing plays (`PLAYER_USB_CARD_READER` turns the mode off).
- `auto_brightness` does nothing (no light sensor driver). Changes of `bt_sbc_xq`, `scrobble_log` and `library_ignore_articles` apply at the next Bluetooth start or card session.
- Free space shown after web uploads refreshes within 30 s.
