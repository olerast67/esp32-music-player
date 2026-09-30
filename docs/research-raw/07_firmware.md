# Архитектура прошивки и программный стек

# Архитектура прошивки и программный стек open-source DAP на ESP32

Дата исследования: 30.09.2026. Лимит WebSearch в этой сессии был исчерпан, поэтому всё собрано через WebFetch/curl по первоисточникам: GitHub, реестр компонентов Espressif, документация ESP-IDF, даташиты, RFC. Исходники Tangara я клонировал и прочитал сам: `git.sr.ht/~jacqueline/tangara-fw`, main на 17.08.2026, зеркало на Codeberg. Все оценки помечены словом **«оценка»**.

## 0. Главные выводы

1. **У Tangara весь звук идёт через 48 кГц / 16 бит, в том числе на проводной выход.** В [`processor.cpp`](https://codeberg.org/cool-tech-zone/tangara-fw/src/branch/main/src/tangara/audio/processor.cpp) зашит `kTargetFormat = 48000 Гц, 2 канала, 16 бит`. Комментарий в коде объясняет это тем, что Bluetooth-выход не умеет менять формат на лету. Ресемплер там speexdsp с `SPEEX_RESAMPLER_QUALITY_MIN` ([`resample.cpp`](https://codeberg.org/cool-tech-zone/tangara-fw/src/branch/main/src/tangara/audio/resample.cpp)). Внутренний тип сэмпла `int16_t`, 24-битные файлы урезаются с дизерингом ([`sample.hpp`](https://codeberg.org/cool-tech-zone/tangara-fw/src/branch/main/src/codecs/include/sample.hpp)). Отсюда главное измеримое преимущество нашей прошивки: **bit-perfect на проводном выходе с родной частотой (44.1/48/88.2/96, а если потянет железо, то 176.4/192) и 24 битами**, а для Bluetooth отдельный формат.
2. **Базовая платформа: ESP-IDF v6.1** (вышла 27.08.2026, предварительная поддержка ESP32-S31) или v6.0.x (v6.0 вышла 20.03.2026). Tangara до сих пор сидит на IDF 5.5.0 ([dependencies.lock](https://codeberg.org/cool-tech-zone/tangara-fw/src/branch/main/dependencies.lock)).
3. **Аудиоконвейер лучше писать свой** по схеме Tangara «чтение → декодер → обработка → выход», но с 32-битными сэмплами и отдельным форматом для каждого выхода. ESP-ADF v2 находится в режиме поддержки, ADF v3/ESP-GMF заточены под IoT и распространяются под ограниченной лицензией Espressif. ESP32-audioI2S умеет только 16–48 кГц и всегда отдаёт 48 кГц. arduino-audio-tools и ESP32-audioI2S под GPL-3.0.
4. **esp_audio_codec и esp_audio_effects — закрытые `.a`-библиотеки** под лицензией «Espressif Modified MIT»: использовать их можно только с чипами Espressif. С GPL-прошивкой они без отдельного исключения не совместимы. Держать их надо как опциональный плагин, например для AAC.
5. **Bluetooth.** С IDF 5.5 в Bluedroid есть путь «external codec» (`BT_A2DP_USE_EXTERNAL_CODEC`, `esp_a2d_source_register_stream_endpoint`, `esp_a2d_source_audio_data_send`). В v6.1 появился пример [a2dp_source_aac](https://github.com/espressif/esp-idf/tree/v6.1/examples/bluetooth/bluedroid/classic_bt/a2dp_source_aac) для ESP32 и ESP32-S31. Значит, SBC с высоким bitpool и собственным буфером, а возможно и AAC, делаются без форка стека. Tangara ради SBC-XQ стек форкнула.
6. **Потолок CPU.** Реальные данные зрелого проекта squeezelite-esp32 на ESP32-WROVER: FLAC и ALAC до 96 кГц, PCM до 192 кГц (в 16-битной сборке), эквалайзер только до 48 кГц в 16-битном режиме. Моя оценка: FLAC 24/192 на классическом ESP32 возможен только впритык, с ним нужен прототип и замеры.
7. **ESP-DSP** (Apache-2.0): biquad во float на ESP32 стоит 17 тактов на сэмпл на секцию. 10 полос стерео при 96 кГц дают около 13.6 % одного ядра на 240 МГц, при 44.1 кГц около 6.3 %.

---

## 1. Базовая платформа: ESP-IDF, FreeRTOS, PSRAM

### 1.1 Версии ESP-IDF в 2026 году

| Версия | Дата | Что важно для DAP | Источник |
|---|---|---|---|
| v6.0 | 20.03.2026 | Удалены legacy-драйверы (в том числе I2S), стандарты gnu23 и gnu++26, libc заменена на Picolibc, предупреждения по умолчанию считаются ошибками, mbedTLS 4.x | [release v6.0](https://github.com/espressif/esp-idf/releases/tag/v6.0) |
| v6.0.3 | 02.09.2026 | Исправления, в том числе безопасности | [releases](https://github.com/espressif/esp-idf/releases) |
| v6.1 | 27.08.2026 | Предварительная поддержка ESP32-S31, `CONFIG_SPIRAM_ENC_EXEMPT`, пример A2DP-источника с AAC | [release v6.1](https://github.com/espressif/esp-idf/releases/tag/v6.1) |
| v5.5.5 | 17.07.2026 | Ветка 5.5, на которой сидит Tangara | [releases](https://github.com/espressif/esp-idf/releases) |
| v5.2.8 | 11.09.2026 | Последний выпуск ветки 5.2, EOL | там же |

Политика поддержки: каждая минорная версия живёт **30 месяцев**, из них 12 месяцев «service» и 18 месяцев «maintenance» ([SUPPORT_POLICY.md](https://github.com/espressif/esp-idf/blob/master/SUPPORT_POLICY.md)). Если стартовать на v6.1, поддержка по формуле продлится примерно до февраля 2029 (оценка по формуле).

**Рекомендация:** зафиксировать v6.1.x в CI и в `idf_component.yml`, а на v6.2 переходить, когда у ESP32-S31 снимут статус preview. Сразу писать код на новых драйверах (`driver/i2s_std.h`), legacy-драйверов в 6.x уже нет.

### 1.2 Классический ESP32: ресурсы

- CoreMark: одно ядро на 240 МГц даёт **539.98** (2.25/МГц), два ядра **1079.96**; 520 КБ SRAM ([даташит ESP32 v5.3](https://www.espressif.com/sites/default/files/documentation/esp32_datasheet_en.pdf)). У ESP32-S3 на двух ядрах **1329.92** (5.54/МГц) ([даташит S3](https://www.espressif.com/sites/default/files/documentation/esp32-s3_datasheet_en.pdf)). Получается, что на одно ядро S3 примерно на 23 % быстрее. Я использую этот коэффициент, чтобы пересчитывать замеры с S3 на ESP32 (оценка).
- FPU только одинарной точности, `double` эмулируется программно и «очень медленный»; рекомендован `-O2` ([Speed Optimization](https://docs.espressif.com/projects/esp-idf/en/latest/esp32/api-guides/performance/speed.html)).
- PSRAM: ESP32 напрямую адресует **до 4 МБ**. Когда флеш-кэш выключен, например во время записи во флеш, «external RAM also becomes inaccessible» ([External RAM](https://docs.espressif.com/projects/esp-idf/en/latest/esp32/api-guides/external-ram.html)). **Вывод для архитектуры:** хвост аудиобуфера и DMA должны лежать во внутренней RAM. Во время воспроизведения нельзя писать во внутренний флеш (NVS, LittleFS, OTA), кроме коротких отложенных коммитов на паузе. Базу и настройки плеера логичнее хранить на SD.
- Примерный бюджет памяти по ESP-ADF: Bluetooth без PSRAM занимает около 140 КБ, Wi-Fi 50 КБ и больше. В hello_world свободно примерно 290 КБ внутренней DRAM ([ADF design considerations](https://docs.espressif.com/projects/esp-adf/en/release-v2.x/design-guide/design-considerations.html)). Вывод: Wi-Fi включать только в режиме «синхронизация/обновление», а не во время BT-воспроизведения.

### 1.3 I2S и тактирование

В ESP-IDF для ESP32 доступен `I2S_CLK_SRC_APLL`. Для 24-битного слота `mclk_multiple` должен делиться на 3 (например, 384). DMA-буфер ограничен 4092 байтами на дескриптор ([I2S docs](https://docs.espressif.com/projects/esp-idf/en/latest/esp32/api-reference/peripherals/i2s.html)). Tangara тактирует I2S от APLL ([`i2s_dac.cpp`](https://codeberg.org/cool-tech-zone/tangara-fw/src/branch/main/src/drivers/i2s_dac.cpp)), то есть 44.1-кратные частоты на классическом ESP32 точные. Расчёт: при 192 кГц, 32-битном слоте и стерео (8 байт на фрейм) один дескриптор вмещает 511 фреймов, это **2.66 мс**. Для запаса около 20 мс нужно 8 дескрипторов.

---

## 2. Фреймворк: ESP-ADF против GMF против Arduino-библиотек против своего конвейера

| Вариант | Лицензия | Статус 2026 | Плюсы | Минусы для hi-fi DAP |
|---|---|---|---|---|
| **ESP-ADF v2.x** | ESPRESSIF MIT (только чипы Espressif) | v2.8 от 17.03.2026 на IDF 5.5.3, ветка `release/v2.x` получает только исправления ([release](https://github.com/espressif/esp-adf/releases/tag/v2.8), [README](https://github.com/espressif/esp-adf)) | Готовые элементы и BT-сервис | Тупиковая ветка, в кодеках бинарники, pipeline с ringbuffer'ами тяжёлый |
| **ESP-ADF v3 / ESP-GMF** | Espressif Modified MIT | Активно развивается, нужен IDF ≥ 5.5.2; упор на IoT, AI и MCP ([esp-gmf](https://github.com/espressif/esp-gmf)) | Лёгкое ядро (от 7 КБ RAM), `esp_bt_audio` с Classic и LE Audio | Зависит от закрытых esp_audio_codec и esp_audio_effects, лицензия не OSI и не совместима с GPL, API ещё меняется |
| **ESP32-audioI2S** | GPL-3.0 | Активен ([repo](https://github.com/schreibfaul1/ESP32-audioI2S)) | Много форматов, простой | По README: «ESP32 is suitable to a limited extent», **16–48 кГц**, выход всегда 48 кГц. Hi-res не подходит |
| **arduino-audio-tools** | GPL-3.0 | Активен ([repo](https://github.com/pschatzmann/arduino-audio-tools)) | Десятки кодеков-обёрток, быстрые прототипы | GPL, Arduino-слой, нет гарантий по real-time и bit-perfect; автор сам советует избегать MP3/AAC на МК |
| **ESP32-A2DP** (pschatzmann) | Apache-2.0 | Активен ([repo](https://github.com/pschatzmann/ESP32-A2DP)) | Удобная обёртка над A2DP | Только обёртка над тем же Bluedroid |
| **Свой конвейер на ESP-IDF (C++)** | Своя | Схема проверена Tangara | Полный контроль над форматами, приоритетами, буферами, bit-perfect | Больше работы |

**Выбор: свой конвейер на чистом ESP-IDF.** GMF и esp_audio_codec подключать только как опциональные компоненты за флагом Kconfig: `DAP_USE_ESPRESSIF_CODECS=n` по умолчанию.

---

## 3. esp_audio_codec и esp_audio_effects: лицензия и цифры

### 3.1 esp_audio_codec 2.6.2 (07.08.2026)

- Лицензия [«Espressif Modified MIT»](https://components-file.espressif.com/components/espressif/esp_audio_codec/2.6.2/license.txt): «Permission is hereby granted for use EXCLUSIVELY with Espressif Systems products». Распространять для не-Espressif продуктов запрещено.
- В архиве компонента лежат **только статические библиотеки** `lib/<chip>/libesp_audio_codec.a`, для ESP32 это около 4.38 МБ. В исходниках есть только файлы регистрации кодеков. Я проверил это по архиву из [реестра](https://components.espressif.com/components/espressif/esp_audio_codec).
- Декодеры: AAC (LC, HE, HEv2), MP3, FLAC (8–192 кГц, 16/24/32 бит), ALAC (до 384 кГц, 16/24/32 бит), Opus, Vorbis (**только 16 бит**), SBC, LC3 и другие. Энкодеры: AAC-LC (до 96 кГц, 16 бит, CBR до 160 кбит/с), SBC (bitpool 2–250), LC3, Opus, ALAC ([README](https://components-file.espressif.com/components/espressif/esp_audio_codec/2.6.2/readme.md)).
- Замеры из README сделаны на ESP32-S3R8 на 240 МГц:

| Декодер | Частота, каналы | Heap, КБ | CPU, % |
|---|---|---|---|
| FLAC | 44.1 кГц, 2 | 89.4 | 8.0 |
| MP3 | 44.1 кГц, 2 | 28 | 8.17 |
| AAC-LC | 48 кГц, 2 | 51.2 | 6.75 |
| Opus | 48 кГц, 2 | 26.6 | 5.86 |
| SBC | 48 кГц, 2 | 0.21 | 8.14 |
| LC3 | 48 кГц, 2 | 1.36 | 17.5 |

| Энкодер | Условия | Heap, КБ | CPU, % |
|---|---|---|---|
| AAC-LC | 48 кГц, 2, 90 кбит/с | 51.4 | 12.9 |
| SBC | 48 кГц, 2 | 1.85 | 9.55 |
| LC3 | 48 кГц, 2 | 3.67 | **46.57** |
| Opus | 48 кГц, 2, 90 кбит/с, complexity 0 | 29.4 | 24.9 |

Декодерам нужен стек около 20 КБ (примечание в README). У Tangara задача декодера получает ровно 20 КБ стека в PSRAM ([tasks.cpp](https://codeberg.org/cool-tech-zone/tangara-fw/src/branch/main/src/tasks/tasks.cpp)).

### 3.2 esp_audio_effects 1.4.3 (20.09.2026)

Лицензия та же, Espressif Modified MIT, распространяется бинарниками. Модули: ALC, ресемплинг (4–192 кГц, s16/s24/s32), EQ (HP, LP, shelf, peak), DRC, MBC, fade, mixer, sonic ([реестр](https://components.espressif.com/components/espressif/esp_audio_effects)). Замеры из документации архива, ESP32-S3 на 240 МГц:
- **EQ**, на один фильтр при 8 кГц моно: 0.09 % для s16, 0.23 % для s24, 0.20 % для s32. Нагрузка = (fs/8000) × каналы × фильтры × base. **10 полос при 96 кГц стерео s32 дают около 48 %**, при 44.1 кГц s16 около 9.9 %. Это дорого, свой biquad на ESP-DSP выходит в 2–3 раза дешевле (раздел 6).
- **Ресемплинг** 44.1→48 кГц моно: 1.4 / 1.7 / 2.0 % для complexity 1/2/3; 96→48: 1.4 / 1.6 / 2.2 %; 88.2→44.1: 1.0 / 1.3 / 1.5 %. Для стерео умножать на 2.

---

## 4. Разбор прошивки Tangara

### 4.1 Структура и стек

| Что | Факт | Источник |
|---|---|---|
| Лицензия прошивки | GPL-3.0-only, разметка по стандарту REUSE | [REUSE.toml](https://codeberg.org/cool-tech-zone/tangara-fw/src/branch/main/REUSE.toml) |
| IDF | 5.5.0, плюс форк компонентов IDF (esp-idf на Codeberg) | [dependencies.lock](https://codeberg.org/cool-tech-zone/tangara-fw/src/branch/main/dependencies.lock), [org](https://codeberg.org/cool-tech-zone) |
| Каталоги `src/` | `codecs`, `drivers`, `graphics`, `locale`, `main`, `memory`, `tangara/{audio,database,ui,lua,input,events,system_fsm,battery,tts,...}`, `tasks`, `util` | репозиторий |
| Кодеки | libmad (MP3, GPL-2.0+), Tremor (Vorbis), dr_flac, libopus/opusfile, WavPack, ALAC (alac.c Хаммертона, MIT), WAV. **AAC, APE и DSD нет** | [codec.cpp](https://codeberg.org/cool-tech-zone/tangara-fw/src/branch/main/src/codecs/codec.cpp) |
| Теги | libtags (MIT, без аллокаций, умеет ReplayGain и обложки) | [libtags README](https://codeberg.org/cool-tech-zone/tangara-fw/src/branch/main/lib/libtags/README.md) |
| База | LevelDB на SD (`/.tangara-db`), LRU-кэш 128 КБ | [database.cpp](https://codeberg.org/cool-tech-zone/tangara-fw/src/branch/main/src/tangara/database/database.cpp) |
| UI | LVGL 9.5 + Lua 5.4 через luavgl; Lua-скрипты лежат в разделе LittleFS на 2 МБ | lib/lvgl, lib/esp-idf-lua, [partitions.csv](https://codeberg.org/cool-tech-zone/tangara-fw/src/branch/main/partitions.csv) |
| Сортировка | Отдельный раздел на **3 МБ** с LC_COLLATE из glibc (ISO 14651) | [tools/collate](https://codeberg.org/cool-tech-zone/tangara-fw/src/branch/main/tools/collate/README.md) |
| Разметка флеша (16 МБ) | nvs 16K, otadata, ota_0 и ota_1 по 4 МБ, collate 3 МБ, lua 2 МБ, repl 128К | partitions.csv |
| FatFs | Форк с `FF_FS_EXFAT 1`; в ESP-IDF для exFAT нет пункта в menuconfig, только ручная правка ([ESP-IDF FatFs](https://docs.espressif.com/projects/esp-idf/en/latest/esp32/api-reference/storage/fatfs.html)) | [ffconf.h](https://codeberg.org/cool-tech-zone/tangara-fw/src/branch/main/lib/fatfs/src/ffconf.h) |
| Задачи | Декодер и конвертер с приоритетом 15, чтение файлов 14, UI 10, фоновые задачи (БД) 1; стеки в PSRAM, у фоновых 32 КБ «из-за LevelDB» | [tasks.cpp](https://codeberg.org/cool-tech-zone/tangara-fw/src/branch/main/src/tasks/tasks.cpp) |
| Тесты | Catch2, **только на устройстве** | [TESTING.md](https://codeberg.org/cool-tech-zone/tangara-fw/src/branch/main/TESTING.md) |
| Прошивка | Десктопное приложение [Tangara Companion](https://github.com/haileys/tangara-companion); с v2.0.0 обязательна версия ≥ 0.5.2 из-за смены разметки | [releases](https://codeberg.org/cool-tech-zone/tangara-fw/releases) |
| Последний релиз | v2.1.0 от 23.02.2026; ALAC появился в v1.4.0 (08.08.2025) | releases |
| Заявлено на Crowd Supply | «Current firmware supports 16-bit audio at 44.1 kHz or 48 kHz», BT «SBC codec only» | [Crowd Supply](https://www.crowdsupply.com/cool-tech-zone/tangara) |

### 4.2 Аудиоконвейер Tangara

`FatfsAudioReader` (readahead) → `AudioDecoder` → `SampleProcessor` (ресемплинг в 48 кГц, моно раздваивается в стерео) → `PcmBuffer` → `I2SAudioOutput` или `BluetoothAudioOutput`. Формат для BT жёстко 48000/2/16 с комментарием «ESP-IDF's current Bluetooth implementation ... requires a fixed input format» ([bt_audio_output.cpp](https://codeberg.org/cool-tech-zone/tangara-fw/src/branch/main/src/tangara/audio/bt_audio_output.cpp)). I2S-выход сам по себе принимает 8–96 кГц и 16–32 бита ([i2s_audio_output.cpp](https://codeberg.org/cool-tech-zone/tangara-fw/src/branch/main/src/tangara/audio/i2s_audio_output.cpp)), но процессор всегда отдаёт ему 48k/16. Gapless для MP3 сделан через заголовки Xing/LAME ([mad.cpp](https://codeberg.org/cool-tech-zone/tangara-fw/src/branch/main/src/codecs/mad.cpp)). В полях трека ReplayGain нет ([track.hpp](https://codeberg.org/cool-tech-zone/tangara-fw/src/branch/main/src/tangara/database/track.hpp)). EQ, кроссфида и CUE в коде тоже нет; есть баланс L/R.

### 4.3 Проблемы из трекера Tangara и уроки для нас

| Issue | Суть | Урок |
|---|---|---|
| [#132](https://codeberg.org/cool-tech-zone/tangara-fw/issues/132) | FLAC заикается, пока идёт индексация | Индексатор ставить на паузу или душить по уровню буфера, а не только по приоритету задачи |
| [#138](https://codeberg.org/cool-tech-zone/tangara-fw/issues/138) | «Shuffle all» строится больше минуты на 2500 треках и 10–15 минут на 3500 после старта; около 20–30 записей в секунду | Хранить готовый массив ID всех треков, перемешивать по индексам (PRNG) |
| [#413](https://codeberg.org/cool-tech-zone/tangara-fw/issues/413) | 32 000 файлов на 1 ТБ exFAT: скан не доходит до конца, БД портится, `Mem alloc fail` | БД должна полностью пересобираться с нуля, переживать сбой и иметь предсказуемую память |
| [#322](https://codeberg.org/cool-tech-zone/tangara-fw/issues/322) | Утечка памяти в индексаторе | Нагрузочные тесты индексатора на хосте с ASan |
| [#75](https://codeberg.org/cool-tech-zone/tangara-fw/issues/75) | Заикания BT. Автор объясняет их маленьким буфером SBC-кадров у Espressif и кодированием «по требованию»; стек уже форкнут ради SBC-XQ | Режим external codec: кодируем сами и держим свой буфер кадров |
| [#397](https://codeberg.org/cool-tech-zone/tangara-fw/issues/397) | Режим SBC dual channel (XQ) плохо работает на части наушников, есть PR на возврат к joint stereo | Сделать выбор режима SBC и запасной вариант под конкретное устройство |
| [#159](https://codeberg.org/cool-tech-zone/tangara-fw/issues/159) | Периодические пропуски на проводном выходе, причина не найдена | С первого дня нужна телеметрия: уровни буферов, счётчик underrun, время задач |
| [#145](https://codeberg.org/cool-tech-zone/tangara-fw/issues/145), [#396](https://codeberg.org/cool-tech-zone/tangara-fw/issues/396) | Просят эквалайзер, в том числе раздельный L/R, и метаданные AVRCP 1.3 | Эти функции нужны пользователям |

Ещё два пробела, важных для русскоязычной аудитории. libtags декодирует ID3 с кодировкой 0 **только как ISO-8859-1** ([id3v2.c](https://codeberg.org/cool-tech-zone/tangara-fw/src/branch/main/lib/libtags/id3v2.c)), поэтому теги в CP1251 из старых русских MP3-коллекций превратятся в «кракозябры». Поддержки CUE нет.

---

## 5. Производительность декодеров

Прямых публичных замеров «% CPU на классическом ESP32» для большинства кодеков я не нашёл. Ниже собраны три типа данных: (1) замеры Espressif на S3; (2) реальные пределы squeezelite-esp32 на ESP32-WROVER ([README](https://github.com/sle118/squeezelite-esp32)); (3) замеры Rockbox, сколько МГц нужно для реального времени на iPod video (PP5022, ARM7TDMI) с ассемблерными оптимизациями ([архив CodecPerformanceComparison](https://web.archive.org/web/2023/https://www.rockbox.org/wiki/CodecPerformanceComparison)). Колонка ESP32 — это **оценка** для одного ядра на 240 МГц.

| Формат | S3 (esp_audio_codec) | Rockbox ARM7, МГц для RT | squeezelite-esp32 | **Оценка ESP32, % ядра** |
|---|---|---|---|---|
| FLAC 16/44.1 | 8.0 % | 11.5 (-5) / 12.3 (-8) | до 96 кГц | 6–12 |
| FLAC 24/96 | — | — | работает (предел для FLAC) | 20–35 |
| FLAC 24/192 | — | — | не поддерживает (FLAC ≤ 96k) | 40–70, **риск, нужен замер** |
| ALAC 16/44.1 | — | 45.6 | до 96 кГц | 10–20 |
| WavPack 16/44.1 | — | 26–32 (fast x3 / normal x4) | — | 10–15 |
| APE Fast/Normal/High/Extra High | — | 46 / 72–83 / 116–134 / **337** | — | Fast и Normal реальны, High на грани, **Extra High и Insane нереальны** |
| MP3 128–320 | 8.17 % | 20–22 | до 48 кГц | 8–12 |
| AAC-LC | 6.75 % | 28–37 | до 48 кГц | 8–15 |
| HE-AAC (SBR) | «выше» | **130** | «very demanding», есть флаг отключить SBR | 30–50, либо без SBR |
| Opus 128–256 | 5.86 % | 36–44 | до 48 кГц | 7–15 |
| Vorbis (Tremor) | — | 24–38 | до 48 кГц | 10–20 |
| WAV/AIFF PCM | — | — | до 192 кГц (16-бит сборка), 96 кГц (32-бит) | ≈ 0 + ввод-вывод |
| DSD64 → DoP | — | — | — | ≈ 0 (переупаковка), но нужен I2S 176.4 кГц / 24 бит и ЦАП с DoP |
| DSD64 → PCM 88.2 | — | — | — | 10–25 (LUT-фильтр плюс децимация) |

Важные детали:
- У squeezelite в 32-битной сборке максимум 96 кГц. EQ работает только в 16-битном режиме и только до 48 кГц. soxr выше уровней LQ/MQ «перегружает CPU». Цветной дисплей на медленном SPI может сорвать FLAC 24/96 ([README](https://github.com/sle118/squeezelite-esp32)). **Отсюда следует: UI должен иметь низкий приоритет, отрисовку надо ограничивать по частоте кадров, а SPI дисплея держать на DMA.**
- Битрейт: PCM 24/192 стерео — это 9.216 Мбит/с (1.15 МБ/с). FLAC обычно сжимает hi-res примерно до 55–70 % (оценка), то есть около 0.7 МБ/с. SD и SDMMC это тянут. Буфер readahead на 2 МБ в PSRAM даёт около 3 с для 24/192 и около 18 с для 16/44 FLAC, что позволяет читать SD пачками и экономить питание.
- DoP: 8 старших бит — маркер 0x05/0xFA, 16 бит DSD на канал в 24-битном слове; DSD64 едет в PCM 176.4 кГц, DSD128 в 352.8 кГц ([DoP 1.1](https://dsd-guide.com/sites/default/files/white-papers/DoP_openStandard_1v1.pdf)).
- Проверка bit-perfect: в STREAMINFO у FLAC лежит MD5 несжатого аудио ([RFC 9639](https://www.rfc-editor.org/rfc/rfc9639.html)). Это готовый регрессионный тест декодера.

---

## 6. DSP: EQ, ресемплер, кроссфид, ReplayGain, лимитер, дизеринг

### 6.1 Biquad-EQ на ESP-DSP (Apache-2.0)

Из [esp_bm_results.csv](https://github.com/espressif/esp-dsp/blob/master/docs/esp_bm_results.csv) (ESP-DSP v1.8.x, [бенчмарки](https://docs.espressif.com/projects/esp-dsp/en/latest/esp-dsp-benchmarks.html)): `dsps_biquad_f32` на 1024 сэмпла занимает **17 442 такта** на ESP32 (O2, оптимизированная версия) против 26 651 у ANSI C. Это **17.0 тактов на сэмпл на секцию**. Для S3 — 17 552, для P4 — 15 391.

| 10 полос, стерео, float32 | Тактов/с | % одного ядра 240 МГц |
|---|---|---|
| 44.1 кГц | 15.0 M | **6.3** |
| 48 кГц | 16.3 M | 6.8 |
| 96 кГц | 32.7 M | **13.6** |
| 192 кГц | 65.4 M | 27.2 |

(Расчёт: fs × 2 канала × 10 секций × 17.03 такта. Сюда не входят конвертации int↔float, это ещё примерно 1–3 %, оценка.)

Инженерное замечание (оценка, проверить на измерениях): у float32 мантисса 24 бита. Низкочастотные shelf и peak фильтры (20–80 Гц) при fs 96–192 кГц дают полюса почти на единичной окружности, из-за этого растут шум округления и чувствительность к коэффициентам. Варианты: считать EQ в DF-I или TDF-II с аккуратным порядком операций, понижать частоту для ветки НЧ, либо писать Q31 с 64-битным аккумулятором.

### 6.2 Ресемплинг (нужен только для BT и для редких частот)

| Библиотека | Лицензия | Нагрузка на ESP32 | Комментарий |
|---|---|---|---|
| speexdsp | BSD-3 | Tangara использует уровень QUALITY_MIN (0) | Лёгкая, качество настраивается от 0 до 10 |
| libsamplerate | BSD-2 ([COPYING](https://github.com/libsndfile/libsamplerate)) | Sinc-режимы тяжёлые (оценка) | Для МК избыточна |
| soxr | LGPL-2.1 ([LICENCE](https://sourceforge.net/p/soxr/code/ci/master/tree/LICENCE)) | У squeezelite выше LQ/MQ «overload» | Нельзя, если прошивка под Apache/MIT со статической линковкой |
| esp_audio_effects rate_cvt | Espressif, бинарник | 1.4–2.0 % на моно-канал на S3 | Опционально |

**Архитектурное решение:** в Bluetooth пытаться передавать 44.1 кГц для 44.1-кратного контента и 48 кГц для 48-кратного, тогда CD-материал вообще не ресемплируется. Hi-res делить 2:1 (88.2→44.1, 96→48) через halfband FIR: примерно 16 умножений с накоплением на выходной сэмпл, около 2–3 % ядра (оценка). Переключается ли поток A2DP между 44.1 и 48 без переподключения — **открытый вопрос** (AVDTP reconfigure в Bluedroid).

### 6.3 Остальная обработка

- **Кроссфид bs2b** — libbs2b, MIT ([лицензия](https://bs2b.sourceforge.net/license.html)). Пресеты 700 Гц / 4.5 дБ (по умолчанию), 700 / 6 (Chu Moy), 650 / 9.5 ([bs2b](https://bs2b.sourceforge.net/)). Это пара IIR первого порядка, меньше 1 % ядра (оценка).
- **ReplayGain / R128:** libtags отдаёт `Ttrackgain`, `Talbumgain`, `Ttrackpeak`, `Talbumpeak`. Для Opus: Output Gain и теги `R128_TRACK_GAIN`/`R128_ALBUM_GAIN` в формате Q7.8 дБ, они применяются *вдобавок* к output gain ([RFC 7845](https://www.rfc-editor.org/rfc/rfc7845.html)).
- **Громкость:** в режиме bit-perfect регулировать аппаратной громкостью ЦАПа (Tangara управляет громкостью в WM8523). Когда включён DSP, использовать цифровую громкость в float, дать запас по уровню (−3…−6 дБ перед EQ с усилением) и поставить мягкий лимитер (look-ahead 1–2 мс) до квантования.
- **Дизеринг:** TPDF только при реальном понижении разрядности (32→24 или 24→16 для BT). В bit-perfect пути его нет.

---

## 7. Bluetooth-часть прошивки

- В API ESP-IDF A2DP есть типы кодеков SBC, MPEG-1,2 (M12), **MPEG-2,4 AAC (M24)**, ATRAC и `ESP_A2D_MCT_NON_A2DP`; регистрация SEP через `esp_a2d_source_register_stream_endpoint()`; отправка закодированных кадров через `esp_a2d_source_audio_data_send()`. Для AAC сырые данные должны быть не больше MTU − 20 ([esp_a2dp](https://docs.espressif.com/projects/esp-idf/en/latest/esp32/api-reference/bluetooth/esp_a2dp.html)). В документации v5.5 эти функции уже есть, а Kconfig `BT_A2DP_USE_EXTERNAL_CODEC` в документации появился позже.
- Справка Kconfig: «The internal codec in A2DP will be remove in the future, it is recommend to use external codec for new design». При этом в справке к `BT_A2DP_CODEC_AAC_ENABLED` даже в v6.1 написано «only the A2DP sink supports AAC» ([Kconfig.in v6.1](https://github.com/espressif/esp-idf/blob/v6.1/components/bt/host/bluedroid/Kconfig.in)). Пример [a2dp_source_aac](https://github.com/espressif/esp-idf/tree/v6.1/examples/bluetooth/bluedroid/classic_bt/a2dp_source_aac) (ESP32 и ESP32-S31, esp_audio_codec ^2.4.0, 160 кбит/с) этому противоречит. **Работу с AirPods и другими приёмниками надо проверять на железе.**
- Открытый SBC-энкодер Bluedroid лежит в дереве IDF под Apache-2.0 ([sbc_encoder.c](https://github.com/espressif/esp-idf/blob/master/components/bt/host/bluedroid/external/sbc/encoder/srce/sbc_encoder.c)). Значит, SBC с высоким bitpool в режиме external codec можно сделать без бинарников и без форка стека.
- Контроллер BT для ESP32 — бинарный сабмодуль [esp32-bt-lib](https://github.com/espressif/esp32-bt-lib). Это общая реальность любой прошивки на ESP32, включая GPL-проекты вроде Tangara.
- **LDAC:** энкодер libldac есть в AOSP (MODULE_LICENSE_APACHE2), но в NOTICE написано: «Taking the certification process is required to use LDAC in your products» ([libldac](https://android.googlesource.com/platform/external/libldac/)). В Bluedroid IDF нет готового vendor SEP для LDAC. В v1 не рекомендую.
- **LE Audio / LC3:** на S3 энкодер LC3 занимает 46.6 % CPU (данные esp_audio_codec). Открытая альтернатива — liblc3 от Google, Apache-2.0 ([repo](https://github.com/google/liblc3)). Это задел под ESP32-S31, в `esp_bt_audio` (GMF) уже есть роли BAP ([README](https://github.com/espressif/esp-gmf/tree/main/packages/esp_bt_audio)).
- **AVRCP:** обязательно реализовать Target (метаданные трека на наушники и в машину, это просят в Tangara #396), абсолютную громкость и приём кнопок.

---

## 8. Gapless, CUE, медиатека, теги, обложки

### 8.1 Gapless по форматам

| Формат | Механизм | Что делать |
|---|---|---|
| MP3 | Xing/LAME: encoder delay и padding | Как в mad.cpp у Tangara |
| AAC/ALAC в MP4 | iTunSMPB (атом `----` в `ilst`) или edit list `elst` | Разобрать при индексации |
| Opus | pre-skip на 48 кГц плюс обрезка конца по granule position ([RFC 7845](https://www.rfc-editor.org/rfc/rfc7845.html)) | opusfile делает это сам |
| Vorbis | granulepos | Tremor/vorbisfile |
| FLAC/WAV/WavPack/APE | Точность до сэмпла | Ничего |

Конвейер: декодер следующего трека открывается заранее, примерно за 5–10 с до конца текущего. Если формат не меняется (частота и разрядность), I2S не трогаем. Если меняется, делаем короткий mute, ждём, пока опустеет DMA, и переконфигурируем APLL (так же, как делает Tangara).

### 8.2 CUE

Нужны внешние `.cue` рядом с образом (FLAC, APE, WV, WAV), обычно в CP1251 или UTF-8 с BOM, и встроенный CUESHEET: блок FLAC ([RFC 9639](https://www.rfc-editor.org/rfc/rfc9639.html)) или тег `CUESHEET` в Vorbis comment. libcue под GPL-2.0, поэтому проще написать свой парсер на 300–500 строк (оценка). Виртуальные треки хранятся в БД как (файл, старт, конец в сэмплах), воспроизводятся gapless через seek. Для FLAC seek идёт по SEEKTABLE.

### 8.3 Теги и кодировки

- **libtags** (MIT, C, без аллокаций): ID3v2.4, Vorbis, FLAC, M4A, Opus, WAV, WavPack, APE, есть ReplayGain и смещения картинок `Timage`, только чтение.
- **TagLib** под LGPL-2.1 или MPL, написан на C++ с аллокациями ([repo](https://github.com/TagLib/taglib)). Для МК тяжёлый (так прямо сравнивает README libtags), со статической линковкой LGPL есть трудности.
- **Доработка под RU и СНГ:** эвристика CP1251 и KOI8-R для ID3 с кодировкой 0 и для ID3v1: если почти все байты попадают в 0xC0–0xFF и не складываются в валидный UTF-8, считаем текст CP1251. Та же эвристика нужна для CUE. Кириллица должна быть в шрифтах LVGL, для сортировки нужна компактная таблица сопоставления RU/EN (ё = е). Раздел на 3 МБ с полным ISO 14651, как у Tangara, для этого избыточен (оценка).

### 8.4 База

| Вариант | Плюсы | Минусы |
|---|---|---|
| LevelDB (как у Tangara) | Проверено на устройстве | Стек 32 КБ, порча и нехватка памяти на больших библиотеках (#413), утечки (#322) |
| SQLite (public domain; обёртка [esp32-idf-sqlite3](https://github.com/siara-cc/esp32-idf-sqlite3), Apache-2.0) | SQL-запросы, сортировки | Код около 0.5 МБ, VFS на FatFs, нужна настройка кэша страниц в PSRAM (оценка) |
| **Свой компактный индекс** | Предсказуемая память, быстрый старт, простой перестрой | Писать самим |

**Рекомендация для v1: свой индекс на SD.** Файл `tracks.bin` с записями фиксированной длины, `strings.bin` (пул UTF-8 строк), отсортированные индексы `by_artist`, `by_album`, `by_path` в виде массивов uint32, плюс журнал изменений. Сборка идёт по mtime и размеру файлов. Индексатор работает в задаче с приоритетом 1 и **ставится на паузу, если заполнение аудиобуфера падает ниже порога**. «Перемешать всё» — это перестановка массива ID за миллисекунды.

### 8.5 Обложки

libtags отдаёт смещение и размер картинки. При индексации JPEG или PNG декодируется один раз (например, TJpgDec внутри LVGL), уменьшается до размера экрана (например, 240×240 RGB565 ≈ 112 КБ) и кэшируется на SD в `.dap/covers/<hash>.bin`. Воспроизведение тогда не декодирует JPEG.

---

## 9. Архитектура прошивки

### 9.1 Слои

1. **board/** — описание платы: пины, какой ЦАП и усилитель, зарядник, датчик заряда, дисплей, кнопки или энкодер. Выбирается через Kconfig `DAP_BOARD_*` и `boards/<name>/board.h`.
2. **drivers/** — интерфейс `IDac { caps(); set_format(rate,bits,fmt); set_volume_db(); mute(); power(); }` и реализации для PCM5102A, ES9038Q2M, WM8524, CS43131 и других (выбор ЦАПа за hardware-исследованием).
3. **audio_core/** — **без зависимостей от UI и IDF**, собирается на хосте. Туда входят: Source (fs + readahead), Demux (FLAC, Ogg, MP4, WAV/AIFF, DSF/DFF, APE, WV, CUE-треки), Decoders (плагины), DSP-цепочка (RG → EQ → crossfeed → громкость/лимитер → дизер), FormatNegotiator (формат у каждого выхода свой), GaplessScheduler, PlayerFSM. Внутренний формат — `int32` (Q31, выровненный влево), DSP-ветка во float32.
4. **sinks/** — `I2sSink` (APLL, частота трека, bit-perfect) и `A2dpSink` (своя очередь SBC/AAC-кадров на 200–500 мс).
5. **services/** — библиотека и индексатор, очередь и плейлисты (m3u8), настройки (JSON на SD + минимум в NVS), питание (esp_pm DFS, таймеры экрана), обновления, передача файлов (USB MSC, если железо позволяет, или Wi-Fi/WebDAV).
6. **ui/** — экраны на LVGL 9.x ([v9.6.0 от 16.09.2026](https://github.com/lvgl/lvgl/releases/tag/v9.6.0)), подписаны только на шину событий. Lua для тем и скинов можно добавить позже, как у Tangara (luavgl под MIT).
7. **event bus** — типизированные команды (UI → ядро) и уведомления (ядро → UI) поверх очередей FreeRTOS. UI никогда не вызывает аудиокод напрямую. Состояния описываются конечными автоматами (tinyfsm, MIT, как у Tangara).

### 9.2 Задачи и ядра (предложение)

| Задача | Ядро | Приоритет | Память |
|---|---|---|---|
| BT controller и Bluedroid | 0 (как рекомендует IDF для низкой задержки) | высокий | internal |
| Декодер | 1 | 20 | стек 20–24 КБ; буферы в PSRAM |
| DSP и выход | 1 | 21 | хвост PCM и DMA во **внутренней RAM** |
| Чтение файлов | 0 | 15 | readahead 1–2 МБ в PSRAM |
| UI (LVGL) | 0 | 5 | ограничение FPS, SPI дисплея на DMA |
| Индексатор и обложки | 0 | 1 | пауза по уровню буфера |

Телеметрия с первого дня: счётчики underrun, минимальный уровень буфера, загрузка по задачам (`vTaskGetRunTimeStats`), всё выводится в консоль и в скрытое меню. Это ответ на вопросы вроде Tangara #159.

---

## 10. Тестирование, CI, прошивка через браузер, OTA, secure boot

- **Хост.** `audio_core`, `library` и `dsp` собираются обычным CMake: Catch2 или GoogleTest, ASan и UBSan, фаззинг парсеров (теги, CUE, MP4) через libFuzzer. Golden-тест: декодер через наш конвейер → сравнение MD5 из STREAMINFO FLAC. Linux-target в ESP-IDF пока экспериментальный, у FreeRTOS там кооперативная многозадачность: «A task that busy-loops ... will never be preempted». Поддерживаются FreeRTOS, esp_event, NVS (симуляция), log, lwIP ([host-apps](https://docs.espressif.com/projects/esp-idf/en/latest/esp32/api-guides/host-apps.html)). Годится для сервисов, но не для проверки real-time.
- **UI-симулятор** LVGL на SDL на ПК с тем же кодом экранов. Ускоряет разработку, а заодно даёт материал для роликов.
- **CI (GitHub Actions):** `espressif/esp-idf-ci-action@v1` с `esp_idf_version` и `target` ([repo](https://github.com/espressif/esp-idf-ci-action)); матрица по платам; `idf.py size` с порогом; REUSE lint; clang-format. При релизе: merged bin через esptool, `manifest.json` для ESP Web Tools и публикация на GitHub Pages. Опционально Wokwi CI для проверки загрузки (бесплатно 50 минут в месяц, [Wokwi](https://docs.wokwi.com/wokwi-ci/getting-started)).
- **Прошивка через браузер:** [ESP Web Tools](https://esphome.github.io/esp-web-tools/) (Apache-2.0) на Web Serial, iOS не поддерживается. Для ESP32 на IDF v4+ нужен merged binary, флаг `new_install_prompt_erase` даёт выбор, стирать ли флеш. Это проще, чем отдельное приложение, как у Tangara.
- **OTA:** два слота ota_0 и ota_1 плюс откат. Состояние `ESP_OTA_IMG_PENDING_VERIFY`; после самотеста (SD, ЦАП по I2C, запуск UI) вызывается `esp_ota_mark_app_valid_cancel_rollback()` ([OTA](https://docs.espressif.com/projects/esp-idf/en/latest/esp32/api-reference/system/ota.html)). `esp_ota_write()` принимает любой источник, поэтому **обновление с SD** (`/update/firmware.bin`) работает офлайн.
- **Подпись без блокировки:** `CONFIG_SECURE_SIGNED_APPS_NO_SECURE_BOOT` проверяет подпись *новых* OTA-образов ключом текущего приложения, но не защищает от записи во флеш. Для нас это плюс: по USB/UART пользователь всегда прошьёт свою сборку. **Нельзя** включать Secure Boot v2: eFuse необратим, после него можно загрузить только подписанный образ ([Secure Boot v2](https://docs.espressif.com/projects/esp-idf/en/latest/esp32/security/secure-boot-v2.html)). Также нельзя включать flash encryption в режиме release и anti-rollback по `secure_version`: это необратимый 32-битный eFuse, «only 32 times».
- **Разметка флеша 16 МБ (предложение):** nvs 24K, otadata 8K, phy 4K, ota_0 и ota_1 по 4 МБ, assets (шрифты и темы, LittleFS) 2–4 МБ, coredump 64K, остальное в резерв. Урок Tangara v2.0.0: разметку надо проектировать с запасом, чтобы не ломать обновления.

---

## 11. Совместимость лицензий стека (взгляд со стороны прошивки)

| Компонент | Лицензия | GPL-3 прошивка | Apache/MIT прошивка |
|---|---|---|---|
| ESP-IDF | Apache-2.0 (+ бинарные BT, PHY, Wi-Fi) | да (как у Tangara) | да |
| esp_audio_codec, esp_audio_effects, GMF, ADF | Espressif Modified/ESPRESSIF MIT, закрытые `.a` | **нет без исключения GPLv3 §7** | да, только для чипов Espressif |
| dr_flac, dr_mp3 | Public domain / MIT-0 | да | да |
| minimp3 | CC0 | да | да |
| libmad | GPL-2.0+ | да | **нет** |
| Helix MP3/AAC | RPSL (+ патентные вопросы AAC) ([libhelix](https://github.com/pschatzmann/arduino-libhelix)) | спорно | спорно |
| FAAD2 | GPL-2.0+, «Any non-GPL usage ... strictly forbidden» ([COPYING](https://github.com/knik0/faad2)) | да | **нет** |
| libopus, opusfile, libogg, Tremor, WavPack | BSD-3 | да | да |
| ALAC (Apple) | Apache-2.0 ([repo](https://github.com/macosforge/alac)) | да | да |
| Monkey's Audio | BSD-3 ([license](https://www.monkeysaudio.com/license.html)) | да | да |
| speexdsp / libsamplerate / soxr | BSD-3 / BSD-2 / LGPL-2.1 | да / да / да | да / да / сложно при статике |
| libtags, LVGL, tinyfsm, luavgl | MIT | да | да |
| libbs2b | MIT | да | да |
| liblc3 | Apache-2.0 | да | да |

Выбор лицензии прошивки надо сделать **до** выбора декодеров. Вариант A — Apache-2.0 или MIT: чистая совместимость с esp_audio_codec, но libmad и FAAD2 исключаются. Вариант B — GPL-3.0 с явным дополнительным разрешением на линковку с бинарными компонентами Espressif. Окончательное решение за исследованием лицензий; это не юридическая консультация.

---

## 12. Рекомендуемый стек

| Слой | Выбор | Резерв или опция |
|---|---|---|
| SDK | ESP-IDF v6.1.x, C++20/23, `-O2` | v6.0.x |
| RTOS | FreeRTOS SMP из IDF, задачи привязаны к ядрам | — |
| FLAC | dr_flac (или libFLAC, BSD-3) | esp_audio_codec FLAC |
| MP3 | minimp3 (float-выход) или dr_mp3 | libmad (только при GPL) |
| AAC | esp_audio_codec (плагин, лицензия и патенты под вопросом) | Helix / FAAD2 |
| ALAC | Apple ALAC (Apache-2.0) или alac.c (MIT) | — |
| Opus / Vorbis | opusfile + libopus / Tremor | — |
| WavPack / APE | libwavpack / Monkey's SDK (профили Fast, Normal, High) | — |
| DSD | свой DSF/DFF + DoP + LUT-децимация | — |
| DSP | ESP-DSP biquad f32, своя цепочка RG/EQ/bs2b/лимитер/TPDF | esp_audio_effects |
| Ресемплер | speexdsp q3–5 + halfband 2:1 | — |
| BT | Bluedroid external codec: SBC (encoder Bluedroid, Apache-2.0) + AAC (опция); AVRCP TG/CT | esp_bt_audio (GMF) |
| ФС | FatFs с включённым exFAT (форк ffconf) + SDMMC 4-bit, LittleFS для ассетов | — |
| Теги | libtags + своя эвристика CP1251 | — |
| БД | свой бинарный индекс на SD | SQLite |
| UI | LVGL 9.6, C++; шрифты с кириллицей | Lua (luavgl) позже |
| Тесты | CMake + Catch2 на хосте, фаззинг, симулятор LVGL SDL | Linux-target IDF |
| CI и релизы | GitHub Actions + esp-idf-ci-action@v1 + ESP Web Tools + REUSE | Wokwi CI |

## 13. Структура репозитория

```
dap/
├─ firmware/
│  ├─ CMakeLists.txt, sdkconfig.defaults, sdkconfig.defaults.<board>
│  ├─ partitions/16mb.csv
│  ├─ main/                 # сборка и связывание сервисов
│  └─ components/
│     ├─ board/             # Kconfig плат, boards/<name>/board.h
│     ├─ drivers/           # dac_*, amp_*, charger, fuel_gauge, display, input
│     ├─ audio_core/        # собирается на хосте: source, demux, decoders, dsp, fsm
│     ├─ sinks/             # i2s_sink, a2dp_sink (sbc/aac ext codec)
│     ├─ library/           # indexer, db, tags(+cp1251), cue, covers, playlists
│     ├─ services/          # settings, power, update(OTA/SD), transfer, event_bus
│     └─ ui/                # экраны LVGL, темы, шрифты (кириллица)
├─ third_party/             # сабмодули: dr_libs, minimp3, opus, opusfile, ogg, tremor,
│                           # wavpack, alac, libtags, speexdsp, libbs2b, lvgl, esp-dsp
├─ host/
│  ├─ tests/                # unit + golden (FLAC MD5), fixtures/
│  ├─ fuzz/                 # парсеры тегов, CUE, MP4
│  └─ sim/                  # симулятор UI на SDL + CLI «dap-play file → wav»
├─ tools/                   # генерация шрифтов, тест-сигналы, скрипты замеров CPU/THD
├─ web-flasher/             # manifest.json, index.html для ESP Web Tools
├─ docs/                    # архитектура, сборка, прошивка, руководство RU/EN
├─ hardware/                # KiCad (или отдельный репозиторий)
├─ LICENSES/, REUSE.toml
└─ .github/workflows/       # host-tests.yml, build.yml (матрица плат), release.yml, reuse.yml
```

## 14. Дорожная карта прошивки (сроки — оценка для одного разработчика с опытом)

| Этап | Содержание | Критерий готовности | Оценка |
|---|---|---|---|
| 0. Прототип на devkit | ESP32-WROVER-E + плата ЦАПа + SD (SDMMC); I2S на APLL; WAV и FLAC от 16/44 до 24/192; телеметрия | Замерены % CPU для FLAC 24/96 и 24/192; нет underrun за 1 ч | 2–4 нед. |
| 1. Ядро воспроизведения | Конвейер int32, bit-perfect, gapless, FLAC/MP3/WAV/ALAC/Opus/Vorbis/WavPack, аппаратная громкость, файловый браузер, настройки | Совпадает MD5 из FLAC; gapless-тест проходит | 4–6 нед. |
| 2. Медиатека | Индексатор с паузой, теги с CP1251, обложки, артисты и альбомы, очередь, shuffle, возобновление позиции | 30 000 файлов индексируются без сбоев; «перемешать всё» за < 1 с | 4–6 нед. |
| 3. Bluetooth | A2DP source через external codec, SBC-HQ/XQ с запасным режимом, AVRCP (метаданные, кнопки, абсолютная громкость), экран сопряжения | 1 ч без заиканий на 5+ моделях наушников | 4–6 нед. |
| 4. DSP | 10 полос и параметрический EQ, импорт AutoEQ, ReplayGain/R128, bs2b, лимитер, TPDF | Нагрузка ≤ 15 % ядра при 96 кГц | 3–4 нед. |
| 5. Для коллекций RU/СНГ | CUE (внешние и встроенные), APE (Fast–High), DSD (DoP или →PCM), таймер сна, аудиокниги | Образы FLAC+CUE и APE+CUE играют как отдельные треки | 4–6 нед. |
| 6. Релизная инфраструктура | Web-flasher, OTA с SD и откат, CI-матрица, документация, симулятор UI | Прошивка «в один клик» из браузера | 2–3 нед. |
| 7. Потом | AAC-BT (после решения по лицензии), Wi-Fi/WebDAV-заливка, темы на Lua, LC3 и LE Audio на ESP32-S31 | — | — |

## 15. Конкретные преимущества прошивки перед Tangara (для продвижения, после реализации и замеров)

1. **Bit-perfect на проводном выходе с родной частотой и 24 битами.** У Tangara всё приводится к 48 кГц / 16 бит через speex QUALITY_MIN (факт по коду).
2. **Эквалайзер, ReplayGain и кроссфид.** У Tangara их нет (по коду main на 17.08.2026).
3. **Коллекции RU и СНГ:** CUE, APE, теги в CP1251, кириллическая сортировка. У Tangara нет CUE, нет APE, ID3 читается только как Latin-1.
4. **Bluetooth:** своя очередь кадров, выбор режима SBC, опционально AAC, метаданные AVRCP. У Tangara только SBC, форк стека и открытые issues #75 и #397.
5. **Прошивка из браузера и обновление с SD с откатом**, без отдельного приложения.
6. **Тесты на хосте, симулятор UI, CI.** У Tangara тесты только на устройстве, поэтому в наш проект новым контрибьюторам войти проще.


## RECOMMENDATIONS
- Писать свой аудиоконвейер на чистом ESP-IDF v6.1.x (C++20/23) по схеме Tangara «чтение → декодер → DSP → выход», но с внутренним форматом int32 и отдельным согласованием формата для каждого выхода: I2S bit-perfect на родной частоте через APLL, BT отдельно.
- Использовать bit-perfect как главное измеримое отличие от Tangara (у неё всё идёт через 48 кГц/16 бит) и подтвердить его тестом по MD5 из STREAMINFO FLAC плюс замерами на аудиоанализаторе.
- До выбора декодеров решить, под какой лицензией будет прошивка: Apache-2.0/MIT (без libmad и FAAD2, можно опционально подключать esp_audio_codec) или GPL-3.0 с явным исключением §7 для бинарников Espressif. esp_audio_codec и esp_audio_effects держать за флагом Kconfig, по умолчанию выключенными.
- Декодеры брать с разрешительными лицензиями: dr_flac, minimp3/dr_mp3, opusfile+libopus, Tremor, WavPack, Apple ALAC, Monkey's Audio (профили Fast, Normal, High). Для AAC — отдельный плагин после решения по лицензиям и патентам.
- На этапе 0 собрать прототип на ESP32-WROVER-E и замерить % CPU для FLAC 24/96 и 24/192, EQ при 96 кГц и BT SBC одновременно. Если 24/192 не укладывается, заявлять 24/96 как гарантированный режим, а 24/192 для FLAC и WAV как best-effort.
- EQ делать на ESP-DSP dsps_biquad_f32 (17 тактов на сэмпл на секцию, около 13.6 % ядра на 10 полос при 96 кГц), а не на esp_audio_effects (около 48 % по формуле Espressif). Для низких частот при высоком fs проверить точность float32.
- Bluetooth строить на Bluedroid external codec (BT_A2DP_USE_EXTERNAL_CODEC) со своим буфером кадров на 200–500 мс и открытым SBC-энкодером Bluedroid (Apache-2.0). Режим SBC (joint/dual, bitpool) давать выбирать и откатываться под конкретное устройство; добавить AVRCP TG с метаданными и абсолютной громкостью.
- Не ресемплировать CD-материал для BT: пытаться передавать 44.1 кГц для 44.1-кратных треков, hi-res делить 2:1 через halfband FIR, speexdsp q3–5 оставить только для экзотических частот.
- Хвост PCM и DMA держать во внутренней RAM; во время воспроизведения не писать во внутренний флеш (NVS, LittleFS, OTA), хранить базу, настройки и очередь на SD.
- Вместо LevelDB сделать собственный компактный индекс на SD с полной пересборкой, паузой индексатора по уровню аудиобуфера и заранее сохранённым массивом ID для «перемешать всё».
- Для русскоязычной аудитории: эвристика CP1251/KOI8-R для ID3, ID3v1 и CUE; внешние и встроенные CUE; кириллица в шрифтах LVGL; компактная таблица сортировки RU/EN.
- Никогда не включать Secure Boot, flash encryption release и anti-rollback eFuse в официальных сборках. Официальные OTA подписывать через CONFIG_SECURE_SIGNED_APPS_NO_SECURE_BOOT, ROM-загрузку по USB/UART оставить открытой для своих сборок.
- OTA: два слота с откатом и самотестом перед esp_ota_mark_app_valid_cancel_rollback; обновление с файла на SD; разметку флеша на 16 МБ спроектировать с запасом с первого релиза.
- Инфраструктура с первого дня: тесты на хосте (CMake + Catch2, ASan/UBSan, фаззинг парсеров), симулятор UI на SDL, GitHub Actions (esp-idf-ci-action@v1, матрица плат, REUSE lint), релизы с merged bin и manifest для ESP Web Tools на GitHub Pages.
- С первого прототипа встроить телеметрию: счётчики underrun, минимальный уровень буфера, загрузку задач, всё в консоль и скрытое меню. Это для диагностики проблем вроде Tangara #159.
- UI (LVGL 9.6) держать с низким приоритетом на ядре 0, ограничить FPS, SPI дисплея гнать по DMA: squeezelite прямо указывает, что дисплей может сорвать FLAC 24/96.

## OPEN QUESTIONS
- Реальная загрузка CPU классического ESP32 на 240 МГц для FLAC 24/192 (уровни -0 и -8), ALAC 24/96 и APE High: публичных замеров не нашёл, нужен бенчмарк на прототипе.
- Работает ли A2DP source с AAC из примера ESP-IDF v6.1 с реальными приёмниками (AirPods, Sony, Samsung), если справка Kconfig утверждает, что AAC поддерживает только sink?
- Можно ли в Bluedroid переключать частоту A2DP-потока между 44.1 и 48 кГц между треками без разрыва соединения (AVDTP reconfigure)?
- Держит ли ESP32 I2S с APLL стабильные 176.4 и 192 кГц в 32-битных слотах (для DoP DSD64 и hi-res PCM) при выбранном ЦАПе, и поддерживает ли этот ЦАП DoP или нативный DSD? Нужно совместить с hardware-исследованием.
- Итоговая лицензия прошивки (Apache/MIT или GPL-3 с исключением) и допустимость закрытых esp_audio_codec и esp_audio_effects: решение за исследованием лицензий.
- Патентное и лицензионное положение AAC (декодирование и кодирование для BT), exFAT и LDAC (сертификация Sony) для open-source DIY-устройства.
- Насколько совместим SBC-XQ (dual channel, высокий bitpool) с массовыми наушниками — в Tangara #397 есть проблемы; нужна матрица совместимости.
- Сколько потребляет плата при разных нагрузках CPU (DFS 80/160/240 МГц) и как это переводится в часы работы; первоисточников по ESP32 в аудиосценарии не нашёл.
- Сроки полной поддержки ESP32-S31 в ESP-IDF (в v6.1 только preview) и его реальная доступность в модулях.
- Оптимальная реализация DSD→PCM на Xtensa LX6 (LUT-фильтр плюс децимация) и её лицензия (dsd2pcm): не проверено.
- Хватит ли float32 для низкочастотных biquad при fs 96–192 кГц без слышимого шума, или нужен Q31 с 64-битным аккумулятором: нужны измерения.