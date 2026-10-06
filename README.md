# esp32-music-player

Открытый музыкальный плеер на ESP32 с выходом на проводные и Bluetooth-наушники, медиатекой на карте microSD и управлением колесом и кнопками.

[![Host tests](https://github.com/olerast67/esp32-music-player/actions/workflows/host.yml/badge.svg)](https://github.com/olerast67/esp32-music-player/actions/workflows/host.yml)
[![Firmware](https://github.com/olerast67/esp32-music-player/actions/workflows/firmware.yml/badge.svg)](https://github.com/olerast67/esp32-music-player/actions/workflows/firmware.yml)
[![Checks](https://github.com/olerast67/esp32-music-player/actions/workflows/checks.yml/badge.svg)](https://github.com/olerast67/esp32-music-player/actions/workflows/checks.yml)
[![License: Apache-2.0](https://img.shields.io/badge/firmware-Apache--2.0-blue.svg)](LICENSE)
[![Hardware: CERN-OHL-S-2.0](https://img.shields.io/badge/hardware-CERN--OHL--S--2.0-green.svg)](LICENSES/CERN-OHL-S-2.0.txt)

English: [README.en.md](README.en.md)

| | | | |
|---|---|---|---|
| ![Сейчас играет](docs/screenshots/now_playing.png) | ![Главное меню](docs/screenshots/home.png) | ![Исполнители](docs/screenshots/artists.png) | ![Настройки](docs/screenshots/settings.png) |

Снимки экрана сняты в симуляторе интерфейса на ПК, треки и обложки в них демонстрационные.

Состояние на 30.09.2026: версия 0.1 в разработке. Код ядра и интерфейса проверяется тестами на ПК, на железе прошивку ещё не проверяли. Плату Pro пока проектируют, собрать сейчас можно Lite из готовых модулей.

## Что работает и что в планах

| Функция | В версии 0.1 | Позже |
|---|---|---|
| Форматы | FLAC, WAV, AIFF, MP3, Ogg Vorbis, DSD (DSF, DFF) через DoP | AAC, ALAC, Opus, WavPack |
| Без пауз между треками | да, включая MP3 с заголовком LAME | |
| ReplayGain | трек, альбом, авто | |
| Эквалайзер | параметрический на 10 полос, импорт профилей AutoEQ, кроссфид | |
| Медиатека | свой индекс на карте, теги на кириллице (CP1251, UTF-8), папки, плейлисты M3U, CUE | |
| Воспроизведение | очередь, перемешивание, повтор, продолжение с места | главы M4B, закладки аудиокниг |
| Bluetooth-наушники | A2DP: SBC-XQ 452 кбит/с с откатом на SBC 328 кбит/с, кнопки наушников | AAC; aptX и LDAC после замера нагрузки на процессор |
| Веб-интерфейс | загрузка файлов, настройки, эквалайзер, обновление прошивки | синхронизация с Navidrome и подкасты по RSS |
| Интерфейс | экран 320×240, темы тёмная, светлая и контрастная, русский и английский | |
| Платы | Lite из модулей | Pro со сменной аудиоплатой, порт на ESP32-S31 |
| Сеть | | интернет-радио и DLNA в отдельном режиме «Сеть» |

Полный список функций и причины решений лежат в [исследовании](docs/RESEARCH.md), изменения по версиям в [CHANGELOG.md](CHANGELOG.md), планы по этапам в [роадмапе](docs/ROADMAP.md).

## Две сборки

| | Lite | Pro |
|---|---|---|
| Основа | Espressif ESP32-DevKitC-VE (ESP32-WROVER-E, 8 МБ flash, 8 МБ PSRAM) | своя плата на ESP32-WROVER-E-N16R8 |
| Звук | модули PCM5102A и TPA6132, шум около 5,5 мкВ(A) | сменная аудиоплата: IEM на CS43131 или Power на CS43198 и OPA1622 |
| Управление | энкодер EC11 и 6 кнопок, переключатель HOLD | механическое колесо ALPS, кнопки, Hold |
| Карта | microSD по SPI | microSD по SDMMC 4-bit, картридер на USB-C |
| Цена деталей | около $35-45 за штуку (оценка) | $62-74 за штуку при партии 10 (оценка) |
| Состояние | гайд по сборке готов, на железе не проверен | в разработке, схемы ещё нет |

Гайд по сборке: [hardware/lite](hardware/lite/README.md). Концепция Pro: [hardware/pro](hardware/pro/README.md).

## Быстрый старт

1. Соберите Lite по [гайду со схемой и таблицей выводов](hardware/lite/README.md).
2. Прошейте плату из браузера или через esptool по [инструкции](docs/guide/flashing.md). Нужен компьютер с Chrome или Edge.
3. Отформатируйте карту в FAT32 и скопируйте на неё музыку в любые папки. Устройство карты описано в [руководстве](docs/guide/usage.md#карта-памяти).

Управление, меню, Bluetooth и веб-интерфейс описаны в [руководстве пользователя](docs/guide/usage.md). Ответы на частые вопросы собраны в [FAQ](docs/guide/faq.md), типичные неисправности в [решении проблем](docs/guide/troubleshooting.md).

## Форматы и звук без потерь

По проводу плеер играет без потерь FLAC, WAV и AIFF. Файл идёт в ЦАП на своей частоте от 44,1 до 192 кГц без пересэмплирования. Если эквалайзер, ReplayGain и кроссфид выключены, отсчёты доходят до входа ЦАПа без изменений, это видно в строке состояния. На Lite у ЦАПа PCM5102A нет своей регулировки громкости, поэтому без изменений отсчёты проходят там только на полной громкости. FLAC 24/96 по расчёту пойдёт, 24/192 до замеров на стенде не гарантируется. DSD (DSF, DFF) плеер передаёт как DoP, для этого нужен ЦАП, который принимает DoP: у PCM5102A на Lite этого нет.

С потерями плеер играет MP3 и Ogg Vorbis. MQA и файлы с DRM не поддерживаются.

## Bluetooth

Плеер передаёт звук в обычные беспроводные наушники по A2DP. По умолчанию он пробует SBC-XQ на 452 кбит/с. Если наушники его не принимают, плеер переходит на SBC 328 кбит/с и запоминает это для этих наушников. Фактический кодек, bitpool и битрейт видны на экране. Bluetooth всегда передаёт звук с потерями, файлы выше 48 кГц для него понижаются до 44,1 или 48 кГц. Проводной выход, Bluetooth и Wi-Fi работают по очереди: у классического ESP32 не хватает внутренней памяти на всё сразу.

## Веб-интерфейс

В режиме Wi-Fi плеер поднимает свою точку доступа или подключается к домашней сети. Страница `http://player.local` открывается в браузере телефона или компьютера: загрузка и удаление файлов на карте, настройки, профили эквалайзера, журнал прослушиваний, обновление прошивки. API описан в [docs/WEB_API.md](docs/WEB_API.md). Входа по паролю у веб-интерфейса нет, подробности в [SECURITY.md](SECURITY.md).

## Сборка из исходников

```bash
# ядро, интерфейс, тесты и симулятор на ПК
cmake -S host -B host/build -G Ninja
cmake --build host/build && ctest --test-dir host/build --output-on-failure

# прошивка Lite в ESP-IDF v6.1
cd firmware
idf.py -B build-lite -DSDKCONFIG=build-lite/sdkconfig "-DSDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.defaults.lite" build
```

Установка ESP-IDF на Windows, Linux и macOS, сборка Pro, тесты и симулятор описаны в [docs/guide/building-firmware.md](docs/guide/building-firmware.md). Устройство кода и правила описаны в [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md).

## Структура репозитория

```
firmware/                 прошивка ESP-IDF
├── main/                 app_main()
├── components/core/      переносимое ядро на C17: декодеры, DSP, медиатека, настройки, плеер
├── components/ui/        интерфейс на LVGL 9, собирается и на ПК
├── components/board/     карты выводов плат Lite и Pro
├── components/audio_out/ проводной выход I2S, драйвер CS43131, Bluetooth A2DP
├── components/hmi/       экран, энкодер, кнопки, батарея, питание
├── components/net/       Wi-Fi, веб-сервер, API, OTA
├── components/web/       файлы веб-интерфейса
├── partitions/           разметки flash 8 и 16 МБ
└── sdkconfig.defaults*   настройки сборки для плат
host/                     сборка на ПК: тесты, симулятор, заглушки
hardware/                 гайды по сборке, схемы, BOM
web-flasher/              страница прошивки из браузера
tools/                    шрифты, тестовые файлы, выпуск релизов, проверка лицензий
docs/                     архитектура, исследование, API, руководства
```

## Участие

Исправления, отчёты о работе с наушниками и модулями, переводы и темы принимаются через задачи и pull request. Коммиты подписываются по DCO (`git commit -s`), чужой код принимается только под разрешительными лицензиями. Правила в [CONTRIBUTING.md](CONTRIBUTING.md), поведение в [CODE_OF_CONDUCT.md](CODE_OF_CONDUCT.md).

## Лицензии

| Что | Лицензия |
|---|---|
| Прошивка, ПК-часть, инструменты | [Apache-2.0](LICENSE) |
| Схемы, платы, BOM, гайды по сборке в `hardware/` | [CERN-OHL-S-2.0](LICENSES/CERN-OHL-S-2.0.txt) |
| Документация в `docs/` | [CC BY-SA 4.0](LICENSES/CC-BY-SA-4.0.txt) |
| Чужие компоненты | [THIRD_PARTY.md](THIRD_PARTY.md), уведомления в [NOTICE](NOTICE) |

Лицензия каждого файла указана в [REUSE.toml](REUSE.toml). Apache-2.0 прав на название проекта не даёт: изменённую сборку нельзя выдавать за официальную. Кто продаёт устройства с этой прошивкой, сам отвечает за сертификацию FCC и CE, квалификацию Bluetooth SIG и, когда в прошивке появится AAC, за патентную лицензию AAC. Раздел составлен для проекта и юридической консультацией не является.

Автор железо не продаёт. В Россию и Беларусь ничего физического не отправляется: прошивка, схемы и BOM открыты, модули и аккумулятор покупаются у местных продавцов.

## Благодарности

- [Tangara](https://www.crowdsupply.com/cool-tech-zone/tangara) от Cool Tech Zone: открытый плеер на ESP32-WROVER-E, его код и задачи владельцев определили многие требования к этому проекту.
- [Rockbox](https://www.rockbox.org): формат `.scrobbler.log` и много лет опыта альтернативных прошивок для плееров.
- [AutoEQ](https://github.com/jaakkopasanen/AutoEq) Яакко Пасанена: профили эквалайзера для тысяч моделей наушников.
- [LVGL](https://lvgl.io): графическая библиотека интерфейса.
- [Espressif](https://www.espressif.com): ESP-IDF, стеки Bluetooth и Wi-Fi.
- [ESP Web Tools](https://esphome.github.io/esp-web-tools/) от ESPHome: прошивка из браузера.
- Авторы [dr_libs](https://github.com/mackron/dr_libs), [minimp3](https://github.com/lieff/minimp3), [stb](https://github.com/nothings/stb), шрифта [Inter](https://rsms.me/inter/) и [Font Awesome](https://fontawesome.com).
