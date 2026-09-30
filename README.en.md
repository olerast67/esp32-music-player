# esp32-music-player

An open-source music player on the ESP32 for wired and Bluetooth headphones, with the library on a microSD card and control by a wheel and buttons.

[![Host tests](https://github.com/olerast67/esp32-music-player/actions/workflows/host.yml/badge.svg)](https://github.com/olerast67/esp32-music-player/actions/workflows/host.yml)
[![Firmware](https://github.com/olerast67/esp32-music-player/actions/workflows/firmware.yml/badge.svg)](https://github.com/olerast67/esp32-music-player/actions/workflows/firmware.yml)
[![Checks](https://github.com/olerast67/esp32-music-player/actions/workflows/checks.yml/badge.svg)](https://github.com/olerast67/esp32-music-player/actions/workflows/checks.yml)
[![License: Apache-2.0](https://img.shields.io/badge/firmware-Apache--2.0-blue.svg)](LICENSE)
[![Hardware: CERN-OHL-S-2.0](https://img.shields.io/badge/hardware-CERN--OHL--S--2.0-green.svg)](LICENSES/CERN-OHL-S-2.0.txt)

Русская версия: [README.md](README.md)

| | | | |
|---|---|---|---|
| ![Now playing](docs/screenshots/now_playing.png) | ![Main menu](docs/screenshots/home.png) | ![Artists](docs/screenshots/artists.png) | ![Settings](docs/screenshots/settings.png) |

The screenshots come from the UI simulator on a PC with demo tracks and covers. The interface also runs in English.

Status on 2026-09-30: version 0.1 is in development. The core and UI code is covered by tests on a PC; the firmware has not been tested on hardware yet. The Pro board is being designed; today you can build Lite from ready-made modules.

## What works and what is planned

| Feature | In version 0.1 | Later |
|---|---|---|
| Formats | FLAC, WAV, AIFF, MP3, Ogg Vorbis, DSD (DSF, DFF) as DoP | AAC, ALAC, Opus, WavPack |
| Gapless playback | yes, including MP3 with a LAME header | |
| ReplayGain | track, album, auto | |
| Equalizer | 10-band parametric, AutoEQ profile import, crossfeed | |
| Library | own index on the card, Cyrillic tags (CP1251, UTF-8), folders, M3U playlists, CUE | |
| Playback | queue, shuffle, repeat, resume | M4B chapters, audiobook bookmarks |
| Bluetooth headphones | A2DP: SBC-XQ at 452 kbit/s with fallback to SBC at 328 kbit/s, headphone buttons | AAC; aptX and LDAC after CPU measurements |
| Web interface | file upload, settings, equalizer, firmware update | Navidrome sync and RSS podcasts |
| User interface | 320×240 screen, dark, light and high-contrast themes, Russian and English | |
| Boards | Lite from modules | Pro with a swappable audio board, ESP32-S31 port |
| Network | | internet radio and DLNA in a separate network mode |

The reasoning behind every decision is in the [research document](docs/RESEARCH.md) (in Russian); changes per version are in [CHANGELOG.md](CHANGELOG.md).

## Two builds

| | Lite | Pro |
|---|---|---|
| Base | Espressif ESP32-DevKitC-VE (ESP32-WROVER-E, 8 MB flash, 8 MB PSRAM) | custom board with ESP32-WROVER-E-N16R8 |
| Audio | PCM5102A and TPA6132 modules, about 5.5 µV(A) of noise | swappable audio board: IEM with a CS43131, or Power with a CS43198 and an OPA1622 |
| Controls | EC11 encoder, 6 buttons, HOLD switch | ALPS mechanical wheel, buttons, Hold |
| Card | microSD over SPI | microSD over SDMMC 4-bit, card reader on USB-C |
| Parts cost | about $35-45 per unit (estimate) | $62-74 per unit in a batch of 10 (estimate) |
| Status | build guide ready, not verified on hardware | in development, no schematic yet |

Build guide: [hardware/lite](hardware/lite/README.en.md). Pro concept: [hardware/pro](hardware/pro/README.en.md).

## Quick start

1. Build Lite with the [guide, wiring diagram and pin table](hardware/lite/README.en.md).
2. Flash the board from the browser or with esptool as described in the [flashing guide](docs/guide/en/flashing.md). You need a computer with Chrome or Edge.
3. Format the card as FAT32 and copy music into any folders. The card layout is described in the [user guide](docs/guide/en/usage.md#memory-card).

Controls, menus, Bluetooth and the web interface are covered in the [user guide](docs/guide/en/usage.md), common problems in [troubleshooting](docs/guide/en/troubleshooting.md). The building guide and the FAQ in [docs/guide](docs/guide/README.md) are in Russian.

## Formats and lossless audio

Over the wire the player plays FLAC, WAV and AIFF without loss. Files reach the DAC at their own sample rate from 44.1 to 192 kHz, without resampling. With the equalizer, ReplayGain and crossfeed off, samples arrive at the DAC input unchanged, and the status bar shows it. The PCM5102A DAC of the Lite build has no volume control of its own, so there samples pass unchanged only at full volume. FLAC 24/96 should work by estimate; 24/192 is not promised before bench tests. DSD files (DSF, DFF) go out as DoP, which needs a DAC that accepts DoP; the PCM5102A of Lite does not.

Lossy formats in 0.1 are MP3 and Ogg Vorbis. MQA decoding and files with DRM are not supported.

## Bluetooth

The player sends audio to ordinary wireless headphones over A2DP. By default it tries SBC-XQ at 452 kbit/s. If the headphones do not accept it, the player falls back to SBC at 328 kbit/s and remembers that for those headphones. The screen shows the actual codec, bitpool and bitrate. Bluetooth audio is always lossy, and files above 48 kHz are downsampled to 44.1 or 48 kHz for it. Wired output, Bluetooth and Wi-Fi run one at a time: the classic ESP32 does not have the internal RAM for all of them together.

## Web interface

In Wi-Fi mode the player opens its own hotspot or joins a home network. The page `http://player.local` opens in a phone or computer browser: upload and delete files on the card, settings, equalizer profiles, the scrobble log, firmware updates. The API is documented in [docs/WEB_API.md](docs/WEB_API.md). The web interface has no login; see [SECURITY.md](SECURITY.md).

## Building from source

```bash
# core, UI, tests and simulator on a PC
cmake -S host -B host/build -G Ninja
cmake --build host/build && ctest --test-dir host/build --output-on-failure

# Lite firmware with ESP-IDF v6.1
cd firmware
idf.py -B build-lite -DSDKCONFIG=build-lite/sdkconfig "-DSDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.defaults.lite" build
```

Installing ESP-IDF on Windows, Linux and macOS, building Pro, the tests and the simulator are covered in [docs/guide/building-firmware.md](docs/guide/building-firmware.md). The code structure and rules are in [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md).

## Repository layout

```
firmware/                 ESP-IDF firmware
├── main/                 app_main()
├── components/core/      portable C17 core: decoders, DSP, library, settings, player
├── components/ui/        LVGL 9 user interface, also built on a PC
├── components/board/     pin maps of the Lite and Pro boards
├── components/audio_out/ I2S wired output, CS43131 driver, Bluetooth A2DP
├── components/hmi/       display, encoder, buttons, battery, power
├── components/net/       Wi-Fi, web server, API, OTA
├── components/web/       web interface files
├── partitions/           8 MB and 16 MB flash layouts
└── sdkconfig.defaults*   build settings per board
host/                     PC build: tests, simulator, stubs
hardware/                 build guides, schematics, BOMs
web-flasher/              browser flashing page
tools/                    fonts, test vectors, release packaging, license check
docs/                     architecture, research, API, guides
```

## Contributing

Fixes, reports about headphones and modules, translations and themes are welcome through issues and pull requests. Commits carry a DCO sign-off (`git commit -s`), and third-party code is accepted only under permissive licenses. See [CONTRIBUTING.md](CONTRIBUTING.md) and the [Code of Conduct](CODE_OF_CONDUCT.md).

## Licenses

| What | License |
|---|---|
| Firmware, PC code, tools | [Apache-2.0](LICENSE) |
| Schematics, boards, BOMs, build guides in `hardware/` | [CERN-OHL-S-2.0](LICENSES/CERN-OHL-S-2.0.txt) |
| Documentation in `docs/` | [CC BY-SA 4.0](LICENSES/CC-BY-SA-4.0.txt) |
| Third-party components | [THIRD_PARTY.md](THIRD_PARTY.md), notices in [NOTICE](NOTICE) |

[REUSE.toml](REUSE.toml) lists the license of every file. Apache-2.0 grants no rights to the project name: a modified build must not present itself as the official one. Whoever sells devices with this firmware is responsible for FCC and CE certification, Bluetooth SIG qualification and, once the firmware includes AAC, the AAC patent license. This section is not legal advice.

The author does not sell hardware.

## Acknowledgements

- [Tangara](https://www.crowdsupply.com/cool-tech-zone/tangara) by Cool Tech Zone: an open-source ESP32-WROVER-E player whose code and owners' reports shaped many requirements of this project.
- [Rockbox](https://www.rockbox.org): the `.scrobbler.log` format and many years of alternative player firmware.
- [AutoEQ](https://github.com/jaakkopasanen/AutoEq) by Jaakko Pasanen: equalizer profiles for thousands of headphone models.
- [LVGL](https://lvgl.io): the graphics library of the interface.
- [Espressif](https://www.espressif.com): ESP-IDF and the Bluetooth and Wi-Fi stacks.
- [ESP Web Tools](https://esphome.github.io/esp-web-tools/) by ESPHome: flashing from the browser.
- The authors of [dr_libs](https://github.com/mackron/dr_libs), [minimp3](https://github.com/lieff/minimp3), [stb](https://github.com/nothings/stb), the [Inter](https://rsms.me/inter/) typeface and [Font Awesome](https://fontawesome.com).
