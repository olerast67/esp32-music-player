# Что можно слушать: форматы, lossless, источники

# Что можно слушать на open-source DAP на ESP32: форматы, lossless, источники

Дата проверки: 2026-09-30. Веб-поиск в сессии был исчерпан, поэтому всё собрано из первоисточников: официальная документация, репозитории GitHub (через `gh api`), страницы сервисов, плюс собственные запросы к API (Radio Browser, SomaFM, archive.org, заголовки потока Radio Paradise). Оценки помечены словом «оценка».

## 0. Главные выводы

1. **По проводу lossless и bit-perfect реальны.** FLAC, ALAC, WAV, AIFF и WavPack до 24 бит декодируются на ESP32 без проблем. Официальный `esp_audio_codec` на ESP32-S3 декодирует FLAC 44.1/16 стерео при загрузке CPU около 8% и 89 КБ кучи ([README](https://github.com/espressif/esp-adf-libs/tree/master/esp_audio_codec)). Мешают не кодеки, а тракт: пересэмплирование, цифровая громкость и тактирование I2S.
2. **По Bluetooth lossless не будет.** На ESP32 доступны SBC и, с ESP-IDF v6.1, AAC. aptX и LDAC возможны только на патченом стеке и только с потерями. aptX Lossless есть лишь у Qualcomm.
3. **Главное отличие от Tangara в звуке.** Прошивка Tangara (зеркало v2.1.0) приводит всё к фиксированному формату 48 кГц / 16 бит (`kTargetFormat`), внутренний сэмпл `int16_t`, ресэмплер Speex на качестве `SPEEX_RESAMPLER_QUALITY_MIN` ([processor.cpp](https://github.com/Hwenray/tangara-fw/blob/main/src/tangara/audio/processor.cpp), [resample.cpp](https://github.com/Hwenray/tangara-fw/blob/main/src/tangara/audio/resample.cpp), [sample.hpp](https://github.com/Hwenray/tangara-fw/blob/main/src/codecs/include/sample.hpp)). Значит, у Tangara каждый CD-трек 44.1 кГц пересэмплируется, а 24-битные файлы урезаются до 16 бит. Родная частота и 24 бита на выходе дают проверяемое преимущество.
4. **Сетевые функции почти бесплатны и у Tangara их нет.** Интернет-радио, подкасты, синхронизация с Navidrome или Audiobookshelf, скробблинг, тексты песен: в дереве исходников Tangara нет кода Wi-Fi, стриминга и скробблинга. Кодеки там такие: MP3 (libmad), WAV, Vorbis, FLAC, Opus, WavPack (с v1.3.0), ALAC (с v1.4.0). AAC, APE и DSD нет ([codecs](https://github.com/Hwenray/tangara-fw/tree/main/src/codecs), [релизы](https://codeberg.org/cool-tech-zone/tangara-fw/releases)).
5. **Коммерческие стриминги официально для DIY закрыты.** Spotify принимает в программу eSDK только организации, а новые заявки только от устройств с голосовым ассистентом ([Spotify Commercial Hardware](https://developer.spotify.com/documentation/commercial-hardware)). Tidal Connect в DIY работает только на бинарниках из устройств iFi для ARM Linux. Qobuz Connect реализован только реверсом на Rust для Linux. Яндекс Музыка доступна через неофициальный API. Самый чистый путь: плеер реализует открытый протокол (Subsonic, Sendspin, Snapcast, DLNA), а аккаунты сервисов обслуживает сервер пользователя (Navidrome, Music Assistant, LMS).
6. **Лицензии библиотек важнее, чем кажется.** cspot, arduino-audio-tools, squeezelite и snapclient распространяются под GPL-3.0. `esp_audio_codec` и ESP-ADF идут под «Espressif Modified MIT»: использование только с чипами Espressif, декодеры в виде бинарных `.a`. airplay-esp32 выпущен под Non-Commercial лицензией. В лучшем ESP32 LDAC-приёмнике (WillyBilly06) лицензии нет вообще.

---

## 1. Форматы

### 1.1 Сводная таблица: что реально поддержать на ESP32

| Формат | Без потерь | Библиотека и лицензия | Реалистичность на ESP32 | Версия прошивки |
|---|---|---|---|---|
| FLAC (.flac, Ogg FLAC) | да | libFLAC: [BSD-подобная Xiph](https://github.com/xiph/flac); dr_flac: public domain или MIT-0 ([dr_libs](https://github.com/mackron/dr_libs)); esp_audio_codec: 8–192 кГц, 16/24/32 бит (Espressif MIT) | да; 44.1/16 ≈ 8% CPU на S3. Оценка для 24/192: 35–45% одного ядра, нужен PSRAM под блоки | v1 |
| ALAC (.m4a) | да | [Apple ALAC, Apache-2.0](https://github.com/macosforge/alac); esp_audio_codec (до 384 кГц) | да | v1 |
| WAV / AIFF | да | свой парсер | да; поток 24/192 без сжатия ≈ 9.2 Мбит/с, для SD это немного | v1 |
| WavPack (.wv) | да (есть и гибридный lossy) | [WavPack, BSD-3](https://github.com/dbry/WavPack) | да, Tangara играет с v1.3.0 | v1 |
| APE (Monkey's Audio) | да | Monkey's Audio теперь [3-Clause BSD](https://www.monkeysaudio.com/license.html); Rockbox demac (GPL) | по [мануалу Rockbox](https://github.com/Rockbox/rockbox/blob/master/manual/appendix/file_formats.tex) уровни -c1000…-c3000 идут в реальном времени на ColdFire/ARM9, на iPod PP502x только -c1000. Оценка для ESP32 на 240 МГц: -c1000…-c3000 да, -c4000 под вопросом, -c5000 скорее нет | v2 |
| TTA | да | Rockbox libtta ([дерево кодеков](https://github.com/Rockbox/rockbox/tree/master/lib/rbcodec/codecs)) | лёгкий кодек; лицензию библиотеки нужно проверить | v2 |
| DSD (DSF/DFF) | однобитный PCM-поток | [CodecDSF в arduino-audio-tools, GPL-3.0](https://github.com/pschatzmann/arduino-audio-tools/blob/main/src/AudioTools/AudioCodecs/CodecDSF.h): DSD→PCM подсчётом бит и Butterworth-фильтром (упрощённо) или «сырой» DSD | DoP для DSD64 = I2S 24 бит / 176.4 кГц, для DSD128 = 352.8 кГц; нужен ЦАП, который понимает DoP | v2 / эксперимент |
| MQA | с потерями | проприетарный, MQA Labs (Lenbrook) | не поддерживать; файл играет как обычный FLAC | не планировать |
| MP3 | нет | [minimp3, CC0](https://github.com/lieff/minimp3); libmad (GPL); esp_audio_codec | да; 44.1 ≈ 8% CPU на S3 | v1 |
| AAC-LC / HE-AAC (.m4a, .m4b) | нет | esp_audio_codec (LC, HE, HEv2, до 96 кГц, 16 бит), fdk-aac, libhelix; патенты: [Via LA](https://www.via-la.com/licensing-programs/aac/) | да; 48 кГц ≈ 6.75% CPU на S3; HE-AAC тяжелее | v1 |
| Opus (.opus) | нет | [libopus, BSD-3 и безвозмездная патентная лицензия](https://opus-codec.org/license/) | да; 48 кГц стерео ≈ 5.9% CPU на S3 | v1 |
| Ogg Vorbis | нет | Tremor (BSD); esp_audio_codec | да | v1 |
| M4B (аудиокниги с главами) | нет (AAC внутри) | MP4-демуксер плюс главы Nero `moov.udta.chpl` ([mutagen](https://mutagen.readthedocs.io/en/latest/api/mp4.html)) и/или трек глав QuickTime | да. Simple decoder у esp_audio_codec понимает M4A только если `mdat` идёт после `moov`, поэтому для M4B нужен свой демуксер с seek | v1 |

Замечания:
- Цифры CPU и памяти взяты из таблицы производительности esp_audio_codec (ESP32-S3R8) ([README](https://github.com/espressif/esp-adf-libs/tree/master/esp_audio_codec)). Для классического ESP32 ориентир такой: squeezelite-esp32 в 32-битной сборке играет FLAC и ALAC до 96 кГц и PCM до 96 кГц, в 16-битной сборке PCM до 192 кГц, всё это на WROVER с 4 МБ PSRAM ([README](https://github.com/sle118/squeezelite-esp32)).
- Лицензия esp_audio_codec разрешает использование **только с продуктами Espressif**, декодеры поставляются бинарными `.a` для каждого чипа ([LICENSE](https://github.com/espressif/esp-adf-libs/blob/master/esp_audio_codec/LICENSE)). Для «полностью открытой» прошивки лучше взять открытые декодеры (dr_flac/libFLAC, ALAC, libopus, Tremor, minimp3, WavPack), а esp_audio_codec оставить опцией сборки (прежде всего ради AAC).
- Аудиофайлы с DRM (Audible AAX, Apple Music) не играть. Снятие защиты подпадает под запрет обхода технических средств защиты ([ст. 1299 п. 2 ГК РФ](https://www.consultant.ru/document/cons_doc_LAW_64629/b308f637fbec133fdf6e9aa889f9f06620285695/)).

### 1.2 Пределы hi-res и их практический смысл

- Формат FLAC допускает до 32 бит и частоту до 1 048 575 Гц ([RFC 9639, декабрь 2024](https://www.rfc-editor.org/rfc/rfc9639.html)). ALAC в esp_audio_codec работает до 384 кГц, FLAC до 192 кГц.
- Определение hi-res у JAS/CEA: минимум 24 бит / 96 кГц ([Wikipedia: High-resolution audio](https://en.wikipedia.org/wiki/High-resolution_audio)).
- Слышимость. Мета-анализ Reiss (2016, 20 тестов) нашёл малую, но статистически значимую способность отличать hi-res от 16/44.1–48, заметно выше у тренированных слушателей ([Wikipedia](https://en.wikipedia.org/wiki/High-resolution_audio)). Xiph (Monty Montgomery) напоминает, что 16 бит с дизерингом дают около 120 дБ на практике, а ультразвук на 192 кГц может давать интермодуляционные искажения в слышимой полосе ([xiph.org](https://people.xiph.org/~xiphmont/demo/neil-young.html)).
- Честная позиция для README: плеер воспроизводит 24/96 и 24/192 без потерь и без пересэмплирования, но 192 кГц нужна для совместимости с файлами, а не ради слышимой разницы. Практичная цель прошивки: гарантировать 24/96 на любом поддерживаемом чипе, 24/192 давать там, где хватает CPU и где его принимает ЦАП (оценка: S3, S31, P4 и, вероятно, классический ESP32 с PSRAM, это нужно проверить стендом).
- 32-битный PCM/FLAC и 384 кГц можно принимать и корректно понижать; реальной пользы нет.

### 1.3 MQA: статус

- MQA Ltd ушла во внешнее управление 3 апреля 2023, активы купила Lenbrook 19 сентября 2023. Tidal отказался от MQA в 2024 году: по статье Wikipedia про MQA 24 июля 2024, по статье про Tidal в мае 2024; источники расходятся ([MQA](https://en.wikipedia.org/wiki/Master_Quality_Authenticated), [Tidal](https://en.wikipedia.org/wiki/Tidal_(service))). Сейчас это «MQA Labs, a division of Lenbrook» с продуктами MQA, QRONO и AIRIA ([mqalabs.com](https://www.mqalabs.com/)). Объявленный Lenbrook MQA-only стриминг (план на май 2025): факт запуска подтвердить не удалось.
- MQA-файл обратно совместим: это FLAC, который без декодера играет как обычный PCM, при этом младшие биты становятся шумом («as few as 13 bits»). Сам кодек с потерями ([Wikipedia](https://en.wikipedia.org/wiki/Master_Quality_Authenticated)).
- Решение: MQA не поддерживать и прямо написать об этом в README. Открытого лицензируемого декодера нет.

### 1.4 DSD

- DoP: DSD64 (2.8224 МГц, 1 бит) упаковывается в 24-битный PCM на 176.4 кГц, старшие 8 бит служат маркером и чередуются 0x05/0xFA. DSD128 требует 352.8 кГц ([DoP open standard v1.1](https://dsd-guide.com/sites/default/files/white-papers/DoP_openStandard_1v1.pdf)). Любая обработка (громкость, EQ, ресэмплинг) ломает DoP, поэтому нужен bit-perfect тракт.
- Два пути на ESP32: (а) DoP в ЦАП с аппаратной поддержкой DSD/DoP (поддержку проверять по даташиту выбранного ЦАПа); (б) DSD→PCM на самом ESP32. Реализация в arduino-audio-tools упрощённая, её качество ниже, чем у нормальной FIR-децимации (оценка).
- Приоритет низкий: каталог DSD маленький, а 1-битный файл по размеру примерно равен PCM 16/176.4.

---

## 2. Lossless по проводу: bit-perfect и как это доказать

### 2.1 Условия bit-perfect в прошивке
1. Декодер без потерь (все перечисленные lossless-декодеры).
2. Никакого пересэмплирования. I2S переключается на частоту файла. На классическом ESP32, P4 и S31 есть APLL (`SOC_CLK_APLL_SUPPORTED` в [soc_caps ESP-IDF v6.1](https://github.com/espressif/esp-idf/tree/v6.1/components/soc)), у ESP32-S3 его нет. На S3 нужен внешний MCLK (`I2S_CLK_SRC_EXTERNAL`, «if supports») или ЦАП с собственным PLL и генераторами ([I2S S3](https://docs.espressif.com/projects/esp-idf/en/latest/esp32s3/api-reference/peripherals/i2s.html), [I2S ESP32](https://docs.espressif.com/projects/esp-idf/en/latest/esp32/api-reference/peripherals/i2s.html)). У ESP32 APLL может быть занят EMAC, тогда драйвер работает на текущей частоте APLL.
3. Громкость в аппаратном регистре ЦАПа или аналоговая. Цифровая громкость, EQ, ReplayGain и кроссфейд отключаются в режиме «Bit-perfect» (в README cspot то же сказано про внешнюю громкость: [cspot](https://github.com/feelfreelinux/cspot)).
4. Ширина слота I2S не меньше разрядности файла (24 бит в 32-битном слоте).

### 2.2 Как проверить (три уровня, все дешёвые)
| Уровень | Что доказывает | Как |
|---|---|---|
| MD5 декодера | декодирование без потерь | В STREAMINFO FLAC хранится MD5 всех декодированных сэмплов, чередованных, signed little-endian ([RFC 9639](https://www.rfc-editor.org/rfc/rfc9639.html)). dr_flac MD5 читает, но не проверяет ([dr_flac.h](https://github.com/mackron/dr_libs/blob/master/dr_flac.h)), так что MD5 нужно считать самим (mbedTLS). На экране показывать значок «✓ bit-exact». |
| Захват I2S | тракт до входа ЦАПа | Логический анализатор плюс декодер I2S в sigrok/PulseView, который умеет выгружать WAV ([pd.py](https://github.com/sigrokproject/libsigrokdecode/blob/master/decoders/i2s/pd.py)). Выгрузку сравнить с `ffmpeg -i x.flac -f s24le` побайтно или по MD5. Оценка: дешёвому анализатору на 24 МГц хватает для 44.1/48 кГц при 32-битных слотах (BCLK ≈ 2.8–3.1 МГц); на 96 кГц запас мал. |
| S/PDIF-петля | весь цифровой тракт | Если сделать S/PDIF-выход (squeezelite-esp32 так умеет, до 24 бит), записать его USB-приёмником на ПК и сделать null-тест против исходника. |

Готовая функция прошивки: «тестовый режим» с битовым паттерном (счётчик, walking-ones) и автоматическая проверка MD5 на каждом FLAC.

---

## 3. Bluetooth: что реально и как честно написать

### 3.1 Что умеет железо и стек
| Чип | BT-наушники (A2DP) | LE Audio | Комментарий |
|---|---|---|---|
| ESP32 (классический) | да, BR/EDR | нет | в soc_caps есть `SOC_BT_CLASSIC_SUPPORTED`, нет `SOC_BLE_AUDIO_SUPPORTED` |
| ESP32-S3 | **нет** (нет BR/EDR) | **нет** | к S3 беспроводные наушники подключить нельзя, нужен отдельный BT-модуль |
| ESP32-S31 | да | да | в soc_caps есть BT Classic, BLE Audio, APLL и USB OTG (в UAC-компоненте по умолчанию HS). В ESP-IDF v6.1 поддержка в статусе preview ([статус S31](https://developer.espressif.com/hardware/esp32s31/)) |
| ESP32-P4 | нет радио | нет | нужен сопроцессор |

### 3.2 Кодеки
- **SBC**: обязательный кодек. High Quality (bitpool 53, 44.1 кГц) ≈ 328 кбит/с; SBC XQ до ≈ 551 кбит/с, но только если его принимает приёмник ([Wikipedia SBC](https://en.wikipedia.org/wiki/SBC_(codec))). В API ESP-IDF SEP SBC задаётся с `min_bitpool` и `max_bitpool` ([esp_a2dp_api.h v6.1](https://github.com/espressif/esp-idf/blob/v6.1/components/bt/host/bluedroid/api/include/api/esp_a2dp_api.h)). Работает ли XQ с популярными наушниками, нужно проверить.
- **AAC**: в **ESP-IDF v6.1** (релиз 2026-08-27) появился путь external codec и примеры [`a2dp_source_aac`](https://github.com/espressif/esp-idf/tree/v6.1/examples/bluetooth/bluedroid/classic_bt/a2dp_source_aac) и [`a2dp_sink_stream_aac`](https://github.com/espressif/esp-idf/tree/v6.1/examples/bluetooth/bluedroid/classic_bt/a2dp_sink_stream_aac) для ESP32 и ESP32-S31, с кодированием и декодированием через esp_audio_codec. Ограничение: AAC-энкодер esp_audio_codec выдаёт CBR 12–160 кбит/с, поэтому AAC в наушники ≤ 160 кбит/с. M12 и ATRAC помечены «Not supported yet»; vendor-кодеков (aptX, LDAC) в официальном API нет.
- **aptX / aptX HD / LDAC**: есть только **приёмники** на патченом Bluedroid. [cfint/esp32-a2dp-sink](https://github.com/cfint/esp32-a2dp-sink) поддерживает AAC, aptX/LL/HD, LDAC, Opus 05 и LC3plus HR на ESP-IDF 5.1.4; AAC требует PSRAM; лицензия NOASSERTION. [WillyBilly06/ESP32-A2DP-SINK-WITH-CODECS-UPDATED](https://github.com/WillyBilly06/ESP32-A2DP-SINK-WITH-CODECS-UPDATED) даёт LDAC до 96/24 на ESP32-WROOM без PSRAM на ESP-IDF 5.5.2, но **файла лицензии нет**. Готового **передатчика** aptX или LDAC на ESP32 найти не удалось. Энкодер LDAC в AOSP открыт под Apache-2.0, но его NOTICE требует «certification process» Sony для продуктов ([libldac NOTICE](https://github.com/open-vela/external_libldac)). Оригинальные патенты aptX истекли, свободная реализация libopenaptx существует ([Wikipedia aptX](https://en.wikipedia.org/wiki/AptX)).
- **LDAC не lossless**: 330/660/990 кбит/с на 96/48 кГц, это вариант ATRAC9 с потерями ([Wikipedia LDAC](https://en.wikipedia.org/wiki/LDAC_(codec))).
- **aptX Lossless**: 16/44.1 до ≈ 1.2 Мбит/с, только на платформах Qualcomm с High Speed Link ([Wikipedia aptX](https://en.wikipedia.org/wiki/AptX)). Для ESP32 недоступен.
- **LE Audio / LC3**: в ESP-IDF v6.1 есть примеры [esp_ble_audio](https://github.com/espressif/esp-idf/tree/v6.1/examples/bluetooth/esp_ble_audio) (BAP unicast и broadcast, то есть Auracast, плюс TMAP) для ESP32-H4 и ESP32-S31. LC3 кодек с потерями. [liblc3 от Google (Apache-2.0)](https://github.com/google/liblc3) включает LC3plus HR. У LC3plus HR до 96 кГц, и Fraunhofer заявляет «seamless switching between lossless and lossy modes» ([Fraunhofer](https://www.iis.fraunhofer.de/en/ff/amm/communication/lc3.html)). Наушников с lossless LC3plus на рынке я не нашёл.
- Позиция Spotify: «Bluetooth doesn't provide enough bandwidth to transmit lossless audio» ([Spotify newsroom](https://newsroom.spotify.com/2025-09-10/lossless-listening-arrives-on-spotify-premium-with-a-richer-more-detailed-listening-experience/)).

### 3.3 Формулировка для README (предлагаю дословно)
> **Проводной выход**: FLAC, ALAC, WAV, AIFF и WavPack воспроизводятся без потерь, до 24 бит / 96 кГц (192 кГц на поддерживаемых платах), без пересэмплирования. В режиме Bit-perfect цифровая громкость и эффекты отключены. Точность декодирования FLAC проверяется по MD5 прямо на плеере.
> **Bluetooth**: звук передаётся со сжатием с потерями (SBC, на ESP-IDF 6.1+ также AAC). Lossless по Bluetooth плеер не поддерживает. Единственный массовый lossless-кодек, aptX Lossless, работает только на чипах Qualcomm. LDAC и aptX HD тоже кодеки с потерями.
> **MQA** не поддерживается: такие файлы играют как обычный FLAC.

---

## 4. Источники музыки

### 4.1 Легально купить lossless
| Где | Форматы | Нюансы для аудитории РФ/СНГ |
|---|---|---|
| Bandcamp | FLAC, ALAC, WAV, AIFF, а также MP3 320/V0, AAC, Vorbis ([Wikipedia](https://en.wikipedia.org/wiki/Bandcamp)); с 2023 года владелец Songtradr | Российские Visa перестали работать за рубежом после 5 марта 2022 ([Visa](https://usa.visa.com/about-visa/newsroom/press-releases.releaseId.18871.html)); автор во Вьетнаме платить может |
| Qobuz Store | WAV, AIFF, ALAC, FLAC до 24/192; DSD и DXD с октября 2024 ([Wikipedia](https://en.wikipedia.org/wiki/Qobuz)) | 26 стран, России в списке нет |
| HDtracks | FLAC, AIFF и др. до 24/192 ([Wikipedia](https://en.wikipedia.org/wiki/HDtracks)) | исторически магазин для США; UK-сайт закрыт в 2020 |
| 7digital | 16/24-бит FLAC, MP3 ([Wikipedia](https://en.wikipedia.org/wiki/7digital)); с 2023 года владелец Songtradr | работает ли сейчас потребительский магазин, не выяснено |
| Рип своих CD | FLAC с проверкой AccurateRip: EAC (Windows), XLD (macOS), [whipper (Linux, GPL-3.0)](https://github.com/whipper-team/whipper) | копия в личных целях разрешена ([ст. 1273 ГК РФ](https://www.consultant.ru/document/cons_doc_LAW_64629/f63562ebf49f4d5fbe0c3daa9ea22a689d2d64ab/)) |

### 4.2 Бесплатно и легально
| Источник | Что | Качество | Доступ из плеера |
|---|---|---|---|
| Jamendo | CC-музыка; API отдаёт mp31 (96k), mp32 (VBR), ogg, **flac** ([API](https://developer.jamendo.com/v3.0/tracks)) | до FLAC | нужен client_id; клиент можно встроить |
| Free Music Archive | CC-лицензии от CC BY до CC0; оператор Tribe of Noise ([FAQ](https://freemusicarchive.org/faq)) | формат в FAQ не указан | скачать на ПК |
| Internet Archive, Live Music Archive (etree) | 304 816 записей, из них 266 109 с FLAC (мой запрос к [advancedsearch](https://archive.org/advancedsearch.php) 2026-09-30) | FLAC | через API |
| LibriVox | аудиокниги в общественном достоянии ([about](https://librivox.org/pages/about-librivox/)); в IA 21 820 записей, на русском 76 (мой запрос) | MP3 | через API/RSS |

### 4.3 Свой сервер (основной рекомендуемый путь для «стриминга»)
| Сервер | Лицензия | Что даёт плееру |
|---|---|---|
| [Navidrome](https://github.com/navidrome/navidrome) (v0.64.2, 2026-09-24) | GPL-3.0 | Subsonic/OpenSubsonic; перекодирование на лету, включая Opus; сам скробблит в Last.fm и ListenBrainz ([docs](https://github.com/navidrome/website/blob/master/content/en/docs/usage/features/scrobbling.md)) |
| [OpenSubsonic API](https://github.com/opensubsonic/open-subsonic-api) | Apache-2.0 | `stream?format=raw` отключает перекодирование (оригинальный FLAC), `download` подходит для синхронизации на SD, расширения `transcoding` (`getTranscodeDecision`), `apiKeyAuthentication`, `songLyrics`, `playbackReport` |
| [gonic](https://github.com/sentriz/gonic) | GPL-3.0 | лёгкий Subsonic-сервер |
| [Jellyfin](https://github.com/jellyfin/jellyfin) | GPL-2.0 | свой API |
| [Audiobookshelf](https://github.com/advplyr/audiobookshelf) | GPL-3.0 | аудиокниги и подкасты; API с Bearer-токеном, прогресс и «Sync a Local Session» для офлайн-прослушивания ([API](https://api.audiobookshelf.org/)) |
| Plex | проприетарный | низкий приоритет |
| Funkwhale | нужно проверить (репозиторий не на GitHub) | низкий приоритет |
| [Lyrion Music Server (бывший LMS)](https://github.com/LMS-Community/slimserver) + squeezelite | GPL | плагинами подключаются Spotify, Deezer, Tidal, Qobuz, как в [squeezelite-esp32](https://github.com/sle118/squeezelite-esp32) |
| [Music Assistant](https://www.music-assistant.io/music-providers/) | Apache-2.0 | 60+ провайдеров, включая Spotify, Tidal, Qobuz, Deezer, YouTube Music и **Yandex Music** (неофициально, FLAC при подписке Plus: [провайдер](https://www.music-assistant.io/music-providers/yandex-music/)), Audiobookshelf, Radio Browser; вывод на плеер через Sendspin, Snapcast, Squeezelite, DLNA, AirPlay |

**Sendspin**: открытый протокол синхронного мультирума от Open Home Foundation. [sendspin-cpp](https://github.com/Sendspin/sendspin-cpp) распространяется под Apache-2.0 и есть как компонент ESP-IDF; декодирует FLAC, PCM и Opus. В Music Assistant он пока в «technical preview» и шлёт 16 бит ([MA Sendspin](https://www.music-assistant.io/player-support/sendspin/)). Для плеера это самый юридически чистый способ получить «все стриминги»: прошивка знает только открытый протокол, аккаунты живут на сервере пользователя.

### 4.4 Интернет-радио
- [Radio Browser API](https://api.radio-browser.info/): бесплатный и открытый, серверы находятся через DNS `all.api.radio-browser.info`, нужен «говорящий» User-Agent. На 2026-09-30 в базе **59 786 станций** (6 999 нерабочих), Россия 3 242, США 8 283. По кодекам: MP3 44 469, AAC+ 9 873, AAC 9 004, OGG 761, **FLAC всего 5** (мои запросы к `/json/stats`, `/json/codecs`, `/json/countries`).
- **Radio Paradise FLAC**: мой запрос к `https://stream.radioparadise.com/flac` вернул `Content-Type: application/ogg`, в STREAMINFO 44 100 Гц / 2 канала / 16 бит. Это настоящий lossless-поток в Ogg FLAC.
- **SomaFM**: 46 каналов; MP3 128, AAC 128, HE-AAC 64/32 кбит/с (по [channels.json](https://api.somafm.com/channels.json) и ICY-заголовкам). Lossless нет.
- Icecast/Shoutcast (ICY-метаданные), HLS (`esp_hls_stream` в [esp-adf-libs](https://github.com/espressif/esp-adf-libs), пример `pipeline_living_stream` в [ESP-ADF](https://github.com/espressif/esp-adf/tree/master/examples/player)).

### 4.5 Подкасты
- Прямые RSS-ленты без посредников.
- [Podcast Index API](https://github.com/Podcastindex-org/docs-api): бесплатный ключ; заголовок `Authorization = sha1(apiKey + apiSecret + unixTime)`. На устройстве считается легко, но секрет в open-source прошивке станет публичным, поэтому ключ пусть вводит каждый пользователь.
- Альтернатива: подкасты через Audiobookshelf с синхронизацией прогресса.

### 4.6 Стриминги
| Сервис | Официально для DIY | Неофициально | Качество | Вердикт |
|---|---|---|---|---|
| Spotify | нет: eSDK только для организаций, новые заявки только от устройств с голосовым ассистентом ([Spotify](https://developer.spotify.com/documentation/commercial-hardware)) | [cspot](https://github.com/feelfreelinux/cspot) (GPL-3.0, только Premium, Ogg Vorbis 96/160/320) | Lossless у Spotify: до 24/44.1 FLAC для Premium с 10 сентября 2025 ([newsroom](https://newsroom.spotify.com/2025-09-10/lossless-listening-arrives-on-spotify-premium-with-a-richer-more-detailed-listening-experience/)), но cspot его не умеет (issue #178). В librespot 0.8.0 (ноябрь 2025) добавлен начальный FLAC-декодер, автор PR сам не смог его проверить ([PR #1589](https://github.com/librespot-org/librespot/pull/1589)) | эксперимент. Последний пуш cspot 2025-09-30, без ответа висят issue «Cannot fetch CDN URL» (март 2026) и «New Spotify API restrictions» (январь 2026). В России Spotify приостановил работу ([Wikipedia](https://en.wikipedia.org/wiki/Spotify)) |
| Tidal | [TIDAL SDK](https://github.com/tidal-music/tidal-sdk) (Apache-2.0) только для Web, Android и iOS; Tidal Connect только для партнёров | [tidal-connect](https://github.com/GioF71/tidal-connect): бинарник из устройств iFi в Docker на ARM Linux | до FLAC 24/192 | на ESP32 нереально; только через сервер (MA, LMS) |
| Qobuz | Qobuz Connect запущен в мае 2025 ([Wikipedia](https://en.wikipedia.org/wiki/Qobuz)); публичной программы для DIY не нашёл | [qonductor (Rust, «UNDER ACTIVE DEVELOPMENT»)](https://github.com/nickblt/qonductor), qobuz-proxy и другие мосты на Linux | до 24/192 | через сервер; Qobuz работает в 26 странах, России среди них нет |
| Яндекс Музыка | официального API нет | [yandex-music-api (LGPL-3.0, «неофициальная»)](https://github.com/MarshalX/yandex-music-api); `/get-file-info` отдаёт `flac-mp4`, зашифрованный AES-CTR ключом из ответа ([issue](https://github.com/llistochek/yandex-music-downloader/issues/112#issuecomment-2812535100)) | официально: «Превосходное» = FLAC, а также AAC 256 или MP3 320, только с подпиской Плюс ([справка](https://yandex.ru/support/music/ru/listening/quality.md)) | не встраивать в прошивку. Условия (п. 2.7) допускают личное использование только в пределах предоставленных технических возможностей ([условия](https://yandex.ru/legal/music_termsofuse/)), а расшифровка FLAC близка к обходу ТСЗ ([ст. 1299](https://www.consultant.ru/document/cons_doc_LAW_64629/b308f637fbec133fdf6e9aa889f9f06620285695/)). Пусть пользователь сам ставит неофициальный провайдер в Music Assistant |
| Deezer | публичного SDK для устройств не нашёл ([developers](https://developers.deezer.com/)) | через плагины LMS или MA | FLAC 16/44.1 ([Wikipedia](https://en.wikipedia.org/wiki/Deezer)) | только через сервер |

### 4.7 Режимы «плеер как приёмник»
| Режим | Проект | Лицензия | Качество | Замечания |
|---|---|---|---|---|
| AirPlay 2 | [rbouteiller/airplay-esp32](https://github.com/rbouteiller/airplay-esp32) (ESP32, S2, S3, C5) | **Non-Commercial** | буферный AirPlay 2 идёт в **AAC**, realtime AirPlay 1 в ALAC; выход 44.1 или 48 кГц ([architecture.md](https://github.com/rbouteiller/airplay-esp32/blob/main/docs/reference/architecture.md)) | код нельзя взять в GPL- или коммерческий проект без разрешения автора |
| AirPlay 1 (RAOP) | в squeezelite-esp32 | squeezelite GPL-3.0-or-later ([LICENSE](https://github.com/ralph-irving/squeezelite)), у форка файла лицензии нет | ALAC 16/44.1 | без мультирума AirPlay 2 |
| DLNA/UPnP renderer | [пример ESP-ADF](https://github.com/espressif/esp-adf/tree/master/examples/advanced_examples/dlna) (≈ 272 КБ памяти: 110 КБ внутренней RAM и 162 КБ PSRAM); [arduino-dlna (MIT)](https://github.com/pschatzmann/arduino-dlna) | ESPRESSIF MIT / MIT | что пришлёт сервер, включая FLAC | хорошо дружит с BubbleUPnP и MA |
| Snapcast client | [CarlosDerSeher/snapclient](https://github.com/CarlosDerSeher/snapclient) | GPL-3.0 | FLAC, Opus, PCM 16 бит до 48 кГц | мультирум |
| LMS/squeezelite | [squeezelite-esp32](https://github.com/sle118/squeezelite-esp32) | GPL | FLAC и ALAC до 96k (в 32-битной сборке) | эталон, но нужен WROVER с PSRAM |
| Sendspin | [sendspin-cpp](https://github.com/Sendspin/sendspin-cpp) | Apache-2.0 | FLAC, Opus, PCM (MA пока шлёт 16 бит) | technical preview |
| USB-ЦАП | [usb_device_uac](https://github.com/espressif/esp-iot-solution/tree/master/components/usb/usb_device_uac) для S2, S3, P4 (HS на P4 и S31) | Apache-2.0 (esp-iot-solution) | 16/24/32 бит, **частота фиксирована**, динамической смены нет; по документации airplay-esp32 **44100 не работает** из-за целочисленного деления, поэтому 48 кГц ([usb-audio.md](https://github.com/rbouteiller/airplay-esp32/blob/main/docs/features/usb-audio.md)) | у классического ESP32 USB нет. Для бит-точного USB-ЦАПа 44.1 нужно дописать компонент или взять UAC2 из TinyUSB |
| Внешний USB-ЦАП (host) | [usb_host_uac](https://github.com/espressif/esp-usb/tree/master/host/class/uac/usb_host_uac) | Apache-2.0 | **только UAC 1.0** | многие донглы работают по UAC2; совместимость нужно проверять |
| BT-приёмник с телефона | [пример ESP-IDF v6.1 a2dp_sink_stream_aac](https://github.com/espressif/esp-idf/tree/v6.1/examples/bluetooth/bluedroid/classic_bt/a2dp_sink_stream_aac) (SBC и AAC); патченые стеки с LDAC и aptX (см. 3.2) | Apache-2.0 для IDF; у патчей лицензия неясна | SBC, AAC, LDAC (с потерями) | только ESP32 и S31 |

---

## 5. Скробблинг, плейлисты, тексты

| Функция | Как | Детали |
|---|---|---|
| ListenBrainz | `POST /1/submit-listens`, заголовок `Authorization: Token <user token>`, до 1000 прослушиваний за запрос, тип `import` для накопленных офлайн ([docs](https://listenbrainz.readthedocs.io/en/latest/users/api/core.html)) | простейший вариант: только токен, секрет не нужен. Правило: половина трека или 4 минуты |
| Last.fm | `track.scrobble`: до 50 за пакет, нужен `api_key`, `api_sig`, `sk`; трек длиннее 30 с; есть коды ошибок «Timestamp too old/new» ([scrobbling](https://www.last.fm/api/scrobbling), [track.scrobble](https://www.last.fm/api/show/track.scrobble)); для устройств без браузера есть `auth.getMobileSession` (логин и пароль) ([mobileauth](https://www.last.fm/api/mobileauth)) | Условия: только некоммерческое использование ([ToS](https://www.last.fm/api/tos)). Секрет API в открытой прошивке станет публичным, поэтому ключ вводит пользователь, либо скробблинг идёт через сервер (Navidrome) |
| Офлайн-журнал | `.scrobbler.log` в формате Rockbox/Audioscrobbler | готовые загрузчики уже есть: [rb-scrobbler](https://github.com/jeselnik/rb-scrobbler) (Last.fm) и [logscrobbler](https://github.com/nichobi/logscrobbler) (ListenBrainz). Функция работает даже без Wi-Fi в прошивке |
| Плейлисты | M3U/M3U8 на SD; Subsonic `getPlaylists`; ListenBrainz JSPF, включая `/playlists/createdfor` с рекомендациями для пользователя ([playlist API](https://listenbrainz.readthedocs.io/en/latest/users/api/playlist.html)) | Фишка: подборки ListenBrainz «для вас» сопоставляются с локальной библиотекой по MBID (нужна разметка Picard), получается офлайн-«радио рекомендаций» |
| Тексты | LRC рядом с файлом; [LRCLIB](https://github.com/tranxuanthang/lrclib) (MIT): ключ не нужен, мой запрос к `/api/get` и `/api/search` вернул синхронизированные тексты, в том числе на русском | кэшировать на SD |

---

## 6. Лицензии используемых кусков (что можно брать в open-source)

| Компонент | Лицензия | Можно ли в GPL-3 прошивку | Можно ли продавать наборы |
|---|---|---|---|
| esp_audio_codec, ESP-ADF | Espressif Modified MIT / ESPRESSIF MIT: только с чипами Espressif, бинарники | конфликт с GPL спорный. Проекты вроде squeezelite-esp32 и snapclient всё равно линкуют блобы ESP-IDF; эта серая зона широко принята | да, на чипах Espressif |
| cspot, arduino-audio-tools, snapclient, squeezelite, Navidrome | GPL-3.0 | да | да, с исходниками |
| airplay-esp32 | Non-Commercial | нет | нет без разрешения автора |
| WillyBilly06 LDAC sink | лицензии нет, то есть все права у автора | нет | нет |
| cfint/esp32-a2dp-sink, libldac-dec | NOASSERTION или нет | под вопросом | под вопросом |
| libldac (энкодер) | Apache-2.0 плюс требование сертификации Sony | да | нужна сертификация |
| AAC-декодеры | патенты Via LA: $0.98 за штуку (первые 500k), вступительный взнос $15 000 или $1 000 для малых компаний ([Via LA](https://www.via-la.com/licensing-programs/aac/)) | код да | для продаваемого продукта формально нужна лицензия |
| MP3 | лицензионная программа закрыта 23 апреля 2017 ([Fraunhofer](https://www.iis.fraunhofer.de/en/ff/amm/consumer-electronics/mp3.html)) | да | да |
| FLAC, Opus, Vorbis, ALAC, WavPack, APE, dr_flac, minimp3, liblc3, sendspin-cpp | BSD, Apache, PD, CC0 | да | да |

Рекомендация: ядро прошивки выпускать под GPL-3.0-or-later (это позволяет переиспользовать cspot, snapclient, arduino-audio-tools и squeezelite) и держать список сторонних лицензий в `THIRD_PARTY.md`. AirPlay 2 и LDAC-приёмник писать самим или договариваться с авторами. esp_audio_codec подключать флагом сборки.

---

## 7. Конкретные преимущества перед Tangara (в части «что и как слушать»)

1. Родная частота и 24 бита на проводе, режим Bit-perfect. У Tangara всё идёт в 48/16 через Speex MIN.
2. Проверка точности декодирования по MD5 FLAC прямо на экране. Аналогов в прошивках DIY-DAP не нашёл.
3. AAC, M4A и M4B с главами. У Tangara нет AAC: сторонний [TangaraCopy](https://github.com/BrianEnigma/TangaraCopy) перекодирует неподдерживаемые файлы в MP3.
4. Wi-Fi функции, которых в прошивке Tangara нет: синхронизация FLAC с Navidrome или Audiobookshelf на SD, радио (≈ 59.8 тыс. станций плюс Radio Paradise FLAC), подкасты, скробблинг, тексты, клиенты Sendspin, Snapcast и DLNA.
5. Bluetooth: SBC на родных 44.1 кГц без пересэмплирования (Tangara шлёт SBC 48/16), AAC в наушники на ESP-IDF 6.1, режим BT-приёмника.
6. USB-ЦАП на S3, S31 и P4 (у Tangara USB обслуживает SAMD21; поддержку UAC не проверял).

---

## 8. Итог: источники, качество, легальность, сложность, версия прошивки

| Источник | Как работает | Качество | Легальность | Сложность | Версия |
|---|---|---|---|---|---|
| Свои файлы на SD (FLAC, ALAC, WAV, AIFF, WV) | локальное декодирование | lossless до 24/96, 24/192 где хватает CPU | легально (свои или купленные) | низкая | v1.0 |
| MP3, AAC, Opus, Vorbis, M4B с главами | локально | с потерями | легально | низкая-средняя (демуксер M4B) | v1.0 |
| Рип CD | EAC, XLD, whipper → FLAC | 16/44.1 lossless | ст. 1273 ГК РФ | низкая | v1.0 |
| BT-наушники SBC | A2DP source | с потерями, ≈ 328 кбит/с | легально (квалификация BT SIG нужна только продукту) | низкая | v1.0 |
| Офлайн-скробблинг `.scrobbler.log` | журнал на SD | нет | легально | низкая | v1.0 |
| Синхронизация с Navidrome/Subsonic на SD | `download` / `stream?format=raw` по Wi-Fi | оригинальный FLAC | легально | средняя | v1.1 |
| Интернет-радио | Radio Browser, Icecast/ICY, HLS | в основном MP3/AAC; Radio Paradise FLAC 16/44.1 | легально (слушание публичных потоков) | средняя | v1.1 |
| Подкасты | RSS, Podcast Index (ключ пользователя) | MP3/AAC | легально | средняя | v1.1 |
| Audiobookshelf | REST API, синхронизация прогресса | как в файле | легально | средняя | v1.1 |
| ListenBrainz / Last.fm онлайн | прямое API или через Navidrome | нет | легально; Last.fm только некоммерчески | низкая-средняя | v1.1 |
| Тексты LRCLIB | HTTP API | нет | открытая база (MIT-сервер) | низкая | v1.1 |
| Стриминг с Subsonic-сервера | HTTP-поток, перекодирование в Opus по желанию | FLAC или Opus | легально | средняя | v1.2 |
| Sendspin (Music Assistant: Spotify, Tidal, Qobuz, Яндекс и др.) | клиент открытого протокола | FLAC 16 бит (сейчас) | протокол чистый; легальность провайдеров на совести сервера пользователя | средняя | v1.2 |
| Snapcast | клиент | FLAC 16/48 | легально | средняя | v1.2 |
| DLNA renderer | UPnP AV | что пришлёт сервер | легально | средняя | v1.2 |
| USB-ЦАП (S3, S31, P4) | UAC | 16/24 бит, пока фиксированные 48 кГц | легально | средняя-высокая | v1.2 |
| AAC в наушники | ESP-IDF 6.1 external codec | ≤ 160 кбит/с AAC | патенты AAC при продаже | средняя | v2.0 |
| BT-приёмник с телефона (SBC, AAC) | A2DP sink | с потерями | легально | низкая | v2.0 |
| LE Audio / Auracast (S31) | BAP, TMAP | LC3, с потерями | легально | высокая, preview | v2.x |
| APE, TTA, DSD (DoP) | локально | lossless / DSD | легально | средняя-высокая | v2.0 |
| Spotify Connect (cspot) | неофициальный реверс | Vorbis 320, без lossless | нарушает условия Spotify; в РФ сервис не работает | высокая, работоспособность в 2026 не подтверждена | эксперимент |
| AirPlay 2 | airplay-esp32 | AAC (буферный) или ALAC | код Non-Commercial | средняя | только по договорённости с автором |
| LDAC и aptX приёмник | патченый Bluedroid | LDAC до 96/24, с потерями | лицензии кода нет; LDAC требует сертификации Sony | высокая | эксперимент |
| Яндекс Музыка напрямую | неофициальный API и расшифровка | FLAC (Плюс) | риск по ст. 1299 и условиям сервиса | высокая | не делать; только через MA у пользователя |
| Tidal, Qobuz, Deezer напрямую | нет пути для ESP32 | — | — | — | только через сервер |
| MQA | — | — | проприетарный | — | не планировать |


## RECOMMENDATIONS
- Сделать bit-perfect проводной тракт главным отличием: I2S на родной частоте файла, 24 бит в 32-битном слоте, громкость в аппаратном регистре ЦАПа, режим Bit-perfect без DSP и ReplayGain, значок проверки MD5 FLAC на экране. Гарантировать 24/96, а 24/192 давать там, где это подтвердил бенчмарк.
- Если нужны BT-наушники, выбирать классический ESP32 сейчас или ESP32-S31, когда он станет доступен: у S3 нет ни BR/EDR, ни LE Audio. S31 закрывает всё сразу: APLL, A2DP, LE Audio, USB HS.
- Для «полностью открытой» прошивки брать открытые декодеры (dr_flac или libFLAC, Apple ALAC, libopus, Tremor, minimp3, WavPack), а esp_audio_codec подключать флагом сборки прежде всего ради AAC. Лицензию ядра выбрать GPL-3.0-or-later и вести THIRD_PARTY.md.
- Не встраивать код airplay-esp32 (Non-Commercial) и LDAC-приёмника WillyBilly06 (без лицензии). Либо писать своё, либо получить у авторов письменное разрешение или смену лицензии.
- Стриминги не встраивать напрямую. Реализовать клиенты открытых протоколов (OpenSubsonic, Sendspin, Snapcast, DLNA), а аккаунты Spotify, Tidal, Qobuz, Deezer и Яндекс оставить серверу пользователя (Music Assistant, LMS). В README прямо написать, что прошивка не содержит неофициальных клиентов сервисов.
- Дорожная карта: v1.0 офлайн (FLAC, ALAC, WAV, AIFF, WV, MP3, AAC, Opus, Vorbis, M4B с главами, M3U, SBC на родной частоте, .scrobbler.log); v1.1 Wi-Fi (синхронизация с Navidrome или Audiobookshelf на SD, Radio Browser, RSS-подкасты, ListenBrainz, LRCLIB); v1.2 сетевые клиенты и USB-ЦАП; v2.0 AAC в наушники (ESP-IDF 6.1), режим BT-приёмника, APE, TTA и DoP; cspot оставить экспериментальной опцией.
- Скробблинг сначала сделать в ListenBrainz (только токен, тип import для офлайн-пакетов), а Last.fm через ключ пользователя или через Navidrome, чтобы не публиковать секрет API в репозитории.
- Вставить в README честную формулировку про lossless: по проводу да, по Bluetooth нет (SBC или AAC с потерями, aptX Lossless только у Qualcomm, LDAC с потерями), MQA не поддерживается.
- Собрать стенд проверки: логический анализатор плюс декодер I2S в sigrok с выгрузкой WAV и побайтным сравнением с ffmpeg, а при наличии S/PDIF null-тест. Показать это в ролике как доказательство bit-perfect и сравнить с Tangara, которая пересэмплирует в 48/16.

## OPEN QUESTIONS
- Реальная загрузка CPU и расход памяти для FLAC 24/192 и APE -c4000/-c5000 на классическом ESP32 с PSRAM и на S3: нужен бенчмарк на железе, в отчёте только экстраполяция.
- Можно ли через SBC SEP в ESP-IDF 6.1 (min_bitpool и max_bitpool, dual channel) получить SBC XQ около 551 кбит/с с популярными наушниками?
- Хватит ли CPU классического ESP32 на кодирование aptX или LDAC в режиме передатчика (готовых проектов нет), и нужна ли сертификация Sony для open-source DIY без продажи?
- Работает ли cspot в 2026 году вообще: issue «Cannot fetch CDN URL» и «New Spotify API restrictions» остаются без ответа; проверить на Premium-аккаунте, а также реальную работу FLAC в librespot 0.8.
- Доступность Tidal в РФ и СНГ и работает ли сейчас потребительский магазин 7digital: первоисточники не открылись.
- Есть ли официальная программа Qobuz Connect для малых производителей или DIY.
- Какой предел давности офлайн-скробблов у Last.fm: в документации есть только коды ошибок «too old/new» без числа.
- Какой ЦАП выбрать с аппаратной поддержкой DoP/DSD и с аппаратной громкостью (для bit-perfect), и нужен ли внешний MCLK на S3 без APLL.
- Лицензия TTA-декодера (Rockbox libtta и официальная libtta) и итоговая совместимость всего набора кодеков с выбранной лицензией прошивки.
- Считаются ли блобы ESP-IDF (Wi-Fi, BT) и esp_audio_codec допустимыми для GPL-3.0 прошивки: нужна короткая юридическая позиция в README.
- Данные по Tangara взяты с GitHub-зеркала Hwenray/tangara-fw, потому что Codeberg отдаёт мусор скрейперам: стоит сверить с оригинальным репозиторием, что формат 48/16 не изменился после v2.1.0.
- Российские lossless-сервисы (Звук Hi-Fi, VK Музыка): проверить форматы и наличие открытых API, страница zvuk.com не загрузилась.