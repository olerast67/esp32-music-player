# Участие в проекте / Contributing

Русская часть идёт первой, English version below: [Contributing in English](#contributing-in-english).

## Участие на русском

Проект принимает исправления кода, отчёты о работе с наушниками, картами и модулями, переводы, темы оформления, корпуса и документацию. Вопросы и фото сборок удобнее задавать в [Discussions](https://github.com/olerast67/esp32-music-player/discussions), ошибки и предложения оформляются в [Issues](https://github.com/olerast67/esp32-music-player/issues) по шаблонам. Уязвимости присылайте приватно, порядок описан в [SECURITY.md](SECURITY.md). Участники соблюдают [правила поведения](CODE_OF_CONDUCT.md).

### Подпись DCO

Каждый коммит подписывается строкой `Signed-off-by` по [Developer Certificate of Origin 1.1](https://developercertificate.org/). Подписью вы подтверждаете, что имеете право отдать этот код под лицензией проекта. Git добавляет строку сам:

```bash
git commit -s -m "audio_out: retry SBC-XQ after link loss"
```

Имя и почта в подписи должны совпадать с автором коммита. Проверка в CI отклоняет pull request, в котором есть коммит без подписи. Забытую подпись добавляет `git commit --amend -s` или `git rebase --signoff main`.

### Лицензии

- Код прошивки, ПК-части и инструментов распространяется под Apache-2.0. Каждый новый файл с кодом начинается строкой `// SPDX-License-Identifier: Apache-2.0` (в Python и CMake строка начинается с `#`).
- Файлы железа в `hardware/` распространяются под CERN-OHL-S-2.0, документация в `docs/` и README под CC BY-SA 4.0.
- Какой лицензии подчиняется каждый путь, записано в [REUSE.toml](REUSE.toml). CI проверяет это командой `reuse lint`.
- Чужой код добавляется только под разрешительной лицензией из списка: MIT, MIT-0, BSD-2-Clause, BSD-3-Clause, ISC, Zlib, Apache-2.0, CC0-1.0, Unlicense, для шрифтов OFL-1.1. Вместе с ним в [THIRD_PARTY.md](THIRD_PARTY.md) добавляется строка с версией, лицензией и ссылкой, а в README рядом с файлами фиксируется коммит источника.

### Запрещённый код

Прошивка линкуется с бинарными библиотеками Espressif, поэтому код под копилефтными и ограниченными лицензиями в неё не попадает. В проект нельзя приносить:

- Драйвер Linux `cs43130.c` и остальной код ядра Linux (GPL-2.0-only).
- Rockbox, FAAD2, libmad, ESP8266Audio, arduino-audio-tools, ESPuino (GPL).
- Helix MP3 и AAC (RPSL), FDK-AAC (лицензия FDK с патентным условием).
- BTstack (некоммерческая лицензия), libopenaptx 0.2.1 и новее (GPL-3.0 с ограничениями автора).
- WillyBilly06 и cfint (приёмники LDAC).
- Код из squeezelite-esp32, у которого в заголовке файла нет лицензии.
- Части кода этих проектов, в том числе отдельные таблицы и функции.

Драйверы микросхем пишутся по даташитам, чужие драйверы под GPL при этом не открываются. В коммитах указываются разделы даташита. Адреса и значения регистров из даташита кодом не считаются. `tools/check_licenses.py` ищет в `firmware/` и `host/` маркеры GPL, LGPL, RPSL, FDK и некоммерческих лицензий и названия запрещённых проектов, и CI падает, если что-то нашёл. Если строка только упоминает такую лицензию, добавьте в неё текст `license-check: allow`.

### Стиль кода

Полные правила лежат в [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md), на ревью проверяется:

- C17, 4 пробела, строки до 120 символов, настройки редактора в `.editorconfig`.
- Имена `модуль_действие()`, типы `имя_t`, константы заглавными буквами.
- Ошибки возвращаются как `0` или отрицательный `core_err_t`. В ядре нет `abort()`.
- Лог в ядре через `CORE_LOGE/W/I/D(TAG, ...)`, в платформенных компонентах через `ESP_LOGx`.
- `components/core` не подключает заголовки ESP-IDF и LVGL, `components/ui` не подключает заголовки ESP-IDF.
- Большие буферы выделяются через `core_malloc()`, на устройстве это PSRAM. В цикле воспроизведения память не выделяется.
- DSP считается во float32: литералы `1.0f`, функции `sinf`, `powf`; `double` на ESP32 эмулируется программно.
- Строки интерфейса пишутся на русском и английском через `tr()`. Маленьких подписей над заголовками нет нигде: ни в интерфейсе, ни в веб-интерфейсе, ни в README.
- Русские тексты документации следуют гайду автора: без длинных и коротких тире, без противопоставлений и метафор, с фактами и числами.

### Тесты

Новая функция ядра приходит с тестом в `host/tests/test_<модуль>_*.c`, где модуль один из `base`, `dsp`, `decoders`, `library`, `settings`, `player`. Тест собирается автоматически и связывается с библиотекой своего модуля. Для платформенных компонентов тесты переносимой части лежат в `firmware/components/<компонент>/test_host`. Перед pull request прогоните:

```bash
cmake -S host -B host/build -G Ninja -DPLAYER_SANITIZE=ON
cmake --build host/build
ctest --test-dir host/build --output-on-failure
python tools/check_licenses.py
```

Сборка прошивки для обеих плат и все команды для Windows, Linux и macOS описаны в [docs/guide/building-firmware.md](docs/guide/building-firmware.md).

### Новая плата

1. Скопируйте `firmware/components/board/src/board_lite.c` в `board_<имя>.c` и заполните таблицу `board_config_t` из [board.h](firmware/components/board/include/board.h). Неиспользуемые выводы ставятся в `-1`, весь файл оборачивается в `#if CONFIG_PLAYER_BOARD_<ИМЯ>`.
2. Добавьте вариант `PLAYER_BOARD_<ИМЯ>` в выбор платы в `firmware/components/board/Kconfig`.
3. Создайте `firmware/sdkconfig.defaults.<имя>`: плата, объём flash (`CONFIG_ESPTOOLPY_FLASHSIZE_8MB` или `_16MB`) и таблица разделов `partitions/8mb.csv` или `partitions/16mb.csv`.
4. Проверьте выводы. GPIO 0, 2, 5, 12 и 15 задают режим загрузки, GPIO12 при старте должен быть низким. GPIO 34-39 работают только на вход и без подтяжек. GPIO 6-11 заняты flash, 16 и 17 на модулях WROVER заняты PSRAM. АЦП при включённом Wi-Fi работает только на выводах ADC1 (32-39).
5. Добавьте плату в матрицу `.github/workflows/firmware.yml` с размером слота OTA, название в `BOARD_TITLES` файла `tools/release/make_release.py`, манифест и кнопку в `web-flasher/`.
6. Опишите подключение в `hardware/<имя>/README.md` с таблицей выводов и списком деталей.
7. Соберите прошивку: `idf.py -B build-<имя> -DSDKCONFIG=build-<имя>/sdkconfig "-DSDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.defaults.<имя>" build`.

### Pull request

- Одна задача на один pull request. Коммиты называются по компоненту: `ui: ...`, `core/dsp: ...`, `docs: ...`.
- Опишите, как проверяли: тесты, сборка, плата, наушники, файлы.
- Если изменилось поведение, обновите документацию и раздел ближайшей версии с пометкой Unreleased в [CHANGELOG.md](CHANGELOG.md).
- Изменения публичных заголовков (`core/include/core/*.h`, `ui/include/ui/*.h`, `include/` компонентов) обсуждаются в задаче до кода, потому что от них зависят другие модули.

---

## Contributing in English

The project welcomes code fixes, reports about headphones, cards and modules, translations, themes, enclosures and documentation. Ask questions and share builds in [Discussions](https://github.com/olerast67/esp32-music-player/discussions); report bugs and ideas in [Issues](https://github.com/olerast67/esp32-music-player/issues) with the templates. Send vulnerabilities privately as described in [SECURITY.md](SECURITY.md). Everyone follows the [Code of Conduct](CODE_OF_CONDUCT.md).

### DCO sign-off

Every commit carries a `Signed-off-by` line under the [Developer Certificate of Origin 1.1](https://developercertificate.org/). The sign-off states that you have the right to submit the code under the project license. Git adds it for you:

```bash
git commit -s -m "audio_out: retry SBC-XQ after link loss"
```

The name and e-mail must match the commit author. CI rejects a pull request with an unsigned commit. Add a forgotten sign-off with `git commit --amend -s` or `git rebase --signoff main`.

### Licenses

- Firmware, host code and tools are Apache-2.0. Every new source file starts with `// SPDX-License-Identifier: Apache-2.0` (in Python and CMake the line starts with `#`).
- Hardware files in `hardware/` are CERN-OHL-S-2.0, documentation in `docs/` and the READMEs CC BY-SA 4.0.
- [REUSE.toml](REUSE.toml) maps every path to its license; CI checks it with `reuse lint`.
- Third-party code is accepted only under a permissive license from this list: MIT, MIT-0, BSD-2-Clause, BSD-3-Clause, ISC, Zlib, Apache-2.0, CC0-1.0, Unlicense, and OFL-1.1 for fonts. Add a line with version, license and link to [THIRD_PARTY.md](THIRD_PARTY.md), and record the source commit in a README next to the files.

### Forbidden code

The firmware links Espressif's binary libraries, so copyleft and restricted code cannot go in. Do not bring:

- The Linux `cs43130.c` driver or other Linux kernel code (GPL-2.0-only).
- Rockbox, FAAD2, libmad, ESP8266Audio, arduino-audio-tools, ESPuino (GPL).
- Helix MP3 and AAC (RPSL), FDK-AAC (FDK license with a patent condition).
- BTstack (non-commercial license), libopenaptx 0.2.1 and later (GPL-3.0 with the author's restrictions).
- WillyBilly06 and cfint (LDAC receivers).
- Code from squeezelite-esp32 without an explicit license header in the file.
- Parts of the code of these projects, single tables and functions included.

Chip drivers are written from datasheets without opening GPL drivers; commit messages cite the datasheet sections. Register addresses and values from a datasheet count as facts and may be used. `tools/check_licenses.py` searches `firmware/` and `host/` for GPL, LGPL, RPSL, FDK and non-commercial license markers and the names of forbidden projects, and CI fails on a hit. If a line only mentions such a license, add `license-check: allow` to it.

### Code style

The full rules are in [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md). The review checks:

- C17, 4 spaces, lines up to 120 characters; editor settings in `.editorconfig`.
- Names `module_action()`, types `name_t`, constants in capitals.
- Errors are `0` or a negative `core_err_t`. No `abort()` in the core.
- Logging with `CORE_LOGE/W/I/D(TAG, ...)` in the core and `ESP_LOGx` in platform components.
- `components/core` includes no ESP-IDF or LVGL headers; `components/ui` includes no ESP-IDF headers.
- Big buffers come from `core_malloc()`, which is PSRAM on the device. The playback loop does not allocate.
- DSP runs in float32: `1.0f` literals, `sinf`, `powf`; the ESP32 emulates `double` in software.
- UI strings exist in Russian and English through `tr()`. No small captions above headings anywhere: UI, web UI, README.

### Tests

New core code comes with a test in `host/tests/test_<module>_*.c`, module being one of `base`, `dsp`, `decoders`, `library`, `settings`, `player`. The test is picked up automatically and linked with its module library. Platform components keep tests of their portable parts in `firmware/components/<component>/test_host`. Before a pull request run:

```bash
cmake -S host -B host/build -G Ninja -DPLAYER_SANITIZE=ON
cmake --build host/build
ctest --test-dir host/build --output-on-failure
python tools/check_licenses.py
```

Building the firmware for both boards on Windows, Linux and macOS is described in [docs/guide/building-firmware.md](docs/guide/building-firmware.md) (in Russian; the commands are the same for everyone).

### Adding a board

1. Copy `firmware/components/board/src/board_lite.c` to `board_<name>.c` and fill in the `board_config_t` table from [board.h](firmware/components/board/include/board.h). Unused signals are `-1`; wrap the file in `#if CONFIG_PLAYER_BOARD_<NAME>`.
2. Add `PLAYER_BOARD_<NAME>` to the board choice in `firmware/components/board/Kconfig`.
3. Create `firmware/sdkconfig.defaults.<name>` with the board, the flash size (`CONFIG_ESPTOOLPY_FLASHSIZE_8MB` or `_16MB`) and the partition table `partitions/8mb.csv` or `partitions/16mb.csv`.
4. Check the pins. GPIO 0, 2, 5, 12 and 15 are strapping pins, and GPIO12 must be low at boot. GPIO 34-39 are input-only without pull resistors. GPIO 6-11 belong to the flash, and 16 and 17 to the PSRAM on WROVER modules. With Wi-Fi on, the ADC works only on ADC1 pins (32-39).
5. Add the board to the matrix in `.github/workflows/firmware.yml` with its OTA slot size, a title in `BOARD_TITLES` of `tools/release/make_release.py`, and a manifest and button in `web-flasher/`.
6. Document the wiring in `hardware/<name>/README.md` with a pin table and a parts list.
7. Build: `idf.py -B build-<name> -DSDKCONFIG=build-<name>/sdkconfig "-DSDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.defaults.<name>" build`.

### Pull requests

- One topic per pull request. Prefix commit subjects with the component: `ui: ...`, `core/dsp: ...`, `docs: ...`.
- Describe how you tested: tests, build, board, headphones, files.
- When behaviour changes, update the documentation and the section of the next version, marked Unreleased, in [CHANGELOG.md](CHANGELOG.md).
- Changes to public headers (`core/include/core/*.h`, `ui/include/ui/*.h`, component `include/` folders) are discussed in an issue before the code, because other modules depend on them.
