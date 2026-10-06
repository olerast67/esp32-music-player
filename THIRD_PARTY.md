# Third-party components

Everything below is under a permissive license that allows closed and open redistribution together with Apache-2.0 code. The license texts are in [LICENSES/](LICENSES/), and [REUSE.toml](REUSE.toml) maps every file of the repository to its license. The list of code that the project does not accept is in [CONTRIBUTING.md](CONTRIBUTING.md#forbidden-code).

## Linked into the firmware

| Component | Version | Where | License | Source |
|---|---|---|---|---|
| ESP-IDF | v6.1 | build framework, drivers, FreeRTOS, Bluedroid (A2DP, AVRCP), Wi-Fi, lwIP, FatFs, `esp_lcd`, `esp_http_server`, `app_update` (OTA) | Apache-2.0; linked parts under other licenses: lwIP, wpa_supplicant, TLSF (BSD-3-Clause), FreeBSD net80211 in the Wi-Fi library, UBSAN hooks (BSD-2-Clause), the OpenBSD-derived SD/MMC driver (ISC), FatFs (ChaN's BSD-style license), FreeRTOS, Xtensa HAL, http_parser (MIT), picolibc (BSD-style licenses of many authors); all of ESP-IDF's list is in [Copyrights and Licenses](https://docs.espressif.com/projects/esp-idf/en/latest/esp32/COPYRIGHT.html) | [espressif/esp-idf](https://github.com/espressif/esp-idf) |
| Wi-Fi, Bluetooth and PHY libraries | shipped with ESP-IDF | binary `.a` files of the radio stacks | Apache-2.0 (object code only) | [esp32-wifi-lib](https://github.com/espressif/esp32-wifi-lib), [esp32-bt-lib](https://github.com/espressif/esp32-bt-lib) |
| espressif/mdns | 1.13.1 (`^1.8.0` in `firmware/components/net/idf_component.yml`) | `player.local` name in Wi-Fi mode | Apache-2.0 | [ESP Component Registry](https://components.espressif.com/components/espressif/mdns) |
| LVGL | 9.6.0 (`~9.6.0` in `firmware/components/ui/idf_component.yml`) | user interface | MIT | [lvgl/lvgl](https://github.com/lvgl/lvgl) |
| TJpgDec | R0.03, the copy in LVGL 9.6 | album art JPEG decoding, `firmware/components/app/third_party/tjpgd/` (the README there lists the changes); LVGL's own copy is off (`CONFIG_LV_USE_TJPGD=n`) | ChaN's license (`LicenseRef-TJpgDec`): free use, modification and redistribution, keep the copyright notice in source | [elm-chan.org](http://elm-chan.org/fsw/tjpgd/00index.html) |
| dr_flac | 0.13.4, commit `dfe8377` | FLAC decoder | Unlicense OR MIT-0 | [mackron/dr_libs](https://github.com/mackron/dr_libs) |
| minimp3 | commit `ea99364` | MP3 decoder | CC0-1.0 | [lieff/minimp3](https://github.com/lieff/minimp3) |
| stb_vorbis | commit `2c980bb` | Ogg Vorbis decoder | MIT OR Unlicense | [nothings/stb](https://github.com/nothings/stb) |
| Inter | 4.1 | UI text, rendered to bitmap fonts in `firmware/components/ui/fonts/` | OFL-1.1 | [rsms/inter](https://github.com/rsms/inter) |
| Font Awesome Free | 5, the webfont copy in LVGL `v9.6.0` | UI icons, rendered into the same bitmap fonts | icons CC-BY-4.0, font OFL-1.1 | [fontawesome.com](https://fontawesome.com/license/free) |

Exact commits of the vendored decoders are in [firmware/components/core/third_party/README.md](firmware/components/core/third_party/README.md), the origin and changes of TJpgDec in [firmware/components/app/third_party/tjpgd/README.md](firmware/components/app/third_party/tjpgd/README.md). Exact versions of the ESP Component Registry packages are pinned in `firmware/dependencies.lock`.

The DAC driver for CS43131 and CS43198 (`firmware/components/audio_out/src/cs4313x.c`) was written from the Cirrus Logic datasheets. The Linux `cs43130.c` driver is GPL-2.0-only and was not used.

## Used only on a PC

| Component | Version | Where | License | Source |
|---|---|---|---|---|
| stb_image_write | 1.16 | PNG screenshots of the UI simulator (`host/sim/third_party/`) | MIT OR Unlicense | [nothings/stb](https://github.com/nothings/stb) |
| LVGL | 9.6.0, fetched by CMake | simulator and UI tests | MIT | [lvgl/lvgl](https://github.com/lvgl/lvgl) |
| lv_font_conv | 1.5.3 | converts Inter and Font Awesome to LVGL fonts (`tools/fonts/build_fonts.py`) | MIT | [lvgl/lv_font_conv](https://github.com/lvgl/lv_font_conv) |
| numpy, soundfile | any recent | generate decoder test vectors (`tools/gen_test_vectors.py`) | BSD-3-Clause | [numpy](https://numpy.org), [python-soundfile](https://github.com/bastibe/python-soundfile) |
| Zig | 0.16 (PyPI package `ziglang`) | C compiler for the host build on Windows | MIT | [ziglang.org](https://ziglang.org) |
| CMake, Ninja | 3.20+, any | host build | BSD-3-Clause, Apache-2.0 | [cmake.org](https://cmake.org), [ninja-build.org](https://ninja-build.org) |
| esptool | 4.x or 5.x | merges release images (`tools/release/make_release.py`), flashing | GPL-2.0-or-later; runs as a separate program, nothing is linked or copied into the project | [espressif/esptool](https://github.com/espressif/esptool) |
| REUSE tool | latest | license lint in CI | GPL-3.0-or-later; runs as a separate program | [fsfe/reuse-tool](https://github.com/fsfe/reuse-tool) |

## Loaded by the web flasher page

| Component | Version | Where | License | Source |
|---|---|---|---|---|
| ESP Web Tools | 10.4.0 (pinned), loaded from unpkg.com | `web-flasher/index.html`, flashing from the browser over Web Serial | Apache-2.0 | [esphome/esp-web-tools](https://github.com/esphome/esp-web-tools) |

## Not included

- AutoEQ profiles. The player reads `ParametricEQ.txt` files that the user downloads from [AutoEQ](https://github.com/jaakkopasanen/AutoEq) (MIT) and copies to the card. The repository contains none of them.
- Audio codecs planned for later versions (AAC, ALAC, Opus, WavPack) will be added to this list together with their code. Only decoders under permissive licenses are candidates.

## Binary releases

A firmware image contains the components from the first table. Their notices are collected in [NOTICE](NOTICE), including the TJpgDec notice and the full BSD, ISC and FatFs notices of the ESP-IDF parts, and the device shows NOTICE with the license texts in "Settings → About → Licenses". The notice list of picolibc (`COPYING.picolibc` in ESP-IDF, about 240 KB) is too long for NOTICE and the on-device viewer: `tools/release/make_release.py licenses` joins NOTICE, the license texts and that list into `esp32-music-player-<version>-licenses.txt`. Every release carries this file, and the web flasher page links it as `licenses.txt`.

Anyone who redistributes the firmware binary has to keep that license file (or NOTICE, the license texts and `COPYING.picolibc`) with it.
