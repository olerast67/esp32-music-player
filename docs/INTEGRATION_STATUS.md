# Integration status

State of the firmware after the first full integration build (2026-09-30, ESP-IDF v6.1, firmware 0.1.0). Everything below is built and host-tested; nothing has run on a board yet. The last section is the checklist for the first power-on at the bench.

## Build results

Host build with the UI (zig toolchain, `cmake -S host`): 22 of 22 ctest suites pass. They cover core (base, decoders incl. fuzz and vectors, DSP chain/EQ/resampler, library browse/index/perf/tags/text, player engine/queue/state, settings), UI (screens, texts) and the host tests of the components app, audio_out, hmi and net. There are no compiler warnings.

Firmware, fresh build directories, both boards link without warnings:

| | Lite (8 MB flash) | Pro (16 MB flash) |
|---|---|---|
| App image | 0x295800 = 2 709 504 B | 0x296D20 = 2 714 912 B |
| App slot | 3 MB, 436 224 B (14 %) free | 4 MB, 1 479 392 B (35 %) free |
| IRAM | 109 455 of 131 072 B (83.5 %), 21 617 B left | same |
| DRAM static | 51 143 B (.data 27 647, .bss 23 496) of 124 580 B | 51 311 B (.data 27 679, .bss 23 632) |
| PSRAM .bss | 22 944 B | 22 944 B |
| Bootloader | 0x6550 B, 10 % free | same |

Largest flash users on Lite (`idf.py size-components`): ui 383 KB (fonts in .rodata), bt 299 KB, LVGL 296 KB, core 226 KB, merged string literals about 204 KB (listed under esp_stdio), net80211 168 KB, PSA crypto 119 KB, btdm 93 KB, lwIP 91 KB, wpa_supplicant 79 KB, app 75 KB. The largest internal DRAM users are spi_flash 6.9 KB, freertos 5.0 KB, bt 4.7 KB, btdm 3.7 KB, audio_out 3.6 KB and ui 3.0 KB.

The 73 KB left in the static DRAM segment and the upper DRAM regions become heap at boot. Task stacks, the display buffers, the readahead bounce buffer, I2S DMA and LVGL objects come out of it. The app agent's estimate from the map file is 55 to 70 KB of internal heap free in wired mode. It is not measured yet: the telemetry line (below) prints it.

## What works end to end in code

Start-up, `app_main()` → `platform_app_start()` on the main task:

1. Core hooks (PSRAM allocator with internal fallback, recursive FreeRTOS mutexes, esp_timer clock, log to ESP_LOG), NVS (erased on a layout change), board table, rollback state.
2. `hmi_init` (I2C bus, button expander), board outputs (Pro: card power, card mux, DAC reset on the expander, eFuse check), output mode state.
3. UI task: `display_init` and `ui_init` run on it and draw the boot screen; the main task waits for the first frame (at most 5 s).
4. Core event sink → UI task queue (and the scan progress to the web API), `battery_init`, `input_init` (its queue joins the UI queue set), `power_init` (DFS, automatic light sleep).
5. Readahead (reader task, two PSRAM rings, internal DMA bounce buffer), storage state, audio task, scan task, first mode request, service task. The main task returns.

The service task mounts the card, loads `/.player/settings.ini`, opens the library, creates the player (readahead streams, wake hook, chunk size), restores the queue and position paused, applies DSP, volume limit and gapless settings, gives the player the sink of the current mode and starts an incremental scan. It then runs card presence checks, debounced settings saves, player state saves, mode switches, the USB card reader (Pro), the rollback confirmation, headphone polling (Pro) and a telemetry line every minute while playing.

Tasks as built:

| Task | Core | Prio | Stack | Stack memory | Source |
|---|---|---|---|---|---|
| audio | 1 | 20 | 24 KB (`PLAYER_AUDIO_STACK_KB`) | internal, PSRAM fallback | app/audio_task.c |
| reader | 0 | 15 | 5 KB | internal | app/readahead.c |
| input | 0 | 10 | 4 KB | internal | hmi/input.c |
| ui | 0 | 5 | 10 KB | internal | app/ui_task.c |
| svc | 0 | 4 | 8 KB | internal (writes flash for card updates) | app/app.c |
| scan | 0 | 1 | 8 KB | PSRAM, internal fallback | app/scan.c |
| bt_audio | 0 | see bt.c | see bt.c | PSRAM, internal fallback | audio_out/bt.c |
| httpd, net | 0 | 5 | net | internal | net/http_server.c, net.c |

