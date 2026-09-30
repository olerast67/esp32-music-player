# Сборка из исходников

Прошивка собирается в ESP-IDF v6.1 под две платы: Lite (разметка flash 8 МБ) и Pro (16 МБ). Ядро, интерфейс и тесты собираются ещё и на ПК обычным CMake, без ESP-IDF и без платы. Правила кода и устройство слоёв описаны в [ARCHITECTURE.md](../ARCHITECTURE.md), порядок отправки изменений в [CONTRIBUTING.md](../../CONTRIBUTING.md).

## Что нужно

| Программа | Версия | Для чего |
|---|---|---|
| Git | любая свежая | исходники |
| Python | 3.10 и новее | ESP-IDF, инструменты проекта |
| ESP-IDF | v6.1, ветка `release/v6.1` | прошивка |
| CMake и Ninja | CMake 3.20 и новее | сборка на ПК |
| Компилятор C | GCC или Clang; на Windows zig из пакета `ziglang` | сборка на ПК |

Исследование рекомендует ветку `release/v6.1`, в ней исправлены ошибки A2DP тега v6.1 ([раздел 9.1](../RESEARCH.md#91-база)). CI собирает прошивку в контейнере `espressif/idf:release-v6.1`.

## Установка ESP-IDF

С версии 6.0 Espressif ставит ESP-IDF через установщик ESP-IDF Installation Manager (EIM).

### Windows

```powershell
winget install Espressif.EIM-CLI
eim install -i v6.1
```

Установщик можно также скачать с [dl.espressif.com/dl/eim](https://dl.espressif.com/dl/eim/), у него есть версия с окнами. После установки откройте терминал ESP-IDF, который создал установщик, или подключите окружение в PowerShell. На машине автора ESP-IDF лежит в `C:\Espressif`:

```powershell
$env:IDF_TOOLS_PATH = "C:\Espressif\tools"; . C:\Espressif\frameworks\esp-idf-v6.1\export.ps1
```

### Linux и macOS

EIM ставится на Debian и Ubuntu из APT-репозитория Espressif, на macOS через Homebrew (`brew tap espressif/eim`, затем `brew install eim`). Команды для своего дистрибутива есть в [документации Espressif](https://docs.espressif.com/projects/esp-idf/en/latest/esp32/get-started/index.html). Потом:

```bash
eim install -i v6.1
```

Ветку `release/v6.1` удобнее поставить старым способом, через git:

```bash
mkdir -p ~/esp && cd ~/esp
git clone -b release/v6.1 --recursive https://github.com/espressif/esp-idf.git esp-idf-v6.1
cd esp-idf-v6.1 && ./install.sh esp32
. ./export.sh        # в каждом новом терминале перед сборкой
```

## Исходники проекта

```bash
git clone https://github.com/olerast67/esp32-music-player.git
cd esp32-music-player
```

## Сборка прошивки

Для каждой платы своя папка сборки и свой `sdkconfig`, поэтому Lite и Pro можно держать собранными одновременно.

```bash
cd firmware
idf.py -B build-lite -DSDKCONFIG=build-lite/sdkconfig "-DSDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.defaults.lite" build
idf.py -B build-pro  -DSDKCONFIG=build-pro/sdkconfig  "-DSDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.defaults.pro"  build
```

Первая сборка идёт несколько минут: менеджер компонентов скачивает LVGL и mDNS в `firmware/managed_components`. Результат лежит в `firmware/build-lite/esp32_music_player.bin`.

| Файл | Что задаёт |
|---|---|
| `sdkconfig.defaults` | общее для всех плат: PSRAM, Bluetooth Classic без BLE, частота процессора, FAT с длинными именами |
| `sdkconfig.defaults.lite`, `.pro` | плата, объём flash, таблица разделов |
| `partitions/8mb.csv`, `16mb.csv` | разделы: два слота OTA по 3 МБ на Lite и по 4 МБ на Pro, ассеты, дамп сбоя |
| `components/board/src/board_*.c` | карта выводов платы |

Настройки проекта собраны в меню «Music player»:

```bash
idf.py -B build-lite -DSDKCONFIG=build-lite/sdkconfig menuconfig
```

Там выбирается плата, максимальная частота процессора (160 МГц по умолчанию, 240 МГц снижают автономию по проводу примерно на треть), размер буфера упреждающего чтения, включение Bluetooth и Wi-Fi.

Образ приложения должен помещаться в слот OTA: 3 МБ на Lite, 4 МБ на Pro. Размер по разделам показывает `idf.py -B build-lite size`, CI проверяет предел на каждой сборке.

Чтобы собрать один компонент без линковки всей прошивки:

```bash
cmake --build build-lite --target __idf_audio_out
```

## Запись и лог

```bash
idf.py -B build-lite -DSDKCONFIG=build-lite/sdkconfig "-DSDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.defaults.lite" -p COM5 flash monitor
```

Перед записью выключите питание от аккумулятора выключателем плеера. Остальные способы прошивки описаны в [flashing.md](flashing.md).

## Файлы релиза

`tools/release/make_release.py` собирает из папок сборки полный образ для адреса `0x0`, образ приложения для OTA, манифесты для веб-прошивальщика, архив веб-прошивальщика и `SHA256SUMS.txt`:

```bash
python tools/release/make_release.py all --version 0.1.0 --build lite=firmware/build-lite --build pro=firmware/build-pro --out dist
```

Скрипт склеивает образы через esptool (`python -m pip install esptool`), смещения берёт из `flasher_args.json` папки сборки. Если esptool не установлен, образы склеивает встроенный код с тем же результатом. На тег `v*` эти файлы собирает CI (`.github/workflows/release.yml`) и выкладывает в релиз GitHub.

## Сборка и тесты на ПК

Ядро (`firmware/components/core`) и интерфейс (`firmware/components/ui`) не зависят от ESP-IDF и собираются на ПК вместе с тестами.

Linux и macOS, системный компилятор:

```bash
cmake -S host -B host/build -G Ninja -DPLAYER_SANITIZE=ON
cmake --build host/build
ctest --test-dir host/build --output-on-failure
```

Windows без Visual Studio: компилятором служит zig. Путь к файлу toolchain нужен полный: относительный путь CMake 4 ищет от папки сборки и от `host/`.

```powershell
python -m pip install cmake ninja ziglang
cmake -S host -B host/build -G Ninja "-DCMAKE_TOOLCHAIN_FILE=$PWD\host\cmake\zig-toolchain.cmake"
cmake --build host/build
ctest --test-dir host/build --output-on-failure
```

| Опция | Что делает |
|---|---|
| `-DPLAYER_SANITIZE=ON` | AddressSanitizer и UBSan, на Linux и macOS |
| `-DPLAYER_BUILD_UI=OFF` | без LVGL, интерфейса и симулятора: собирается быстрее |

Тесты лежат в `host/tests/test_<модуль>_*.c`, модули называются `base`, `dsp`, `decoders`, `library`, `settings`, `player`. Тестовые файлы в `host/tests/data` генерирует `tools/gen_test_vectors.py`. У компонентов `audio_out`, `hmi` и `net` свои тесты на ПК в `firmware/components/<компонент>/test_host`:

```bash
cmake -S firmware/components/net/test_host -B host/build-net -G Ninja
cmake --build host/build-net
ctest --test-dir host/build-net --output-on-failure
```

## Симулятор интерфейса

Симулятор рисует экраны плеера без платы: интерфейс на LVGL работает с демонстрационной медиатекой из `host/fake`, а сценарий нажатий берётся из текстового файла.

```bash
host/build/player_sim host/sim/scripts/tour.txt docs/screenshots
# или
cmake --build host/build --target screenshots
```

Сценарий `host/sim/scripts/tour.txt` проходит по экранам и сохраняет снимки PNG в масштабе 2×. Основные команды сценария:

| Команда | Что делает |
|---|---|
| `open home`, `open now_playing`, `open artists` | открыть экран |
| `key select`, `key select_long`, `key back` | нажать кнопку |
| `rotate 3`, `rotate -3` | повернуть колесо на N щелчков |
| `theme light`, `lang en` | тема и язык |
| `set dsp.eq_enabled true` | поменять настройку |
| `wait 300` | подождать N миллисекунд симулятора |
| `shot имя` | сохранить снимок `имя.png` |

CI (`.github/workflows/host.yml`) запускает этот сценарий на каждом коммите и прикладывает снимки к сборке как артефакт `ui-screenshots`.

## Веб-интерфейс без платы

`tools/mock_web_api.py` поднимает на ПК копию API плеера из [WEB_API.md](../WEB_API.md) и отдаёт файлы из `firmware/components/web/www`, правки видны после перезагрузки страницы. Загрузка файлов и OTA в нём ограничены скоростью 300 КБ/с, как на ESP32.

```bash
python tools/mock_web_api.py --port 8080
```

Страница открывается по адресу `http://localhost:8080`.
