# esp32-music-player

Open-source music player on ESP32 (firmware + hardware). Architecture and rules: `docs/ARCHITECTURE.md`. Hardware decisions: `docs/RESEARCH.md`. Web API: `docs/WEB_API.md`.

## Build commands (Windows machine of the author)

Host (core, tests, simulator) with zig as the C compiler:

```bash
export PATH="/c/Users/olerast/AppData/Roaming/Python/Python310/Scripts:$PATH"
cmake -S host -B C:/builds/emp/host -G Ninja -DCMAKE_TOOLCHAIN_FILE="$PWD/host/cmake/zig-toolchain.cmake"   # add -DPLAYER_BUILD_UI=OFF to skip LVGL
cmake --build C:/builds/emp/host
ctest --test-dir C:/builds/emp/host --output-on-failure
```

Firmware (PowerShell):

```powershell
$env:IDF_TOOLS_PATH = "C:\Espressif\tools"; . C:\Espressif\frameworks\esp-idf-v6.1\export.ps1 *> $null
cd firmware
idf.py -B "C:/builds/emp/lite" "-DSDKCONFIG=C:/builds/emp/lite/sdkconfig" "-DSDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.defaults.lite" build
idf.py -B "C:/builds/emp/pro" "-DSDKCONFIG=C:/builds/emp/pro/sdkconfig" "-DSDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.defaults.pro"  build
```

In PowerShell keep every argument that contains `C:` in quotes, otherwise it is parsed as a PowerShell parameter. The repository lives in `C:\projects\esp32-music-player`, build directories in `C:/builds/emp`.

Compile one component only: `cmake --build C:/builds/emp/lite --target __idf_<component>` (e.g. `__idf_audio_out`).

## Rules

- `components/core` is portable C17: no ESP-IDF, no LVGL. `components/ui` has LVGL but no ESP-IDF.
- Public contracts are the headers in `core/include/core/`, `ui/include/ui/`, and each platform component's `include/`. Change them deliberately and update every user.
- Every source file starts with `// SPDX-License-Identifier: Apache-2.0`. Third-party code only under permissive licenses (list of forbidden code in CONTRIBUTING.md).
- Big buffers via `core_malloc()` (PSRAM on the device); no allocations in the audio loop.
- UI texts in Russian and English via `tr()`. No small captions above headings (eyebrow/kicker labels), anywhere: UI, web UI, README.
- Russian public texts (README, guides) follow the author's writing guide: skill `olerast-writing`.