Core 1 runs only the audio task (and IDF's IPC and idle tasks): Bluetooth controller, Bluedroid, Wi-Fi, lwIP and esp_timer are pinned to core 0.

Playback path: UI, web API or headset buttons → `player_cmd_*` → command ring → wake hook notifies the audio task → `player_run_once()`: decoder on a readahead stream → DSP → wired sink (I2S DMA, PCM5102A or CS4313x) or Bluetooth sink (PSRAM FIFO, 16-bit TPDF, SBC). Events go to the UI task queue; the UI reads status copies under the player lock.

Mode switches (svc): release the sink from the player and wait for it → tear down the old side (wired sink / Bluetooth stack incl. controller / Wi-Fi, HTTP, mDNS) → bring up the new one → give the sink to the player. If Bluetooth or Wi-Fi fails to start, the player falls back to wired.

Card removal: presence probe fails → readahead aborts → session teardown (unpublish, cancel scan, release sink, detach the audio loop, UI barrier, grace period, destroy) → unmount. A new card starts a new session.

Updates: OTA over Wi-Fi (`POST /api/ota`, board tag check) and `/sdcard/update/firmware.bin` (checked, written, renamed to `.done`), both with rollback: a new image is confirmed after the UI ran, the card was tried and 10 s passed.

## Changes made during integration

- `host/CMakeLists.txt`: `firmware/components/app/test_host` is part of the one-shot host ctest run (list `app audio_out hmi net`).
- `app/src/app.c`: the player gets `player_config_t.wake`, so every command from any task wakes the audio task. The session teardown waits for the UI task (new barrier) before the grace period. Power off and reboot park the UI task. The telemetry line gets a second line with the unused stack of the app tasks.
- `app/src/audio_task.c`: idle sleep cap raised from 200 ms to 1 s. Commands wake the task, so this costs no latency and lets the CPU light-sleep while paused.
- `app/src/ui_task.c`, `app/src/app_priv.h`: `ui_task_sync()` (barrier through the UI event queue, with a sequence number and timeout) and `ui_task_park()`, plus the event `APP_EV_SYNC`. Before this, a UI call that held the old library pointer for more than 1 s during a card removal could use freed memory.
- `app/src/storage.c`: `storage_format()` parks the UI task while it waits, so the format's own teardown does not wait 5 s for the barrier. When the card stays in the slot (USB hand-over, format), the readahead streams are aborted only after the session saved the player state. Before this, the audio loop could hit the aborted reads, skip ahead with error toasts and save the wrong track. A pulled card still aborts them first.
- `core/src/player/player_state.c`, `player_priv.h`: `player_save_state()` rewrites `queue.m3u8` only when the queue changed (generation), when the file is missing, or when the last write left entries out. Before this, the app's 30 s periodic save and every track change rewrote the whole queue file: with a large queue that is hundreds of KB of card writes per minute, competing with readahead and costing battery. `player.ini` is still written every time. New test `unchanged_queue_not_rewritten` in `host/tests/test_player_state.c`.
- `core/include/core/events.h`: documents `EV_SLEEP_TIMER` a = -1 (cancelled), which the player already sends.

## Untested on hardware

Everything that touches a peripheral: display and backlight, wheel and buttons, expander, fuel gauge and ADC battery, SD over SPI (Lite) and SDMMC 1-bit/4-bit (Pro), readahead under load, I2S clocks and both DAC drivers, Bluetooth pairing, SBC-XQ and AVRCP, Wi-Fi AP/STA, the web UI on the device, OTA and card updates with rollback, eFuse burning, the USB card reader mux, light and deep sleep, the wake button. Internal heap headroom and stack margins are estimates.

## Bench checklist for the first power-on

Keep a serial monitor open for all steps (`idf.py -p COMx monitor`, 115200 baud). Watch the telemetry lines every minute while playing:

```
I (…) app: heap 71/250 KiB internal (min 58), PSRAM 3900 KiB; readahead min 62 %, 0 errors, 0 timeouts; underruns player 0, bt 0
I (…) app: stack free: audio 6200, ui 3100, svc 3900, reader 2300, input 1500, scan 5000
```

(The numbers are illustrative.) Unused stack below about 512 B for any task means its stack must grow. Internal heap minimum below about 20 KB in Bluetooth mode means Bluetooth or the readahead bounce buffer will start failing.

### 0. Before the first power-on

- Lite: GPIO12 (encoder switch and wake button) is the MTDI strapping pin that selects the flash voltage. It must be low or floating at reset. If the encoder module has a pull-up resistor on SW, the WROVER-E selects 1.8 V flash and does not boot: remove that resistor. Check that it boots after a power cycle, the EN button, `esp_restart` (reboot from the menu) and a deep-sleep wake.
- Pro: GPIO12 is SD D2. Until the flash-voltage eFuse is burned, the card's D2 pull-up must not hold it high at reset (see RESEARCH.md). GPIO36 (expander INT and wake) has no internal pull-up: the board needs an external one.
- Use a current meter in the battery line for the power steps.

### 1. Boot log

Expected order (Lite; Pro prints `pro-rev-a`, TCA9535, CS43131 and SDMMC):

1. `app: esp32_music_player 0.1.0+lite on lite-devkitc`. An error about a missing board tag means a wrong build.
2. `hmi.i2c: PCF8574 at 0x20, 400 kHz` (or a warning that it was not found: then the expander buttons are off).
3. `hmi.display: ST7789 320x240 on SPI3 @ 40 MHz, backlight GPIO32`, then the boot screen appears.
4. `hmi.battery: MAX17048 at 0x36, version 0x…` or the ADC fallback line or `no battery measurement on this board`.
5. `hmi.input: wheel on GPIO34/35, 4 counts per detent`, then `input ready: HOLD …, headphone detect …, expander …`.
6. `hmi.power: DFS 40..160 MHz, light sleep on`.
7. `readahead: 2 x 1024 KiB rings in PSRAM, 16 KiB card chunks`. Smaller rings or one ring mean PSRAM is short.
8. `app: started: … KiB internal, … KiB PSRAM free`. Write the internal number down: it is the heap before the card, the session and the output.
9. `storage: card mounted: <name>, 20 MHz, SPI` (Pro: `SDMMC 1-bit` before the eFuse, `SDMMC 4-bit` after), or `no card (…)`.
10. `app: settings loaded` or `no settings file (…): writing defaults`, then `app: session up: N tracks in the library, state new|restored`.
11. `wired: PCM5102A, up to 192000 Hz` and `mode: mode wired in … ms`.
12. `scan: incremental scan started`, later `scan: scan done: OK, N tracks, S s`.

There must be no `task_wdt` messages at rest and no `Guru Meditation`. A core dump is written to the `coredump` partition (`idf.py coredump-info`).

### 2. Display and input

- Every button, the wheel in both directions and fast (acceleration), a long press on PLAY (power off), HOLD.
- Screen off after the timeout, wake with a key and with the wheel (the first movement only wakes).
- Backlight levels from the settings; no flicker at low levels.

### 3. Card

- Boot without a card: the UI says so; insert a card and it is mounted within about 2 s.
- Pull the card while playing: `storage: card removed`, `app: session down (card gone)`, no crash, and no `UI task busy` warning. Insert it again: the session comes back with the queue restored.
- A card without FAT: EV_STORAGE error in the UI, formatting from the settings works, then the card is mounted.
- A large library (thousands of tracks): note the scan time and whether playback stays clean during the scan (underrun counter in the telemetry line). A `task_wdt` warning about IDLE0 during the index build is a known issue (below).

### 4. Wired output

- Lite (PCM5102A): 44.1/48/88.2/96/176.4/192 kHz WAV and FLAC at 16 and 24 bits; the first open logs the clocks (`wired: 44100 Hz: APLL …`). Listen for pops at start, pause, seek, track changes with a rate change, and at power off.
- Pro (CS43131): the same plus hardware volume, and the MCLK frequency on GPIO0 with a frequency counter (22.5792 / 24.576 MHz). If it is off, build with `-DAUDIO_OUT_MCLK_VIA_APLL=1`.
- Gapless album (no gap, one sink open in the log), CUE sheet, MP3, Vorbis, DSF (DoP only on DACs that take it; else the item is skipped with an error toast).
- Headphone jack: unplug while playing pauses (Lite GPIO39, Pro DAC detector).
- `underruns player 0` over a 24/96 FLAC album. On underruns the log line shows the readahead level and whether the CPU was boosted.

### 5. Bluetooth

- Switch to Bluetooth in the settings: `bt_audio: Bluetooth up as "player" (…), N free internal`. Write the free internal number down.
- Scan, pair, play; SBC-XQ result in the log; AVRCP buttons on the headphones; absolute volume.
- Out of range and back: reconnect. Power off the headphones: the player pauses.
- Switch back to wired: `Bluetooth off, N free internal`. The number must be back near the one before Bluetooth started; repeat the switch five times and compare.

### 6. Wi-Fi and web interface

- Switch to Wi-Fi: `net: access point "…" at 192.168.4.1` (or the STA line with the router address), `net: mDNS: http://player.local`.
- Open the web UI from a phone and a laptop: status, settings, EQ, file manager (upload, rename, delete), library rescan.
- OTA with the `-app.bin` of the other build: refused for the wrong board, accepted for the right one, reboot, `update: new firmware on ota_1: confirming after the self-test`, then `firmware … confirmed` after about 10 s.
- Switch back to wired: `net: Wi-Fi mode stopped, free internal RAM …`, compare with the number before.

### 7. Power

- Current while playing wired with the screen off, while paused with the screen off, and in deep sleep (power off). Deep sleep should be well under 1 mA; paused is high, see known issues.
- Wake from deep sleep with the wake button (Lite GPIO12, Pro expander INT on GPIO36).
- Auto power-off after `auto_off_min` (default 20 min) of pause; not while a Wi-Fi client is connected or the USB card reader is active.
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

- Paused wired playback keeps the I2S channel running (`wired_pause` drains and mutes but does not disable it), so the I2S driver keeps its APB power lock and the CPU never light-sleeps while paused; only stop or auto power-off (20 min by default) saves power. The comment in hmi/power.c describes the intended behaviour. Suggested fix, to be checked on the bench for pops and CS4313x behaviour: disable the channel after the drain in `wired_pause(true)`, re-enable it with zeros and unmute after the PLL relock in `wired_pause(false)`.
- The library index build (sorting after a scan) is CPU-bound on core 0 at priority 1 and does not yield. With many thousands of tracks it may starve IDLE0 for more than 5 s, which prints task watchdog warnings (no panic, `CONFIG_ESP_TASK_WDT_PANIC` is off). Fix if it shows up: call the library throttle callback between sort passes.
- Session teardown safety: the UI task is synchronised by a barrier; the web API and the Bluetooth buttons still rely on the 1 s grace period (their calls are short and do no card I/O while holding the pointers).
- SD reads into PSRAM buffers (FatFs work buffers are in PSRAM: `CONFIG_FATFS_ALLOC_PREFER_EXTRAM`, plain file streams, library I/O) go through a temporary DMA buffer allocated by the SD driver, up to 16 KB (`PLAYER_SD_DMA_CHUNK_KB`) per transfer. When internal DMA memory runs short (Bluetooth mode), such reads fail. The readahead itself reads into its own internal bounce buffer and is not affected. Watch the internal heap minimum.
- The 64 KB core dump partition may be too small for a full dump with PSRAM stacks and about 20 tasks; the dump then fails with a log message, the reboot still happens.
- File I/O at track boundaries runs on the audio task (next decoder, tags, CUE, scrobble line). The wired DMA ring holds about 43 ms; slow cards may underrun there. The telemetry line shows it.
- Bluetooth with the DSP active dithers twice (DSP to 16 bits, then the sink FIFO), about 4.8 dB more noise at 16-bit level. It needs a sink capability flag (see the player report).
- On Pro, USB power alone cannot tell a charger from a PC: plugging a charger in after boot also hands the card to the reader when nothing plays (`PLAYER_USB_CARD_READER` turns the mode off).
- Released images carry version 0.1.0+board until CI passes `-DPLAYER_VERSION`.
- `auto_brightness` does nothing (no light sensor driver). Changes of `bt_sbc_xq`, `scrobble_log` and `library_ignore_articles` apply at the next Bluetooth start or card session.
- Free space shown after web uploads refreshes within 30 s.
