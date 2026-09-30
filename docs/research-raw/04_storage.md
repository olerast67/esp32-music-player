# Хранение музыки и перенос файлов

# Хранение музыки и перенос файлов: исследование для open-source DAP на ESP32

Дата: 2026-09-30. Цены в USD, взяты с LCSC/JLCPCB/MemoryMarket на дату проверки. Оценки помечены словом «оценка».

## 0. Коротко

1. **Основной носитель — microSD (SDXC до 2 ТБ) в слоте push-push, подключённый по SDMMC 4-bit, а не по SPI.** Tangara подключает карту по SPI ([storage.cpp](https://codeberg.org/cool-tech-zone/tangara-fw/raw/branch/main/src/drivers/storage.cpp)). SDMMC на ESP32 через FatFs даёт около 3,0–3,4 МБ/с последовательного чтения, SPI около 0,8–1,2 МБ/с ([drorgl benchmarks](https://github.com/drorgl/esp32-sd-card-benchmarks)).
2. **Встроенную eMMC в первую версию не ставить.** В 2026 году память подорожала в разы. На JLCPCB 8 ГБ стоит $20,96, 32 ГБ от $39,63, 64 ГБ $63–77 ([JLCPCB eMMC](https://jlcpcb.com/parts/2nd/Memory/eMMC_2323)). Корпус BGA-153 требует рентген-контроля при монтаже ([JLCPCB SDINBDG4-32G](https://jlcpcb.com/partdetail/SANDISK-SDINBDG432G/C2830394)), руками такое не запаять. Посадочное место на плате можно оставить под вариант «Pro».
3. **SD NAND для музыки не годится.** Максимум 8 ГБ, $52–69, нет в наличии, интерфейс SD 2.0 до 25 МБ/с ([LCSC CSNP64GCR01-AOW](https://www.lcsc.com/product-detail/C5365291.html)).
4. **Перенос с ПК:**
   - Если основной чип классический ESP32 (у него нет USB), лучший вариант — копеечный мост USB 2.0 HS → SD **GL823K** ($0,23–0,46, [LCSC](https://www.lcsc.com/product-detail/C284879.html)) плюс аналоговый мультиплексор шины SD **TS3A27518E** ($0,65–1,31, [LCSC](https://www.lcsc.com/product-detail/analog-switches-multiplexers_texas-instruments-ts3a27518epwr_C443721.html)). Так устроен открытый SDWire ([3mdeb/SDWire](https://github.com/3mdeb/SDWire)).
   - Если основной чип ESP32-S31 или P4 (есть USB HS), подойдёт штатный USB MSC на TinyUSB. Espressif приводит для P4 до 6,0 МБ/с на чтение и 4,5 МБ/с на запись ([esp-usb docs](https://docs.espressif.com/projects/esp-usb/en/latest/esp32p4/usb_device.html)).
5. **Файловая система: по умолчанию FAT32, exFAT как опция сборки.** В ESP-IDF exFAT по умолчанию выключен, и Espressif прямо советует сначала проверить лицензионные вопросы ([ESP-IDF FatFs](https://docs.espressif.com/projects/esp-idf/en/latest/esp32/api-reference/storage/fatfs.html)). exFAT защищён патентами Microsoft ([Wikipedia exFAT](https://en.wikipedia.org/wiki/ExFAT), [Microsoft licensing](https://www.microsoft.com/en-us/legal/intellectualproperty/tech-licensing/programs)).
6. **Медиатеку строить на своих простых файлах индекса, без LevelDB.** У Tangara база на LevelDB падает на библиотеках от 13 до 41 тыс. треков. Ошибка открыта с июля 2025 года и на март 2026 года не исправлена ([issue #413](https://codeberg.org/cool-tech-zone/tangara-fw/issues/413)).

---

## 1. Какой поток данных нужен (расчёт)

| Формат | Поток без сжатия | МБ/с | Примечание |
|---|---|---|---|
| MP3 320 кбит/с | 0,32 Мбит/с | 0,04 | |
| PCM 16/44,1 (CD) | 1,411 Мбит/с | 0,176 | FLAC примерно 0,09–0,12 МБ/с (оценка, сжатие 50–70 %) |
| PCM 24/96 | 4,608 Мбит/с | 0,576 | FLAC примерно 0,3–0,4 МБ/с (оценка) |
| PCM 24/192 | 9,216 Мбит/с | 1,152 | FLAC примерно 0,6–0,8 МБ/с (оценка) |
| PCM 32/384 | 24,576 Мбит/с | 3,072 | WAV |
| DSD64 (DSF) | 2,8224 МГц × 2 кан. | 0,706 | DSF хранится без сжатия |
| DSD128 | | 1,411 | |
| DSD256 | | 2,822 | |
| DSD512 | | 5,645 | |

Нужен запас в 2–3 раза: во время воспроизведения в фоне читаются база, обложки и идёт перемотка. Вывод:
- SPI (около 1 МБ/с через FatFs) тянет FLAC 24/192, но WAV 24/192 и DSD128 и выше уже на пределе.
- SDMMC 4-bit (3+ МБ/с через FatFs на классическом ESP32) с запасом тянет всё до DSD128. DSD256 проходит впритык, для него нужно читать крупными непрерывными блоками по 64–128 КБ. Проверить на прототипе.
- DSD512 реален только на S3/S31/P4 с 8-bit eMMC или UHS-I.

Буфер упреждающего чтения в PSRAM на 8 МБ вмещает около 11 с FLAC 24/192 и около 80 с FLAC 16/44 (расчёт). Карта успевает простаивать, что экономит батарею.

## 2. SDMMC-хост по чипам (по документации ESP-IDF)

| Чип | Слоты / разрядность | Режимы | Пины | Важные ограничения |
|---|---|---|---|---|
| **ESP32** | Slot 0 — 8-bit, Slot 1 — 4-bit | DS 20 МГц, HS 40 МГц; HS DDR 40 МГц только 4-bit eMMC | Только IO_MUX. Slot 1: CLK 14, CMD 15, D0 2, D1 4, D2 12, D3 13 | Пины Slot 0 заняты SPI-флешем в модулях WROOM/WROVER, поэтому **8-bit eMMC с модулем невозможна** ([doc](https://docs.espressif.com/projects/esp-idf/en/latest/esp32/api-reference/peripherals/sdmmc_host.html)). GPIO12 (D2) — strapping-пин напряжения флеша, нужен `espefuse set-flash-voltage 3.3V` (операция необратима), GPIO2 мешает прошивке ([doc](https://docs.espressif.com/projects/esp-idf/en/latest/esp32/api-reference/peripherals/sd_pullup_requirements.html)) |
| **ESP32-S3** | 2 слота, оба 1/4/8-bit | DS 20, HS 40 МГц; DDR только 4-bit eMMC | GPIO matrix, любые пины | Можно поставить 8-bit eMMC на Slot 0 и microSD на Slot 1 одновременно ([doc](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/peripherals/sdmmc_host.html)). Нет BR/EDR |
| **ESP32-P4** | Slot 0 — 1/4/8-bit и UHS-I, Slot 1 — 1/4-bit | UHS-I SDR104/SDR50/DDR50 для SD при 1,8 В | Slot 0 на выделенных пинах, Slot 1 через GPIO matrix | Питание IO нужно подавать отдельно (LDO) ([doc](https://docs.espressif.com/projects/esp-idf/en/latest/esp32p4/api-reference/peripherals/sdmmc_host.html)). SDR104 работает нестабильно, запрос закрыт как «Won't Do» ([#15276](https://github.com/espressif/esp-idf/issues/15276)) |
| **ESP32-S31** | 2 слота, Slot 0 с UHS-I | В доках IDF: SDR104/SDR50/DDR50 для SD, HS DDR для 4-bit eMMC | Выделенные IO (IO MUX) | В даташите модуля WROOM-3: «1-bit and 4-bit (8-bit mode not supported)», eMMC v4.51 ([WROOM-3 datasheet](https://documentation.espressif.com/esp32-s31-wroom-3_datasheet_en.html)). Доки IDF для S31 упоминают 8-line eMMC ([doc](https://docs.espressif.com/projects/esp-idf/en/latest/esp32s31/api-reference/peripherals/sdmmc_host.html)); на модуле рассчитывать на 4-bit. USB 2.0 HS OTG. В массовом производстве с 27.07.2026 ([Espressif](https://www.espressif.com/en/news/ESP32_S31_Mass_Production)) |

Теоретический потолок шины: 4-bit × 40 МГц = 20 МБ/с; 8-bit × 40 МГц = 40 МБ/с; SDR50 = 50 МБ/с; SDR104 = 104 МБ/с.

BW16 (RTL8720DN) по части SD-хоста не изучал.

## 3. Реальные скорости (замеры из открытых источников)

| Платформа | Условия | Чтение | Запись | Источник |
|---|---|---|---|---|
| ESP32 WROVER, SDMMC 4-bit 40 МГц, FatFs | блоки 16 КБ | 3,36 МБ/с | 3,36 МБ/с | [drorgl](https://github.com/drorgl/esp32-sd-card-benchmarks) |
| то же | блоки 32 / 64 КБ | 3,03 / 2,67 МБ/с | 0,37 / 0,35 МБ/с (провал записи) | там же |
| ESP32, SDMMC 40 МГц, блок 4 КБ | FatFs / raw | 1,55 / 3,43 МБ/с | 2,14 / 1,21 МБ/с | там же |
| ESP32, SPI 20 МГц, блок 4 КБ | FatFs / raw | 0,80 / 1,18 МБ/с | 1,16 / 0,80 МБ/с | там же |
| ESP32-S3, raw запись 20 КБ, 4-bit, 20 МГц | | | около 0,5 МБ/с («4 Mbps») | [esp-idf #11628](https://github.com/espressif/esp-idf/issues/11628) |
| ESP32-P4, Arduino SD_MMC 4-bit | последовательно | 2,50 МБ/с | 0,70 МБ/с | [arduino-esp32 #12027](https://github.com/espressif/arduino-esp32/issues/12027) |
| ESP32-S3, Arduino SD_MMC 1-bit (та же карта) | последовательно | 3,66 МБ/с | | там же |
| ESP32-P4, raw-тест в SDR104 208 МГц | блок 256 КБ | до 78,6 МБ/с (выводится лог, режим нестабилен) | до 38,2 МБ/с | [esp-idf #15276](https://github.com/espressif/esp-idf/issues/15276) |

Выводы:
- Скорость сильно зависит от ПО: размера блока, многоблочных команд CMD18/CMD25 и буферов FatFs.
- На классическом ESP32 рабочая оценка 3–4 МБ/с через FatFs и больше при raw-чтении крупных непрерывных кусков.
- Tangara на SPI получает заметно меньше. Точной цифры у них нет, есть только сам факт SPI (см. раздел 7).

## 4. Носители: цены и доступность (2026)

### 4.1 Рынок памяти 2026: всё дорого

- TrendForce: контрактные цены NAND +70–75 % во 2 кв. 2026 и ещё +10–15 % в 3 кв. По eMMC/UFS рост в 3 кв. замедлился ([TrendForce 3Q26](https://www.trendforce.com/presscenter/news/20260703-13134.html)).
- Спотовые цены eMMC 5.1 на 29.09.2026: 8 ГБ — $20,00; 16 ГБ — $21,00; 32 ГБ — $22,00; 64 ГБ — $22,50; 128 ГБ — $31,00 ([MemoryMarket](https://www.memorymarket.com/price/emmc)). При этом 64 ГБ стоит почти как 8 ГБ.
- Розница microSD:
  - SanDisk Extreme 128 ГБ: около $17 в октябре 2025 → около $40 в начале 2026.
  - Samsung EVO Select 512 ГБ: около $35 → около $70 ([jiaweing.com, 03.2026](https://jiaweing.com/blog/sd-card-prices-increased)).
  - 256 ГБ: $18 → $65 ([Yahoo Finance, 04.2026](https://finance.yahoo.com/sectors/technology/articles/memory-card-prices-jump-124-150718829.html)).

### 4.2 eMMC (BGA-153), цены за штуку

| Парт | Ёмкость | Цена | Где | Наличие |
|---|---|---|---|---|
| Samsung KLM8G1GETF-B041 | 8 ГБ | $20,96 | [JLCPCB](https://jlcpcb.com/parts/2nd/Memory/eMMC_2323) | 1294 шт |
| Samsung KLMAG1JETD-B041 | 16 ГБ | $28,17 | JLCPCB | 384 |
| Samsung KLMBG2JETD-B041 | 32 ГБ | $39,63 | JLCPCB | 83 |
| FORESEE FEMDRW032G-88A19 | 32 ГБ | $54,09 | JLCPCB | 192 |
| Samsung KLMCG4JETD-B041 | 64 ГБ | $63,04 | JLCPCB | 49 |
| FORESEE FEMDRW064G-88A19 | 64 ГБ | $76,96 | JLCPCB | 194 |
| Samsung KLMDG4UCTB-B041 | 128 ГБ | $92,12 | JLCPCB | 9 |
| FORESEE FEMDRW128G-88A19 | 128 ГБ | $110,46 | JLCPCB | 189 |
| FORESEE FEMDNN032G-A3A55 | 32 ГБ | $44,76 (1+) | [LCSC](https://www.lcsc.com/product-detail/C5117593.html) | 1 шт |
| FORESEE FEMDNN032G-C9A55 | 32 ГБ | $79,79 (1+) | [LCSC](https://www.lcsc.com/product-detail/C42395192.html) | 151 |
| Kingston EMMC08G-MV28-03022 | 8 ГБ | $49,43 (1+), $18,74 (1000+) | [LCSC](https://www.lcsc.com/product-detail/C44425991.html) | нет |

Минусы eMMC для DIY:
- BGA, на JLCPCB помечено «X-ray Inspection: Required» ([JLCPCB](https://jlcpcb.com/partdetail/FORESEE-NCEMASLD32G/C520992)).
- Ёмкость фиксирована, стоит $0,8–1,3 за ГБ против $0,14–0,3 за ГБ у microSD (расчёт по ценам выше).

Плюсы: память всегда в плеере, карта не выпадет, выше скорость случайного чтения. Альтернатива для самосборщиков — съёмный модуль eMMC на разъёме (пример: модуль 32 ГБ для Radxa ROCK за €24, [Arduino Store](https://store.arduino.cc/products/emmc-module-32gb)). Но стандарта разъёма нет.

### 4.3 SD NAND (LGA-8, распаивается как обычная микросхема)

| Парт | Ёмкость | Цена | Интерфейс | Наличие |
|---|---|---|---|---|
| CS CSNP64GCR01-AOW | 64 Гбит = 8 ГБ | $69,21 (1+), $52,17 (30+) | SD 2.0, 50 МГц, 25 МБ/с | нет ([LCSC](https://www.lcsc.com/product-detail/C5365291.html)) |
| CS CSNP4GCR01-BOW | 4 Гбит = 512 МБ | нет цены | SD 2.0 | нет ([LCSC](https://lcsc.com/product-detail/NAND-FLASH_Creat-Storage-World-CSNP4GCR01-BOW_C2691595.html)) |
| XTX XTSD08GLGEAG | 8 Гбит = 1 ГБ | нет цены | SD 2.0 / SPI, 50 МГц | нет ([LCSC](https://www.lcsc.com/product-detail/C558840.html)) |
| MK MKDV8GIL-AS | 8 Гбит = 1 ГБ | около $6 (по поисковой выдаче) | SD, 50 МГц | [LCSC](https://www.lcsc.com/product-detail/NAND-FLASH_MK-MKDV8GIL-AS_C379094.html) |

Вывод: SD NAND подходит максимум под служебные данные (настройки, шрифты, кеш), но для этого хватает и SPI-флеша модуля на 8–16 МБ. Для музыки SD NAND не подходит.

### 4.4 Слот microSD

- Korean Hroparts TF-01A (push-push, высота 1,85 мм): $0,18 (5+), $0,10 (1000+), на складе 200 тыс. шт ([LCSC C91145](https://www.lcsc.com/product-detail/C91145.html)).
- Карту покупает пользователь, поэтому в BOM плеера её цены нет.

## 5. Файловая система и лицензии

| Вопрос | Факт | Решение для проекта |
|---|---|---|
| exFAT в ESP-IDF | FatFs умеет exFAT, но ESP-IDF его не включает и не даёт пункта menuconfig. Нужно править конфиг компонента fatfs вручную. Espressif советует проверить лицензии ([ESP-IDF FatFs](https://docs.espressif.com/projects/esp-idf/en/latest/esp32/api-reference/storage/fatfs.html)) | exFAT сделать флагом сборки, выключенным в официальных бинарниках |
| Патенты exFAT | «A license is required in order to implement exFAT and use it in a product». Патенты US 8321439, 8606830, 7613738. С 2019 года для членов OIN они бесплатны только в рамках «Linux System» ([Wikipedia](https://en.wikipedia.org/wiki/ExFAT)). Лицензируют Tuxera, Segger, Paragon, Embedded Access, более 100 компаний ([Microsoft](https://www.microsoft.com/en-us/legal/intellectualproperty/tech-licensing/programs)) | Риск касается прежде всего продажи готовых устройств или китов с exFAT. Я не юрист. Если будете продавать, лучше FAT32 |
| FAT32 | Том до 2 ТБ при секторе 512 Б, файл до 4 ГиБ − 1 ([Wikipedia FAT](https://en.wikipedia.org/wiki/File_Allocation_Table)) | Этого хватает для SDXC до 2 ТБ. Трек DSD512 длиной 5 минут занимает около 1,7 ГБ (расчёт) |
| SDXC по умолчанию | SD Association назначила exFAT штатной ФС для SDXC больше 32 ГБ ([Wikipedia](https://en.wikipedia.org/wiki/ExFAT)) | Нужен пункт меню «Форматировать карту в FAT32» (FatFs `f_mkfs`, кластер 32–64 КБ) и инструкция для ПК |
| Лицензия FatFs | Свободная BSD-подобная, версия R0.16 с патчем от 10.07.2026 ([elm-chan](http://elm-chan.org/fsw/ff/)) | Проблем нет |
| Патенты VFAT (длинные имена) | Статус в этом исследовании не проверял | Проверить отдельно |
| Tangara | Поддерживает FAT32 и exFAT (по докам cooltech.zone, сайт был недоступен, 502). В sdkconfig включены `FATFS_LFN_HEAP`, `API_ENCODING_UTF_8`, `USE_FASTSEEK` ([sdkconfig.common](https://codeberg.org/cool-tech-zone/tangara-fw/raw/branch/main/sdkconfig.common)) | Взять те же опции: UTF-8 нужен для кириллицы, fastseek — для перемотки больших DSD/WAV |

## 6. Перенос музыки с ПК: варианты

| Способ | Скорость | Время на 64 ГБ (расчёт) | Цена деталей | Замечания |
|---|---|---|---|---|
| Вынуть карту и вставить в картридер ПК (UHS-I) | десятки МБ/с (зависит от карты) | около 13 мин при 80 МБ/с | $0 | Всегда оставить как запасной путь: слот снаружи корпуса |
| **Мост GL823K (USB 2.0 HS) + мукс** (для классического ESP32) | оценка 20–35 МБ/с: потолок USB 2.0 BOT и SD HS 25 МБ/с | около 30–55 мин | около $1,5–2,6 | Во время копирования плеер не видит карту |
| Мост GL3224 (USB 3.0, SDR104) + мукс | до 100 МБ/с у открытого ридера без мукса ([wuxx](https://github.com/wuxx/SD-Reader-GL3224)); через мукс ниже (оценка) | 15–30 мин | $0,75–1,39 + кварц 25 МГц | QFN-32, линии SuperSpeed в USB-C: сложная разводка |
| USB MSC на ESP32-P4/S31 (TinyUSB, HS) | P4: 6,0 чтение / 4,5 запись МБ/с при FIFO 32 КБ ([esp-usb](https://docs.espressif.com/projects/esp-usb/en/latest/esp32p4/usb_device.html)); реальный Arduino-проект: 3,5 / 0,907 МБ/с ([M5Tab PR](https://github.com/amcchord/M5Tab-Macintosh/pull/16)) | около 4 ч (4,5 МБ/с) … 20 ч (0,9 МБ/с) | $0 | Для S31 замеров нет. TinyUSB 0.21.0 (29.06.2026) добавил S31 HS ([releases](https://github.com/hathach/tinyusb/releases)) |
| USB MSC на ESP32-S3 (Full Speed) | 1 МБ/с чтение, 0,66 МБ/с запись (SDIO 4-bit) ([atomic14](https://www.atomic14.com/2023/10/09/esp32-s3-usbmsc)) | около 18–27 ч | $0 | На встроенном флеше: 0,93/0,93 МБ/с ([esp-usb S3](https://docs.espressif.com/projects/esp-usb/en/latest/esp32s3/usb_device.html)) |
| MTP (TinyUSB) | замеров не нашёл | н/д | $0 | Класс MTP появился в TinyUSB 0.19.0 (6 окт. 2025) ([releases](https://github.com/hathach/tinyusb/releases)); в esp_tinyusb есть `CONFIG_TINYUSB_MTP_ENABLED`. Пример для S3 работает на LittleFS, каталоги не протестированы ([RigoLigoRLC](https://github.com/RigoLigoRLC/esp32s3-tusb-mtp)). Плюс: ФС не надо отмонтировать. Минус: macOS не поддерживает MTP без сторонней программы |
| Wi-Fi (HTTP/WebDAV) | iperf ESP32 TCP RX: 40,5 Мбит/с по умолчанию, 29,8–31,5 Мбит/с с PSRAM, в экранированной камере ([Espressif](https://docs.espressif.com/projects/esp-idf/en/latest/esp32/api-guides/wifi-driver/wifi-performance-and-power-save.html)); на форуме сообщают о загрузке на SD около 50 КБ/с по умолчанию и около 400 КБ/с после настройки буферов ([esp32.com](https://esp32.com/viewtopic.php?t=10555)) | около 44 ч при 0,4 МБ/с | $0 | Подходит, чтобы докинуть пару альбомов. Делать отдельным режимом без A2DP |
| Tangara (SAMD21, USB FS, SD через SPI-мукс) | в доках сказано только «ограниченная скорость», советуют внешний картридер (cooltech.zone/get-started, по выдаче поиска) | много часов (оценка) | | ESP32 работает с картой по SPI, есть мукс и отдельное питание карты: `SdMuxTarget(SD_MUX_ESP)`, `kSdPowerEnable` ([storage.cpp](https://codeberg.org/cool-tech-zone/tangara-fw/raw/branch/main/src/drivers/storage.cpp)) |

Общее ограничение MSC: карту в каждый момент видит либо ПК, либо прошивка, одновременно нельзя («They can't be allowed to access the partition at the same time», [ESP-IDF tusb_msc](https://github.com/espressif/esp-idf/blob/master/examples/peripherals/usb/device/tusb_msc/README.md)).

## 7. Мост и мультиплексор для классического ESP32: схема и подводные камни

```
                 VBUS 5V ──────────────┬──────────────► зарядка
USB-C D+/D- ─────────────────► GL823K (питание только от VBUS, SSOP-16)
                                  │ SD CLK/CMD/D0..D3   CD◄── GPIO ESP32 ("вставлена карта")
                                  ▼
ESP32 Slot1 (14,15,2,4,12,13) ─► TS3A27518E (6 кан., 1:2) ─► microSD TF-01A
                                  ▲ SEL ◄── GPIO ESP32              ▲
                                                    VDD карты ◄── ключ питания ◄── GPIO ESP32
```

Детали:
- **GL823K-HCY04**: USB 2.0 HS, SD/SDHC/SDXC/MMC, питание 4,75–5,25 В, 50 мА в работе. $0,46 (1+) … $0,23 (1000+), на складе 122 тыс. шт ([LCSC](https://www.lcsc.com/product-detail/C284879.html)). Питание прямо от VBUS: на батарее мост обесточен и не тратит заряд. В карточке LCSC указан «Built-in clock generator»; нужен ли кварц, проверить по даташиту (PDF с LCSC не открылся).
- **GL3224** (альтернатива): USB 3.x, UHS-I SDR12…SDR104, MMC x1/x4/x8, встроенные регуляторы 5→3,3 и 3,3→1,2 В, кварц 25 МГц, QFN-32 (1 LUN) или QFN-48 (2 LUN) ([Genesys](https://www.genesyslogic.com.tw/en/product-detail/USB3.2Gen1_MemoryCardReader/GL3224)). $1,39 (1+) … $0,75 (980+) ([LCSC](https://www.lcsc.com/product-detail/C157357.html)). Открытые проекты на нём читают eMMC ([squidgeefish/eMMC-Reader](https://github.com/squidgeefish/eMMC-Reader), [dvdfreitag/USB3-eMMC](https://github.com/dvdfreitag/USB3-eMMC)).
- **TS3A27518E**: 6 каналов 1:2, полоса 240 МГц, Con 21,5 пФ, питание 1,65–3,6 В, рассчитан на SD/SDIO/MMC ([TI](https://www.ti.com/product/TS3A27518E)). LCSC: Ron 6,2 Ом, $1,31 (1+), $0,82 (100+), 4782 шт ([LCSC](https://www.lcsc.com/product-detail/analog-switches-multiplexers_texas-instruments-ts3a27518epwr_C443721.html)).
- **TXS02612**: альтернатива со встроенным сдвигом уровней, 6 каналов SPDT, до 120 Мбит/с, каждый порт 1,1–3,6 В, ток потребления до 0,036 мА ([TI](https://www.ti.com/product/TXS02612)). Цену на LCSC не нашёл.

Подводные камни:
1. **После работы с мостом в режиме UHS-I (1,8 В) карту обязательно обесточить**: классический ESP32 работает только на 3,3 В. Нужен ключ питания карты, как у Tangara (`kSdPowerEnable`).
2. **Правильный порядок переключения**: отмонтировать FatFs → SEL на мост → поднять CD на мосту. ПК видит «вставленную карту». Обратно: по пропаданию VBUS или по кнопке «Готово» после безопасного извлечения на ПК → опустить CD → SEL на ESP32 → цикл питания карты → смонтировать → инкрементальный пересчёт медиатеки.
3. **Мукс добавляет около 21,5 пФ.** На 40 МГц это некритично. Для SDR104 моста не гарантировано: закладывать SDR50/HS и мерить.
4. **Порт USB у классического ESP32 один, и он занят мостом.** Прошивку лучше обновлять файлом `firmware.bin` с карты через штатный OTA API, а для разработки вывести пады UART (TX/RX/EN/IO0). Если нужен ещё и USB-UART на том же порту, придётся ставить хаб. CH340C стоит $0,37–0,61 ([LCSC](https://www.lcsc.com/product-detail/C84681.html)), цену хаба не проверял.
5. **GPIO12 (D2)**: для модуля WROVER-E с флешем на 3,3 В прожечь eFuse напряжения флеша, и на GPIO2 нужна перемычка для прошивки ([doc](https://docs.espressif.com/projects/esp-idf/en/latest/esp32/api-reference/peripherals/sd_pullup_requirements.html)).
6. **eMMC и microSD одновременно на классическом ESP32 на полной скорости не поставить**: SDMMC-слот по сути один (Slot 1). Второй носитель пойдёт либо на SPI, либо через второй мукс. Это ещё один довод против eMMC в v1.

## 8. Медиатека на 10–50 тыс. треков

### 8.1 Объёмы (расчёт, трек 4 мин)

| Формат | Трек | 10 000 треков | 50 000 треков |
|---|---|---|---|
| MP3 320 | около 9,6 МБ | около 96 ГБ | около 480 ГБ |
| FLAC 16/44,1 | около 27 МБ (оценка) | около 270 ГБ | около 1,35 ТБ |
| FLAC 24/96 | около 83 МБ (оценка) | около 830 ГБ | около 4,1 ТБ (больше SDXC 2 ТБ) |

### 8.2 Опыт других проектов

- **Tangara**: LevelDB, в которой индексы заранее рассчитаны. Падает на 13 657, 18 298, 32 000 и 41 000 файлах. Причина: длинные поля тегов дают ключи больше 10 КБ, при компакции не хватает памяти (`Mem alloc fail. size 0x0000f001`). Не исправлено в 2.0.0–2.1.0, последние жалобы в марте 2026 ([#413](https://codeberg.org/cool-tech-zone/tangara-fw/issues/413)). Теги читает через libtags; обложки парсер не обрабатывает ([tag_parser.cpp](https://codeberg.org/cool-tech-zone/tangara-fw/raw/branch/main/src/tangara/database/tag_parser.cpp)). Пользователи просят «проиграть всю папку» ([#124](https://codeberg.org/cool-tech-zone/tangara-fw/issues/124)).
- **Rockbox**: первый скан идёт в фоне и «may take quite a while» ([manual tagcache](https://github.com/mguentner/rockbox/blob/master/manual/rockbox_interface/tagcache.tex)). Есть сторонний генератор базы на ПК, чтобы не сканировать на плеере ([csetera/rockboxtagcache](https://github.com/csetera/rockboxtagcache)).
- **SQLite на ESP32** (порт siara-cc, Apache 2.0): работает с SD по SDMMC, но медленный на больших данных. Около 700 мс на запрос по индексу в таблице из 10 млн строк, блокировок нет ([repo](https://github.com/siara-cc/esp32_arduino_sqlite3_lib)).

### 8.3 Предлагаемая архитектура индекса

- Хранить на самой карте в скрытой папке `/.dap/db/v1/`. База привязана к карте, при смене карты переносить ничего не нужно, а при несовпадении версии схемы база просто пересобирается.
- Файлы неизменяемые, сборка через временный каталог и атомарный `rename`:
  - `tracks.bin`: записи фиксированного размера около 48 Б: смещения строк, длительность, частота, разрядность, формат, размер, mtime, id обложки;
  - `strings.bin`: пул строк без дублей;
  - `idx_album.bin`, `idx_artist.bin`, `idx_title.bin`, `idx_genre.bin`: отсортированные массивы uint32 по 200 КБ на индекс при 50 тыс. треков.
  - Оценка объёма на 50 тыс. треков: 10–15 МБ.
- Сортировка внешняя, слиянием кусков в PSRAM. Ключи тегов обрезать, скажем, до 256 Б. Этим мы обходим ошибку Tangara.
- Скан в два прохода:
  1. обход каталогов (`f_readdir`), сбор (путь, размер, mtime); это быстро, теги не читаются;
  2. теги парсятся только у новых и изменённых файлов, в фоне, воспроизведение не прерывается, прогресс виден в UI.
- Оценка первого полного скана на классическом ESP32: 10–40 мс на файл, то есть 10 тыс. треков за 2–7 мин, 50 тыс. за 8–35 мин. Это моя оценка, цифру нужно получить на прототипе. Повторный скан после докидывания альбома займёт секунды.
- **FAT не сортирует каталоги, поиск имени линейный.** Папка с 5000 файлов замедлит каждый `f_open`. Рекомендовать раскладку Исполнитель/Альбом.
- **Индексатор на ПК** (скрипт на Python, кроссплатформенный): пока карта подключена по USB, он строит ту же базу и кеш обложек за минуты. Это решает проблему 50 тыс. треков полностью.
- **Теги**: libtags под MIT. Поддерживает ID3v2.4, Ogg/Vorbis, FLAC, m4a, Opus, WAV, трекерные форматы и ReplayGain ([README](https://codeberg.org/cool-tech-zone/tangara-fw/raw/branch/main/lib/libtags/README.md)). Для обложки отдаёт тип `Timage` со смещением и размером картинки внутри файла ([tags.h](https://codeberg.org/cool-tech-zone/tangara-fw/raw/branch/main/lib/libtags/tags.h)).
- **Обложки**: берутся из тега или из `cover.jpg`/`folder.jpg` в папке. Декодер:
  - esp_new_jpeg (ESP32/S3/S31/P4): на S3 даёт 66 fps на 320×240 и 3,78 fps на 1080p, 10 КБ DRAM ([registry](https://components.espressif.com/components/espressif/esp_new_jpeg));
  - или TJpgDec: масштаб 1/2, 1/4, 1/8, рабочая область 3,5 КБ ([elm-chan](http://elm-chan.org/fsw/tjpgd/)).
  - Оба декодера понимают **только baseline JPEG**. Прогрессивный JPEG должен переконвертировать индексатор на ПК, иначе показывается заглушка.
  - Кеш: готовые RGB565 по альбомам в `/.dap/covers/`. Миниатюра 96×96 занимает 18 КБ, на 4000 альбомов около 72 МБ; полноэкранная 240×240 занимает 115 КБ, на 4000 альбомов около 460 МБ (расчёт).
- Режимы просмотра: «База» (исполнитель/альбом/жанр/год) и «Папки» (работает сразу, без скана), плейлисты M3U/M3U8.

## 9. Рекомендованная архитектура памяти и цена

### Вариант A: классический ESP32-WROVER-E (если остаётесь на нём ради A2DP)

| Узел | Деталь | Цена |
|---|---|---|
| Слот | TF-01A push-push | $0,10–0,18 |
| Мост USB→SD | GL823K-HCY04 | $0,23–0,46 |
| Мукс шины SD | TS3A27518EPWR | $0,65–1,31 |
| Ключ питания карты | любой load switch на 3,3 В, около 0,5 А | оценка $0,1–0,3 (не проверял) |
| Кварц для моста (если нужен), обвязка | | оценка $0,1–0,3 |
| **Итого** | | **около $1,2–2,6** |

Что получаем:
- Карта по SDMMC 4-bit 40 МГц, около 3+ МБ/с через FatFs. Хватает на всё до DSD128, DSD256 проверить.
- ПК видит карту как USB 2.0 флешку: 64 ГБ примерно за 30–55 мин (оценка).
- Wi-Fi остаётся для мелких загрузок, карту по-прежнему можно вынуть.

### Вариант B: ESP32-S31 (если команда выберет его ради LE Audio и USB HS)

- microSD на Slot 0 в режиме UHS-I (по докам IDF SDR50/SDR104, IO на 1,8 В через внутренний LDO).
- USB HS MSC и MTP через TinyUSB, без моста.
- BOM узла около $0,3–0,6.
- Скорость по MSC для S31 не замерена. Ориентир по P4: 4,5–6 МБ/с, то есть 64 ГБ примерно за 3–4 ч. Это медленнее варианта A. Если нужна скорость, можно добавить GL823K через USB-хаб.
- Место под eMMC на Slot 1 (4-bit, 8–16 ГБ) по желанию: +$21–28.

### Вариант «Pro» с eMMC (любой чип, когда подешевеет)

- 8 ГБ: +$20,96 (KLM8G1GETF-B041), 32 ГБ: +$39,63, 64 ГБ: +$63–77, плюс сборка BGA с рентгеном на JLCPCB.
- На классическом ESP32 eMMC займёт единственный SDMMC-слот, microSD уйдёт на SPI (около 1 МБ/с). Поэтому не рекомендую.

## 10. Конкретные преимущества перед Tangara по хранению

1. **SDMMC 4-bit вместо SPI.** По замерам drorgl в 2–3 раза быстрее при блоке 4 КБ (1,55 против 0,80 МБ/с через FatFs; 3,43 против 1,18 МБ/с raw), отсюда запас под 24/192 и DSD.
2. **Копирование с ПК на скорости USB 2.0 HS через мост за полдоллара.** У Tangara SAMD21 на USB FS, и они сами советуют внешний картридер.
3. **Медиатека, которая не падает на 50 тыс. треков**, плюс индексатор на ПК и мгновенный режим «Папки».
4. **Обложки с кешем** (у Tangara парсер обложки не читает).
5. **Обновление прошивки файлом с карты**, без драйверов и программаторов.
6. **Честная позиция по лицензиям**: FAT32 по умолчанию, форматирование карты с самого плеера, exFAT опцией сборки.

## 11. Что проверить на прототипе

- Скорость SDMMC 4-bit на ESP32 при raw-чтении 64–128 КБ и через FatFs с кластером 64 КБ. Достаточно ли для DSD256.
- Работает ли GL823K через TS3A27518E, какая реальная скорость в МБ/с, поведение CD и «безопасного извлечения» в Windows, macOS и Linux.
- Время полного скана 10 тыс. треков на устройстве.
- Ток карты в простое и при чтении; выгодно ли отключать питание карты между заполнениями буфера.


## RECOMMENDATIONS
- Основной носитель — microSD (SDXC до 2 ТБ) в слоте push-push TF-01A ($0,10–0,18), подключать строго по SDMMC 4-bit, не по SPI, как у Tangara.
- Встроенную eMMC в v1 не ставить: в 2026 году это $21 за 8 ГБ и $40–77 за 32–64 ГБ плюс BGA-сборка с рентгеном. Оставить DNP-посадочное место или вариант «Pro» и вернуться к вопросу, когда цены NAND упадут (TrendForce не ждёт облегчения до 2027 года).
- SD NAND для музыки не использовать: максимум 8 ГБ, $52–69, нет на складе.
- Если основной чип классический ESP32: USB-C → GL823K (питание только от VBUS) → TS3A27518E → microSD, плюс ключ питания карты и CD моста под управлением GPIO. Узел стоит около $1,2–2,6, копирование около 20–35 МБ/с (оценка).
- Если основной чип ESP32-S31 или P4: штатный USB HS MSC на TinyUSB с FIFO не меньше 32 КБ и многоблочными операциями; MTP включить опцией, чтобы можно было копировать, не останавливая плеер.
- Обязательно цикл питания карты при возврате от моста к ESP32 (после UHS-I 1,8 В) и строгий порядок: отмонтировать → переключить мукс → поднять CD моста.
- Обновление прошивки файлом firmware.bin с карты плюс пады UART для разработчиков; USB-UART-мост на основном порту не ставить.
- ФС: FAT32 по умолчанию, в меню пункт «Форматировать карту в FAT32 (кластер 64 КБ)»; exFAT флагом сборки, выключенным в официальных бинарниках, особенно если будут продажи готовых устройств или китов.
- В FatFs включить LFN, UTF-8 API и FASTSEEK (как у Tangara); читать аудио крупными непрерывными блоками по 64–128 КБ в буфер PSRAM.
- Медиатеку делать на своих неизменяемых сортированных файлах в /.dap/db на карте: скан в два прохода (сначала обход каталогов, потом теги только новых файлов), обрезка длинных тегов, атомарная замена. LevelDB не брать.
- Выпустить кроссплатформенный индексатор на ПК (Python): строит базу и кеш обложек RGB565 и перекодирует прогрессивный JPEG в baseline.
- Теги читать через libtags (MIT), обложки брать по смещению Timage или из cover.jpg/folder.jpg; декодировать esp_new_jpeg или TJpgDec, кешировать миниатюры.
- Дать режим «Папки», который работает без сканирования, и плейлисты M3U/M3U8; советовать пользователям раскладку Исполнитель/Альбом, потому что поиск в каталогах FAT линейный.
- Wi-Fi-загрузку (HTTP/WebDAV) сделать отдельным режимом для докидывания нескольких альбомов, не для заливки всей библиотеки.
- Слот карты сделать доступным снаружи корпуса: картридер ПК остаётся самым быстрым способом залить всю библиотеку.

## OPEN QUESTIONS
- Какую реальную скорость дают GL823K через TS3A27518E с разными картами в Windows, macOS и Linux, и нужен ли GL823K внешний кварц (даташит с LCSC не открылся)?
- Хватает ли классическому ESP32 через SDMMC 4-bit для DSD256 (2,82 МБ/с) при raw-чтении 64–128 КБ и кластере 64 КБ, или DSD256 оставлять только для S31/P4?
- Какую скорость USB MSC даёт ESP32-S31 на TinyUSB 0.21 (замеров нет), и есть ли у S31 на уровне чипа 8-bit eMMC (доки IDF и даташит модуля расходятся)?
- Работает ли UHS-I SDR50/SDR104 на ESP32-S31 стабильно (у P4 SDR104 нестабилен и закрыт как Won't Do)?
- Какой главный SoC выберет проект: классический ESP32 ради A2DP, S31 ради USB HS и LE Audio или P4 с радио-компаньоном? От этого зависит схема переноса файлов.
- Как юридически обойтись с exFAT при продаже китов или готовых плееров, и истекли ли патенты VFAT на длинные имена (не проверено)?
- Сколько реально занимает на устройстве полный скан 10 и 50 тыс. треков, и какой ток потребляет карта в простое и при чтении; выгодно ли отключать питание карты между заполнениями буфера?
- Какова скорость MTP на TinyUSB и как ведёт себя esp_tinyusb MTP с вложенными каталогами на FAT32 (пример для S3 работает только на LittleFS и каталоги не протестированы)?
- Какие у GL823K и GL3224 требования к разводке и сколько стоят USB-хаб (например CH334) и ключ питания карты на LCSC (не проверял)?