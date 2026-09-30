# Питание и время работы от аккумулятора

# Питание и время работы от аккумулятора: open-source DAP на ESP32

Дата исследования: 30.09.2026. Цены: JLCPCB/LCSC (API каталога JLCPCB, 1 шт. / 100 шт., на 30.09.2026) и розница, где указано. Всё, что посчитано мной, помечено «расчёт»; всё, что не подтверждено первоисточником, помечено «оценка».

## Коротко

1. Главные потребители при проводном прослушивании: ЦАП с усилителем и сам ESP32. Связка PCM5102A + OPA1622 съедает около 135 мВт. CS43131 (ЦАП и усилитель на наушники в одном корпусе) расходует 26–40 мВт. Одна эта замена экономит около 28 мА от аккумулятора (расчёт).
2. ESP-IDF не пускает чип в light sleep, пока включён канал I2S: драйвер держит PM-блокировку ([ESP-IDF I2S](https://docs.espressif.com/projects/esp-idf/en/stable/esp32/api-reference/peripherals/i2s.html)). Нижняя граница потребления при воспроизведении задаётся активным режимом ESP32 на минимальной частоте: 20–31 мА на 80 МГц ([даташит ESP32 v5.3](https://documentation.espressif.com/esp32_datasheet_en.html)).
3. Bluetooth дорогой: по замерам Espressif ESP32 в режиме A2DP «Play Music» тянет в среднем 101–103 мА ([ESP-FAQ](https://docs.espressif.com/projects/esp-faq/en/latest/software-framework/bt/br-edr.html)). Время работы по BT будет примерно в 2,5 раза меньше, чем по проводу.
4. Реалистичная цель на аккумуляторе 3000–3500 мА·ч: больше 40 ч по проводу (FLAC 16/44, экран выключен), больше 30 ч в hi-res 24/96, больше 20 ч по Bluetooth SBC. Это примерно вдвое больше Tangara (2200 мА·ч, около 120 мА, больше 20 ч) и на уровне Sony NW-A306 (36 ч по проводу, 21 ч SBC). Цифры расчётные, их нужно проверить на стенде.
5. Питание: зарядник с power path и настраиваемым напряжением заряда (BQ25620, $2.90), fuel gauge MAX17048 ($2.17), buck-boost на 3,3 В (TPS63802, $1.00). Вся подсистема стоит около $10–12 без аккумулятора. TP4056 и IP5306 не подходят, причины ниже.
6. Готовые устройства с литиевым аккумулятором внутри из Вьетнама в Россию почтой не отправить: по списку UPU на 1 июля 2026 ни VNPost, ни Почта России не допущены к приёму таких отправлений в международную авиапочту. Наборы нужно отправлять без аккумулятора.

---

## 1. Реальное потребление компонентов

### 1.1 Процессор: ESP32, ESP32-S3, ESP32-P4 (радио выключено)

**ESP32 (классический), [даташит v5.3](https://documentation.espressif.com/esp32_datasheet_en.html), 3,3 В, 25 °C, modem-sleep (CPU работает, радио выключено):**

| Режим | Двухъядерный чип | Одноядерный |
|---|---|---|
| 240 МГц | 30–68 мА | – |
| 160 МГц | 27–44 мА | 27–34 мА |
| 80 МГц | 20–31 мА | 20–25 мА |
| Light-sleep | 0,8 мА | |
| Deep-sleep, работает ULP | 150 мкА | |
| Deep-sleep, RTC-таймер и RTC-память | 10 мкА | |
| Hibernation | 5 мкА | |
| Power off (CHIP_PU = 0) | 1 мкА | |

Замер на плате DOIT DevKit v1 (с LDO и USB-UART на плате, питание 5 В, Wi-Fi выключен) дал: 240 МГц 66,8 мА, 160 МГц 45,9 мА, 80 МГц 33,2 мА, 40 МГц 19,9 мА, 20 МГц 15,4 мА, 10 МГц 13,2 мА ([Mischianti](https://mischianti.org/esp32-practical-power-saving-manage-wifi-and-cpu-1/)). Переход с 80 на 40 МГц экономит около 13 мА, если его удастся использовать при воспроизведении (см. раздел 5).

PSRAM: ESP32 напрямую отображает только 4 МиБ внешней PSRAM, к остальному доступ через Himem API с переключением банков ([ESP-IDF Himem](https://docs.espressif.com/projects/esp-idf/en/stable/esp32/api-reference/system/himem.html)). Потребление самой PSRAM в активном режиме в первоисточнике я не нашёл. Для расчёта беру 2 мА в среднем (оценка).

**ESP32-S3, [даташит v2.2](https://documentation.espressif.com/esp32-s3_datasheet_en.pdf), modem-sleep. Typ1: все тактирования периферии выключены. Typ2: все включены.**

| Частота | WAITI (оба ядра простаивают) | Оба ядра, 32-бит доступ | Оба ядра, 128-бит доступ |
|---|---|---|---|
| 40 МГц | 13,2 / 18,8 мА | 18,7 / 24,4 мА | 23,0 / 28,8 мА |
| 80 МГц | 22,0 / 36,1 мА | 33,1 / 47,3 мА | 41,8 / 56,3 мА |
| 160 МГц | 27,6 / 42,3 мА | 49,6 / 64,1 мА | 66,7 / 81,1 мА |
| 240 МГц | 32,9 / 47,6 мА | 66,2 / 81,3 мА | 91,7 / 107,9 мА |

Light-sleep S3: 240 мкА, плюс 140 мкА на 8 МБ octal PSRAM 3,3 В. Deep-sleep: 7–8 мкА. По потреблению S3 не выигрывает у классического ESP32, а BR/EDR (A2DP) у него нет.

**ESP32-P4.** Актуальная ревизия чипа v3.x описана в [даташите pre-release v0.7](https://documentation.espressif.com/esp32-p4_datasheet_en.pdf). В [даташите ревизии v1.3](https://documentation.espressif.com/esp32-p4-chip-revision-v1.3_datasheet_en.pdf) ESP32-P4NRW16/NRW32 помечены как End of life, им на замену пришли P4NRW16X/NRW32X.

| Частота (v3.x) | WAITI | Одно ядро CoreMark | Оба ядра, 32-бит доступ |
|---|---|---|---|
| 40 МГц | 15 / 30 мА | 19 / 37 мА | 22 / 39 мА |
| 100 МГц | 17 / 40 мА | 29 / 55 мА | 36 / 63 мА |
| 200 МГц | 21 / 54 мА | 43 / 86 мА | 58 / 100 мА |
| 400 МГц | 23 / 56 мА | 66 / 110 мА | 97 / 150 мА |

Light-sleep P4: 0,075–0,8 мА, deep-sleep 12 мкА. Своего радио у P4 нет. Для A2DP нужен второй чип с BR/EDR (классический ESP32), а это ещё десятки мА во время работы по BT (оценка).

### 1.2 Радио

| Режим | ESP32 ([даташит](https://documentation.espressif.com/esp32_datasheet_en.html)) | ESP32-S3 ([даташит](https://documentation.espressif.com/esp32-s3_datasheet_en.pdf)) |
|---|---|---|
| Wi-Fi TX | 240 мА (11b, +19,5 дБм); 190 мА (11g); 180 мА (11n MCS7) | пик 340 мА (11b, 21 дБм) |
| Wi-Fi RX | 95–100 мА | 88–91 мА |
| BT/BLE TX 0 дБм | 130 мА | 176 мА (BLE 0 дБм, пик) |
| BT/BLE RX | 95–100 мА | 93 мА |

**A2DP на ESP32, замеры Espressif** ([ESP-FAQ, Classic Bluetooth](https://docs.espressif.com/projects/esp-faq/en/latest/software-framework/bt/br-edr.html), CPU 160 МГц, двухъядерный):

| Режим | DFS и light sleep выключены (средн.) | DFS и light sleep включены (средн.) |
|---|---|---|
| Соединение в sniff (интервал 33,75 мс) | 42,5 мА | 19,7 мА |
| Play Music | 103,0 мА (пик 192,6) | 101,3 мА (пик 219,4) |

Роль (source или sink), напряжение и плата в FAQ не указаны. Для сценария «плеер передаёт на наушники» беру около 100 мА как ориентир. Два вывода: при стриминге DFS почти ничего не даёт, всё съедает радио; подключённый, но молчащий BT стоит 20–42 мА, поэтому в проводном режиме его нужно выключать целиком.

Нагрузка кодеков на CPU по [esp_audio_codec v2.6.2](https://components.espressif.com/components/espressif/esp_audio_codec), платформа ESP32-S3R8, частота в документации не указана: декодер FLAC 44,1 кГц стерео 8,0 %, MP3 8,17 %, AAC 6,75 %, Opus 5,86 %, кодер SBC 48 кГц 9,55 %. Если это 240 МГц, FLAC 16/44 занимает около 20 МГц процессорного времени, и 80 МГц хватает с запасом (оценка; для ядра LX6 классического ESP32 надо проверить).

### 1.3 ЦАП и усилители

| Микросхема | Потребление по даташиту | Условия | Цена JLC/LCSC (1 шт.) |
|---|---|---|---|
| [PCM5102A](https://www.ti.com/lit/ds/symlink/pcm5102a.pdf) | 99 мВт (макс. 148,5); 60 мВт на нулевых данных; 2 мВт power-down | DVDD = AVDD = 3,3 В, 48 кГц, 1 кГц −1 dBFS; при 96 кГц 102 мВт | [$1.44, C107671](https://www.lcsc.com/product-detail/adcs-dacs-special-purpose_texas-instruments-pcm5102apwr_C107671.html) |
| [WM8523](https://statics.cirrus.com/pubs/proDatasheet/WM8523_v4.3.pdf) (стоит в Tangara) | 10,8 мА (≈36 мВт) при 48 кГц; 14,0 мА (≈46 мВт) при 96 кГц; standby 2,4 мА; без тактирования 1,9 мА | 3,3 В, без сигнала | [$1.59, C1520785](https://www.lcsc.com/product-detail/adcs-dacs-special-purpose_cirrus-logic-wm8523gedt_C1520785.html), нет в наличии |
| [CS43131](https://statics.cirrus.com/pubs/proDatasheet/CS43131_DS1155F2.pdf) (ЦАП и усилитель на наушники) | 26,1 мВт в воспроизведении без сигнала; 40,2 мВт при 0,1 мВт на канал в 32 Ом; standby 0,58 мВт; off 11 мкВт | VA = VD = VL = VCP = 1,8 В, VP = 3,6 В, 44,1 кГц | $5.56, C965907 (49 шт.) |
| [ES9038Q2M](https://www.esstech.com/wp-content/uploads/2022/09/ES9038Q2M-Datasheet-v1.4.pdf) | 40 мВт (DVCC 1,8 В), 53 мВт (DVCC 3,3 В); standby 1,3 / 5 мВт | выход без нагрузки; нужны I/V-каскад и усилитель | [$4.87, C2682306](https://www.lcsc.com/product-detail/digital-to-analog-converters-dac_ess-tech-es9038q2m_C2682306.html), нет в наличии |
| [ES9039Q2M](https://www.esstech.com/wp-content/uploads/2026/05/ES9039Q2M_Datasheet_v0.2.3.pdf) (v0.2.3, май 2026) | 54 мВт (slave), 64–78 мВт (master); 15–34 мВт на нулях с automute | аналоговые шины 3,3 В, DVDD 1,2 В; нужны I/V-каскад и усилитель | на JLC только позиции без цены и без наличия |
| [OPA1622](https://www.ti.com/lit/ds/symlink/opa1622.pdf) | Iq 2,6 мА на канал (макс. 3,3); выключение 5 мкА | питание 4–36 В | [$3.01, C2876559](https://www.lcsc.com/product-detail/audio-amplifiers_texas-instruments-opa1622idrcr_C2876559.html) |
| [INA1620](https://www.ti.com/lit/ds/symlink/ina1620.pdf) (стоит в Tangara) | Iq 2,6 мА на канал; выключение меньше 5 мкА | 4–36 В; пример в даташите 150 мВт в 32 Ом при ±5 В | [$9.67, C2058735](https://www.lcsc.com/product-detail/audio-amplifiers_texas-instruments-ina1620rtwr_C2058735.html) |
| [TPA6132A2](https://www.ti.com/lit/ds/symlink/tpa6132a2.pdf) | 2,1 мА всего; выключение меньше 1 мкА | 2,3–5,5 В, 25 мВт в 16 Ом, DirectPath | [$2.03, C69901](https://www.lcsc.com/product-detail/audio-amplifiers_texas-instruments-tpa6132a2rter_C69901.html) |
| [LM27762](https://www.ti.com/lit/ds/symlink/lm27762.pdf) (±шины для ОУ) | Iq 390 мкА, выключение 0,5 мкА | вход 2,7–5,5 В, до ±250 мА; +шина через LDO от входа, поэтому от Li-ion без буста реально около ±3,3 В | [$1.01, C473398](https://www.lcsc.com/product-detail/charge-pumps_texas-instruments-lm27762dssr_C473398.html) |

Что из этого следует:
- Два канала OPA1622 или INA1620 только на токе покоя берут 5,2 мА. При ±3,3 В это 34 мВт, при ±5 В 52 мВт (расчёт). Плюс потери преобразователя и ток в нагрузку. На IEM при 0,1–0,5 мВт на канал усилитель класса AB дополнительно тратит около 5–15 мВт (оценка).
- PCM5102A с отдельным ОУ: около 85 + 50 = 135 мВт. CS43131 делает то же самое за 26–40 мВт (расчёт по даташитам). На шины CS43131 хватает одного понижающего на 1,8 В, VP допускает 3,0–5,25 В и берётся прямо с аккумулятора ([CS43131, табл. 3-2](https://statics.cirrus.com/pubs/proDatasheet/CS43131_DS1155F2.pdf)).
- ES9038Q2M и ES9039Q2M сами по себе экономны (40–54 мВт), но с I/V-каскадом и усилителем схема получается прожорливее CS43131. На JLC их нет в наличии.

### 1.4 Экраны

| Экран | Потребление | Цена |
|---|---|---|
| IPS 2", 240×320, ST7789V ([модуль Waveshare](https://www.waveshare.com/wiki/2inch_LCD_Module)) | до 46 мА при 3,3 В (около 150 мВт, основную часть берёт подсветка); при яркости 30–40 % через ШИМ примерно 15–20 мА (оценка) | [$10.99, Waveshare](https://www.waveshare.com/2inch-lcd-module.htm) |
| Sharp Memory LCD LS027B7DH01, 2,7", 400×240, монохромный, отражающий | 50 мкВт статика, меньше 175 мкВт при обновлении ([брошюра Sharp](https://media.digikey.com/pdf/Data%20Sheets/Sharp%20PDFs/LS027B7DH01A_Web.pdf)) | [$18.14, LS027B7DH01A C17247735](https://www.lcsc.com/product-detail/lcd-screen_sharp-microelectronics-ls027b7dh01a_C17247735.html) |
| Sharp 1,26" 144×168 / 1,28" 128×128 | около 60 мкВт ([каталог Sharp Memory LCD](https://datasheet.octopart.com/LS012B7DD01-Sharp-Microelectronics-datasheet-48315482.pdf)) | LS013B7DH05: $7.40, нет в наличии |
| Tangara | 1,8", 160×128, ST7735, подсветка на ШИМ с GPIO32 ([архив cooltech.zone](https://web.archive.org/web/2025/https://cooltech.zone/tangara/docs/electronic-design/)) | – |

IPS с включённой подсветкой по потреблению сравним с ESP32 и ЦАПом вместе взятыми. Memory LCD даёт «всегда включённый» экран примерно за 0,01–0,05 мА, но в темноте без фронтальной подсветки его не видно.

### 1.5 Накопители

| Носитель | Простой | Чтение/запись | Источник |
|---|---|---|---|
| microSD, 9 карт | 91 мкА (Samsung Pro Endurance) … 747 мкА (SanDisk Edge); SanDisk Ultra 16 ГБ 250 мкА | запись 512 Б: 21–54 мА | [WUSTL Neurotech Hub](https://neurotechhub.wustl.edu/micro-sd-card-low-power-showdown-part-ii/) |
| microSD, SPI-режим | SanDisk Ultra около 1,25 мА, Verbatim 1,45 мА, Delkin Industrial 0,15 мА | в среднем 20–25 мА; в UHS-I пики 150–300 мА, в среднем 40–80 мА | [Gough's Tech Zone](https://goughlui.com/2021/02/27/experiment-microsd-card-power-consumption-spi-performance/) |
| eMMC Kingston EMMC16G-MW28 | standby 0,08 мА | чтение 132 мА (VCCQ) + 64 мА (VCC) в режиме HS400 | [даташит Kingston](https://mm.digikey.com/Volume0/opasdata/d220001/medias/docus/8856/EMMC16G-MW28-04B10.pdf) |

Ток простоя у разных карт отличается в 5–15 раз. Если давать карте работать короткими пачками и отключать ей питание ключом (в Tangara для этого есть линия «SD card power» на расширителе PCA8575), в среднем она будет брать меньше 1 мА. По энергии eMMC не выигрывает: ESP32 не разгонит её до HS400, а 8 ГБ стоят от [$5.5 (Zetta, нет в наличии)](https://www.lcsc.com/product-detail/emmc_zetta-zdemmc08ga_C3029818.html) до [$22 (Samsung KLM8G1GETF)](https://www.lcsc.com/product-detail/emmc_samsung-klm8g1getf-b041_C499918.html).

---

## 2. Бюджет мощности и часы работы

### 2.1 Допущения (расчёт)

- Среднее напряжение аккумулятора 3,7 В. КПД преобразователей 90 % (в даташите [TPS63802](https://www.ti.com/lit/ds/symlink/tps63802.pdf) при отсутствии графика предлагают брать 0,9). Используемая ёмкость 95 % при buck-boost до 3,0 В (оценка).
- Конфигурация A («бюджет»): ESP32 + PCM5102A + OPA1622 на ±3,3 В (LM27762).
- Конфигурация B («эффективная»): ESP32 + CS43131 + понижающий на 1,8 В.
- ESP32 на 80 МГц: 25 мА (середина диапазона 20–31). На 160 МГц для 24/96: 35 мА. При BT: 101 мА (ESP-FAQ). PSRAM 2 мА, SD в среднем 1 мА (оценки).

### 2.2 Разбивка: проводные наушники, экран выключен, FLAC 16/44

| Потребитель | A: PCM5102A + OPA1622, мВт | B: CS43131, мВт | Основание |
|---|---|---|---|
| ESP32, 80 МГц, радио выключено | 82 | 82 | 25 мА × 3,3 В, даташит |
| PSRAM | 7 | 7 | оценка |
| microSD (пачки чтения и простой) | 3 | 3 | оценка по замерам |
| ЦАП | 85 | – | между 60 (нули) и 99 (−1 dBFS) |
| Усилитель (ток покоя, ±шины, сигнал) | 50 | – | 34 мВт покоя + потери + сигнал, оценка |
| CS43131 (ЦАП и усилитель) | – | 40 | даташит, 0,1 мВт на канал |
| Экран в SLPIN, fuel gauge, зарядник, Iq | около 1 | около 1 | оценка |
| **Итого на шинах** | **227** | **132** | |
| **От аккумулятора (КПД 90 %)** | **252 мВт ≈ 68 мА** | **147 мВт ≈ 40 мА** | расчёт |

Если с тактированием I2S от APLL CPU удастся держать на 40 МГц (раздел 5.2), конфигурация B опускается примерно до 111 мВт, то есть около 30 мА (расчёт, требует проверки).

### 2.3 Часы по сценариям (расчёт, без запаса)

| Сценарий | Ток | 2000 мА·ч | 2500 мА·ч | 3000 мА·ч | 3500 мА·ч (18650) | 5000 мА·ч |
|---|---|---|---|---|---|---|
| A: провод, экран выкл, 16/44 | 68 мА | 28 ч | 35 ч | 42 ч | 49 ч | 70 ч |
| A: провод, 24/96 (CPU 160 МГц) | 80 мА | 24 ч | 30 ч | 36 ч | 42 ч | 60 ч |
| A: провод, экран включён постоянно | 96 мА | 20 ч | 25 ч | 30 ч | 35 ч | 49 ч |
| **B: провод, экран выкл, 16/44** | **40 мА** | **48 ч** | **60 ч** | **72 ч** | **84 ч** | **120 ч** |
| B: то же, CPU 40 МГц (если заработает) | 30 мА | 63 ч | 79 ч | 95 ч | 111 ч | 158 ч |
| B: провод, 24/96 | 52 мА | 37 ч | 46 ч | 55 ч | 64 ч | 91 ч |
| B: провод, экран включён постоянно (IPS 40 %, CPU 160 МГц) | 68 мА | 28 ч | 35 ч | 42 ч | 49 ч | 70 ч |
| A и B: Bluetooth SBC, ЦАП в standby | 103 мА | 18 ч | 23 ч | 28 ч | 32 ч | 46 ч |

Если экран горит 10 % времени, к конфигурации B добавляется около 3 мА в среднем (расчёт).

### 2.4 Сравнение с Tangara и коммерческими DAP

| Устройство | Аккумулятор | Заявлено | Средний ток (расчёт) | Цена |
|---|---|---|---|---|
| Tangara ([Crowd Supply](https://www.crowdsupply.com/cool-tech-zone/tangara)) | 2200 мА·ч | больше 20 ч; standby меньше 50 мкА. В другом источнике «4 мА standby, около 120 мА active» ([Electromaker](https://www.electromaker.io/blog/article/tangara-esp32-kit-a-retro-music-player-meets-modern-development)) | 110–120 мА | $249, на Crowd Supply «No Longer Available» |
| Sony NW-A306 ([Help Guide](https://helpguide.sony.net/dmp/1301/v1/en/contents/TP1000752530.html)) | не раскрыт | FLAC 16/44 36 ч; 24/96 32 ч; DSD 2,8 МГц 28 ч; SBC 21 ч; LDAC 11 ч | – | – |
| Shanling M0 Pro ([Shanling](https://en.shanling.com/article-IntroM0Pro.html)) | 650 мА·ч | до 14,5 ч | около 45 мА | $129 |
| HiBy R1 ([HiBy](https://store.hiby.com/products/hiby-r1)) | 1150 мА·ч | 15 ч; в тесте 61 % заряда ушло за 10 ч 20 мин ([AudioNotions](https://audionotions.com/hiby-r1-battery-charging-and-playback-test/)) | 68–77 мА | $69–85 |
| SnowSky Echo Mini ([FiiO-shop](https://fiio-shop.de/EN/FiiO-SnowSky-Echo-Mini/HL02577.3)) | 1100 мА·ч | до 15 ч | около 73 мА | €59.90 |
| FiiO JM21 4+64, Android ([FiiO](https://www.fiio.com/jm21)) | 3100 мА·ч | 16 ч SE, 12,5 ч BAL | около 194 мА | – |

Shanling M0 Pro на двух ES9219C держит около 45 мА, включая всё. Значит, 40–50 мА для конфигурации B реально достижимы. У Tangara ток примерно втрое выше: ЦАП и ОУ стоят раздельно, есть второй контроллер SAMD21, ESP32 работает без понижения частоты.

---

## 3. Аккумулятор

### 3.1 Варианты

| Вариант | Размер | Энергия | Цена | Замечания |
|---|---|---|---|---|
| Li-Po 103450, 2000 мА·ч | около 10 × 34 × 50 мм | 7,4 Вт·ч | [$7.95, ameriDroid](https://ameridroid.com/products/3-7v-lipo-rechargeablebattery) | плата защиты есть, NTC не указан, разъём JST 1,25 |
| Li-Po 2500 мА·ч, Adafruit | 50 × 60 × 7,3 мм, 50 г | около 10 Вт·ч | [$14.95](https://www.adafruit.com/product/328) | защита 4,2 В / около 2,8 В, заряд до 1,2 А (рекомендуется 0,5C), термистора нет |
| Li-ion 2000 мА·ч, SparkFun | 5,6 × 49,2 × 68,8 мм, 36 г | 7,4 Вт·ч | [$19.41](https://www.sparkfun.com/lithium-ion-battery-2ah.html) | защита есть |
| 18650 Samsung 35E, 3500 мА·ч | стандарт 18 × 65 мм, около 47–50 г (типично) | около 12,6 Вт·ч | [$5.99 (обычно $7.99)](https://www.18650batterystore.com/collections/18650-batteries) | незащищённая ячейка; Panasonic NCR18650GA 3450 мА·ч $6.99 |
| 2 × 18650, 4400 мА·ч | – | около 16 Вт·ч | [$19.95, Adafruit](https://www.adafruit.com/category/574) | толще и тяжелее |

Цены AliExpress и российских магазинов я не проверял: страницы с ними не открылись.

### 3.2 18650 или плоский Li-Po

- **18650.** Самые дешёвые мА·ч (около $1.7 за 1000 мА·ч), жёсткий корпус, продаются везде, пользователь сам меняет ячейку. Минусы: толщина 18 мм и больше, вес около 50 г, на плате нужна защита, много подделок. Толщина Tangara 0,87" (22 мм) по [Crowd Supply](https://www.crowdsupply.com/cool-tech-zone/tangara), так что при корпусе такой толщины 18650 помещается.
- **Li-Po.** Тонкий корпус, 3-проводные версии со встроенным NTC 10 кОм существуют ([пример LP103450A с NTC](https://li-polymer-battery.com/3-7v-rechargeable-li-polymer-battery-lp103450a-2000mah-with-ntc-and-molex-connector/)). Минусы: дороже за мА·ч, может вздуться, нужный размер у разных продавцов разный, полярность разъёмов JST не стандартизирована (оценка по опыту сообщества).
- Рекомендация: корпус под 18650 (3000–3500 мА·ч) как основной вариант для сборки. Под тонкий корпус оставить альтернативу Li-Po 2000–2500 мА·ч с разъёмом JST PH 3-pin (B+, NTC, B−) ([S3B-PH-K-S, $0.037, C157929](https://www.lcsc.com/product-detail/wire-to-board-connector_jst-s3b-ph-k-s-lf-sn_C157929.html)).

### 3.3 Защита и NTC

- Незащищённой 18650 нужна защита на плате: [DW01A ($0.04, C351410)](https://www.lcsc.com/product-detail/battery-management_puolop-dw01a_C351410.html) + [FS8205A ($0.05, C2830320)](https://www.lcsc.com/product-detail/mosfets_tech-public-fs8205a_C2830320.html) или [TI BQ29700 ($0.66, C183096)](https://www.lcsc.com/product-detail/battery-management_texas-instruments-bq29700dser_C183096.html).
- NTC: BQ25620 рекомендует термистор 103AT-2 на 10 кОм, по умолчанию прекращает заряд около 0 °C, профиль JEITA настраивается ([BQ25620](https://www.ti.com/lit/ds/symlink/bq25620.pdf)). У батарей Adafruit термистора нет ([Adafruit 328](https://www.adafruit.com/product/328)). Если у аккумулятора нет своего NTC, термистор ставится на плату вплотную к ячейке.

### 3.4 Отправка аккумуляторов

- IATA 2026: с 1 января 2026 литий-ионные батареи, упакованные вместе с оборудованием (PI 966), разрешено перевозить только при заряде не больше 30 %. Для батарей внутри оборудования (PI 967) 30 % настоятельно рекомендуются, но пока не обязательны ([IATA Battery Guidance 2026](https://www.iata.org/contentassets/05e6d8742b0047259bf3a700bc9d42b9/lithium-battery-guidance-document.pdf)).
- UPU, список на 1 июля 2026: у Вьетнама (VNPost), России (Почта России), Беларуси, Казахстана, Кыргызстана и Узбекистана нет даты допуска к приёму оборудования с литиевыми батареями в международную авиапочту. У Армении допуск с 29.06.2026 ([UPU](https://www.upu.int/UPU/media/upu/files/postalSolutions/programmesAndServices/postalSupplyChain/Security/dangerousGoods/CaaApprovalForLithiumBatteriesWithProhibitedList1July2026.pdf)).
- Практический вывод: наборы и платы отправлять без аккумулятора, в README дать спецификацию ячейки (18650 3000–3500 мА·ч или Li-Po с конкретными размерами), чтобы её покупали на месте. Правила курьерских служб для опасных грузов (СДЭК и других) я не проверял.

---

## 4. Зарядка, power path, fuel gauge, USB-C

### 4.1 Зарядники

| Микросхема | Тип | Power path | Напряжение заряда | Ток утечки с аккумулятора | Цена JLC (1 / 100 шт.) |
|---|---|---|---|---|---|
| [BQ25620](https://www.ti.com/lit/ds/symlink/bq25620.pdf) | импульсный, I2C, до 3,5 А, вход 3,9–18 В | NVDC, BATFET 15 мОм | **3,50–4,80 В, шаг 10 мВ** | 1,5 мкА (только от аккумулятора), ship 0,15 мкА, shutdown 0,1 мкА | [$2.90 / $2.14, C6164243](https://www.lcsc.com/product-detail/battery-management_texas-instruments-bq25620rykr_C6164243.html), 403 шт. |
| [BQ25895](https://www.ti.com/lit/ds/symlink/bq25895.pdf) | импульсный, I2C, до 5 А, вход 3,9–14 В, OTG 5 В | NVDC, BATFET 11 мОм | 3,840–4,608 В, шаг 16 мВ | 32 мкА (BATFET включён), 12 мкА ship | [$2.08 / $1.34, C80200](https://www.lcsc.com/product-detail/battery-management_texas-instruments-bq25895rtwr_C80200.html) |
| [BQ24075](https://www.ti.com/lit/ds/symlink/bq24075.pdf) | линейный, автономный, до 1,5 А, защита входа до 28 В | DPPM, выход 5,5 В | фиксированное 4,2 В | 4,3 мкА (sleep), вход SYSOFF отключает аккумулятор | [$1.07 / $0.65, C15464](https://www.lcsc.com/product-detail/battery-management_texas-instruments-bq24075rgtr_C15464.html) |
| [MCP73831](https://ww1.microchip.com/downloads/aemDocuments/documents/APID/ProductDocuments/DataSheets/MCP73831-Family-Data-Sheet-DS20001984H.pdf) | линейный, 15–500 мА, SOT-23-5 | нет | фиксированное: 4,20 / 4,35 / 4,40 / 4,50 В | – | [$0.78, C424093](https://www.lcsc.com/product-detail/battery-management_microchip-tech-mcp73831t-2aci-ot_C424093.html) |
| [SGM41511](https://www.lcsc.com/product-detail/battery-management_sgmicro-sgm41511ytqf24g-tr_C699848.html) | импульсный I2C, китайский аналог | NVDC | даташит не проверял | – | $1.25 / $0.71 |
| TP4056 | линейный, 1 А | нет | 4,2 В | – | [$0.08–0.18, C725790/C16581](https://www.lcsc.com/product-detail/battery-management_umw-youtai-semiconductor-co-ltd-tp4056_C725790.html) |
| IP5306 | SoC для повербанков: зарядка + буст 5 В | – | 4,2 / 4,35 В | – | [$0.30, C181692](https://www.lcsc.com/product-detail/battery-management_injoinic-ip5306_C181692.html) |

### 4.2 Почему TP4056 и IP5306 хуже

- **TP4056.** Нет power path. Когда нагрузка висит прямо на аккумуляторе, зарядник не отличает ток нагрузки от тока заряда и может так и не завершить заряд по порогу C/10 ([Best Microcontroller Projects](https://www.best-microcontroller-projects.com/tp4056-page2.html)). Плеер же должен играть на зарядке. Линейный заряд током 1 А от 5 В рассеивает (5 − 3,7) × 1 = 1,3 Вт тепла, в начале заряда до 2 Вт (расчёт). Напряжение заряда фиксировано, щадящий режим не настроить.
- **IP5306.** Рассчитан на повербанки: при нагрузке меньше 45 мА дольше 32 с выключает выход. В версии с I2C это отключается битом в регистре 0x00 ([done.land](https://done.land/components/power/powersupplies/battery/chargers/charge-discharge/ip5306/)). Эффективный плеер как раз берёт 30–45 мА. К тому же выход только 5 В, и 3,3 В получается двойным преобразованием: 0,925 × 3,3 / 5 ≈ 61 %, если после него LDO (расчёт).

### 4.3 Fuel gauge

| Микросхема | Метод | Потребление | Шунт | Цена JLC |
|---|---|---|---|---|
| [MAX17048](https://cdn-learn.adafruit.com/assets/assets/000/114/607/original/MAX17048-MAX17049.pdf) | ModelGauge (по напряжению), выдаёт и скорость заряда/разряда | 23 мкА активно, 3 мкА hibernate | не нужен | [$2.17 / $1.58, C2682616](https://www.lcsc.com/product-detail/battery-management_analog-devices-inc-maxim-integrated-max17048g-t10_C2682616.html) |
| [BQ27220](https://www.ti.com/lit/ds/symlink/bq27220.pdf) | CEDV, кулонометр, SOH, время до разряда | 50 мкА NORMAL, 9 мкА SLEEP | 10 мОм | [$0.69 / $0.43, C528617](https://www.lcsc.com/product-detail/battery-management_texas-instruments-bq27220yzfr_C528617.html) (корпус DSBGA) |
| [BQ27441-G1](https://www.ti.com/lit/ds/symlink/bq27441-g1.pdf) | Impedance Track | – | 10 мОм | [$4.98, C473397](https://www.lcsc.com/product-detail/battery-management_texas-instruments-bq27441drzr-g1a_C473397.html), 2 шт. |
| MAX17055 / MAX17260 | ModelGauge m5 EZ | MAX17055: 7 мкА ([ADI](https://www.analog.com/media/en/technical-documentation/data-sheets/max17055.pdf)); даташит MAX17260 не открылся | нужен | MAX17055 $1.51 (BGA) / $3.33 (TDFN); MAX17260 $2.60–4.30 |
| CW2015 | по напряжению | даташит не проверял | не нужен | [$0.89, C881838](https://www.lcsc.com/product-detail/battery-management_cellwise-cw2015chbd_C881838.html) |

Рекомендация: MAX17048. Корпус DFN-8 2×2 мм, шунт не нужен, настройка минимальная. Если нужно честное «осталось N часов» и учёт износа, взять BQ27220 с шунтом 10 мОм (дешевле, но корпус BGA). Делитель на АЦП ESP32 не годится: показания пляшут от нагрузки и температуры.

### 4.4 Преобразователи

- 3,3 В: [TPS63802](https://www.ti.com/lit/ds/symlink/tps63802.pdf), buck-boost, вход 1,3–5,5 В, 2 А, Iq 11 мкА, в выключенном состоянии отключает нагрузку ([$1.00, C2845237](https://www.lcsc.com/product-detail/dc-dc-converters_texas-instruments-tps63802dlar_C2845237.html)). LDO с Li-ion даёт КПД 3,3 / Vbat: 79 % на 4,2 В, 89 % на 3,7 В, и перестаёт держать 3,3 В около 3,4 В, так что остаток ёмкости теряется (расчёт и оценка).
- 1,8 В для CS43131: [TPS62840](https://www.ti.com/lit/ds/symlink/tps62840.pdf), 750 мА, Iq 60 нА, режим 100 % ([$1.20 WCSP C2071139 / $3.69 SON C2071859](https://www.lcsc.com/product-detail/dc-dc-converters_texas-instruments-tps62840dlcr_C2071859.html)).
- Как в Tangara, стоит отключать питание аналоговой части и SD-карты ключами. У Tangara на расширителе PCA8575 есть линии «Analog power enable», «SD card power» и «Amplifier unmute» ([архив cooltech.zone](https://web.archive.org/web/2025/https://cooltech.zone/tangara/docs/electronic-design/)).

### 4.5 USB-C

Для питания 5 В от источника USB-C на каждом из выводов CC1 и CC2 нужен свой резистор Rd 5,1 кОм на землю ([TUSB320: Rd 5,1 кОм](https://www.ti.com/lit/ds/symlink/tusb320.pdf)). Разъём [HRO TYPE-C-31-M-12, $0.19, C165948](https://www.lcsc.com/product-detail/usb-connectors_korean-hroparts-elec-type-c-31-m-12_C165948.html). Без USB PD доступно до 5 В / 3 А. Для заряда 3500 мА·ч током 1,5–1,75 А (0,5C) этого хватает, заряд займёт около 2,5–3 ч (оценка).

### 4.6 Ограничение заряда («80 %»)

[Battery University BU-808](https://batteryuniversity.com/article/bu-808-how-to-prolong-lithium-based-batteries):

| Напряжение заряда | Циклов | Доступная ёмкость |
|---|---|---|
| 4,20 В | 300–500 | 100 % |
| 4,13 В | 400–700 | 90 % |
| 4,06 В | 600–1000 | 81 % |
| 4,00 В | 850–1500 | 73 % |
| 3,92 В | 1200–2000 | 65 % |

В BQ25620 напряжение задаётся с шагом 10 мВ. Отсюда настройка «Бережный заряд»: 4,10 В даёт примерно 86 % ёмкости и примерно 500–850 циклов по интерполяции таблицы (оценка), 4,00 В даёт около 73 %. У BQ24075, MCP73831 и TP4056 напряжение заряда фиксированное, у BQ24075 и TP4056 есть только вход CE, так что остановить заряд по проценту может только прошивка с fuel gauge.

### 4.7 Стоимость подсистемы питания (JLC, 1 шт.)

| Позиция | Оптимальный вариант | Бюджетный вариант |
|---|---|---|
| Зарядник | BQ25620, $2.90 | BQ24075, $1.07 |
| Fuel gauge | MAX17048, $2.17 | CW2015, $0.89 |
| 3,3 В | TPS63802, $1.00 | TPS63802, $1.00 |
| 1,8 В (для CS43131) | TPS62840, $1.20–3.69 | – |
| USB-C + JST PH | $0.23 | $0.23 |
| Защита 18650 | DW01A + FS8205A, $0.09 | $0.09 |
| Дроссели, конденсаторы, NTC, резисторы | около $1.0 (оценка) | около $0.7 (оценка) |
| **Итого без аккумулятора** | **около $8.6–11** | **около $4** |
| Аккумулятор | 18650 3500 мА·ч $6 (+ держатель, оценка $1) или Li-Po 2500 мА·ч $15 | Li-Po 2000 мА·ч $8 |

---

## 5. Энергоэффективная прошивка

### 5.1 Light sleep во время воспроизведения

- Драйвер I2S берёт PM-блокировку в `i2s_channel_enable()` и отпускает её в `i2s_channel_disable()`. При тактировании от APB это `ESP_PM_APB_FREQ_MAX`, от APLL `ESP_PM_NO_LIGHT_SLEEP` ([ESP-IDF v6.1, I2S](https://docs.espressif.com/projects/esp-idf/en/stable/esp32/api-reference/peripherals/i2s.html)). Пока звук идёт, автоматический light sleep невозможен.
- Для ESP32 и S3 `ESP_PM_APB_FREQ_MAX` означает APB 80 МГц ([PM ESP32](https://docs.espressif.com/projects/esp-idf/en/stable/esp32/api-reference/system/power_management.html), [PM S3](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/system/power_management.html)). Отсюда следует, что CPU не опустится ниже 80 МГц (вывод из документации).
- Один DMA-буфер I2S ограничен 4092 байтами (`dma_frame_num × slot_num × slot_bit_width / 8 ≤ 4092`). Нужно брать максимальный `dma_frame_num` и 8–16 дескрипторов, тогда прерываний и пробуждений меньше.

### 5.2 DFS

- Настройка: `esp_pm_configure()` с max 160/240 МГц для интерфейса и min вплоть до 10 МГц, плюс `CONFIG_FREERTOS_USE_TICKLESS_IDLE`. Задержка прерываний при включённом PM растёт на 0,2–40 мкс ([PM ESP32](https://docs.espressif.com/projects/esp-idf/en/stable/esp32/api-reference/system/power_management.html)).
- Гипотеза для проверки: на классическом ESP32 с тактированием I2S от APLL драйвер берёт только `NO_LIGHT_SLEEP`. Тогда DFS может опускать CPU до 40 МГц между пачками декодирования. По замеру Mischianti это на 13 мА меньше, чем на 80 МГц. Нужно проверить, нет ли щелчков, как ведут себя SDMMC и PSRAM на низкой частоте APB. У S3 и P4 нет APLL (для S3 это следует из вводных проекта), для них такой трюк не годится.
- SPI master, I2C, I2S и SDMMC держат `APB_FREQ_MAX` только на время транзакции. BT держит его, пока включён контроллер (на ESP32 отпускает в modem sleep).

### 5.3 Большой буфер в PSRAM и редкое чтение карты (расчёт)

| Формат | Битрейт (оценка) | Буфер 2 МБ | Буфер 4 МБ |
|---|---|---|---|
| FLAC 16/44,1 | 0,9–1,0 Мбит/с | 16–18 с | 32–36 с |
| FLAC 24/96 | около 3 Мбит/с | около 5 с | около 11 с |
| FLAC 24/192 | около 4,6 Мбит/с | около 3,5 с | около 7 с |

Схема: читать файл в PSRAM блоками по 256–512 КБ через 4-битный SDMMC (у Tangara SPI, это медленнее), потом переводить карту в простой или обесточивать её ключом. Декодировать в PCM порциями во внутреннюю RAM, между порциями ядро уходит в WAITI. Ожидаемая выгода 0,1–1,4 мА в зависимости от карты (оценка). На ESP32 напрямую доступно 4 МиБ PSRAM, этого хватает.

### 5.4 Радио

- В проводном режиме `esp_bt_controller_disable()` и `esp_wifi_stop()` выключают радио полностью. Подключённый, но молчащий BT стоит 19,7–42,5 мА ([ESP-FAQ](https://docs.espressif.com/projects/esp-faq/en/latest/software-framework/bt/br-edr.html)).
- Wi-Fi (RX 95–100 мА, TX до 240 мА) включать только при подключённом USB для синхронизации библиотеки. Батарея тогда не тратится, а BQ25620 питает систему от VBUS.
- BT: снизить мощность передатчика и bitpool SBC, когда наушники рядом. Выгода не измерена (оценка).

### 5.5 Экран и управление

- Экран гаснет через 10–15 с, ST7789 уходит в SLPIN, подсветка регулируется ШИМ. LVGL перерисовывает только изменённые области с низкой частотой кадров. На время анимации CPU поднимается до 160 МГц и снова опускается.
- Режим «только кнопки» (блокировка в кармане): экран и сенсоры выключены, будит только прерывание GPIO.
- Фишка: вариант прошивки под Sharp Memory LCD с постоянно показанным треком и временем. Экран добавляет 0,05–0,175 мВт, то есть почти ничего.

### 5.6 Пауза, выключение, хранение (расчёт)

| Состояние | Состав | Ток | 3500 мА·ч хватит на |
|---|---|---|---|
| Пауза с мгновенным продолжением (light sleep, PSRAM сохраняется, ЦАП в standby) | ESP32 0,8 мА + PSRAM около 0,1–0,2 + CS43131 standby около 0,16 + SD 0,1–1,4 | 1,2–2,6 мА | 2–4 месяца (оценка) |
| «Выключен» (deep sleep, пробуждение кнопкой) | ESP32 10 мкА + MAX17048 3 мкА + BQ25620 1,5 мкА + TPS63802 11 мкА | около 25–30 мкА | больше 10 лет по расчёту; на деле упирается в саморазряд |
| Ship mode (склад, перевозка) | BQ25620 | 0,15 мкА | – |

Автовыключение через N минут паузы, пауза при выдёргивании наушников, отключение аналоговой части в паузе.

---

## 6. Итог: реалистичная цель и как её достичь

### 6.1 Цели (расчёт минус 25–30 % на PSRAM, утечки, КПД на малой нагрузке, старение и холод)

| Сценарий | Расчёт, конфиг. B, 3500 мА·ч | **Цель v1 (3000–3500 мА·ч)** | Цель на 2000–2200 мА·ч | Tangara | Sony NW-A306 |
|---|---|---|---|---|---|
| Провод, экран выкл, FLAC 16/44 | 84 ч | **50+ ч** | 35+ ч | больше 20 ч | 36 ч |
| Провод, 24/96 | 64 ч | **40+ ч** | 25+ ч | 16/44 и 48 кГц на старте | 32 ч |
| Bluetooth SBC | 32 ч | **22+ ч** | 15+ ч | нет данных | 21 ч |
| Экран включён постоянно | 49 ч | 30+ ч | 20+ ч | около 18 ч (120 мА) | – |
| На бюджетном конфиг. A, провод 16/44 | 49 ч | 35+ ч | 20+ ч | | |

### 6.2 Меры и ожидаемая выгода (относительно схемы в духе Tangara, около 120 мА)

| Мера | Экономия (оценка, от аккумулятора) |
|---|---|
| CS43131 вместо ЦАПа и отдельного ОУ с ±шинами | около 25–30 мА |
| CPU 80 МГц вместо 240 (при APLL, возможно, 40 МГц) | 10–35 мА |
| Полное выключение BT и Wi-Fi в проводном режиме | 20–40 мА |
| Экран гаснет автоматически, ШИМ подсветки, режим «только кнопки» | 15–45 мА, пока экран выключен |
| Буфер в PSRAM, пачки чтения, обесточивание SD | 0,1–1,4 мА |
| Buck-boost 3,3 В вместо LDO | 5–10 % времени работы |
| Отключение аналоговой части в паузе, автовыключение | главное в режиме ожидания |
| Нет SAMD21: USB-C и управление питанием берут BQ25620 и ESP32 | несколько мА (оценка) |

### 6.3 Как проверить
Собрать макет ESP32-WROVER-E + CS43131 + BQ25620 + MAX17048 и снять ток по сценариям измерителем вроде Nordic PPK2 или INA226 с логированием. Цифры отдельно по SoC, ЦАПу и SD опубликовать в README как «замерено». Это само по себе будет преимуществом проекта: у Tangara в открытых источниках нет даже согласованной цифры тока в режиме ожидания.


## RECOMMENDATIONS
- Use a DAC with an integrated headphone amplifier (CS43131: 26–40 mW including the amp) instead of PCM5102A (60–99 mW) plus OPA1622/INA1620 on bipolar rails (34–52 mW of quiescent power alone). This is the single biggest power saving, about 25–30 mA from the battery. CS43131 has only 49 pcs in stock at JLC, so buy a reserve early or keep an alternative DAC with an integrated amp on the list.
- Keep the classic ESP32 (WROVER-E N16R8, $5.92) as the main SoC. In wired mode, turn Bluetooth and Wi-Fi off completely (esp_bt_controller_disable, esp_wifi_stop). Run the CPU at 80 MHz during playback, and test whether APLL-clocked I2S plus DFS can drop it to 40 MHz, which would save roughly another 10–13 mA.
- Power subsystem: BQ25620 (power path, VREG in 10 mV steps, 0.15 µA ship mode) + MAX17048 + TPS63802 for 3.3 V + TPS62840 for 1.8 V. That is about $9–11 without the battery. Do not use TP4056 or IP5306.
- Add a 'Gentle charging' setting with the charge voltage limited to 4.10 V (about 86% capacity and roughly 1.5 times more cycles, estimated) or 4.00 V. The BQ25620 register makes this possible.
- Base the case on an 18650 cell with 3000–3500 mAh (about $6), with DW01A+FS8205A or BQ29700 protection and an NTC on the board. Offer a Li-Po 2000–2500 mAh variant with a 3-pin JST PH (NTC) for a thin case. At 22 mm thickness like Tangara, an 18650 fits.
- Firmware: a ring buffer of 2–4 MB in PSRAM, reads over 4-bit SDMMC in 256–512 KB bursts, and SD card power gated by a load switch between bursts. Use the maximum I2S DMA frame count (4092-byte limit) with 8–16 descriptors, and decode in chunks so the cores sit in WAITI in between.
- Screen off after 10–15 s (ST7789 in SLPIN, PWM backlight), a 'buttons only' lock mode, and pause/auto-off on headphone unplug. Consider a firmware build for a Sharp Memory LCD (0.05–0.175 mW) as an always-on-display feature.
- Enable Wi-Fi only while the player is connected to USB (library sync from the charger), so it never drains the battery. Wi-Fi TX peaks up to 240 mA need a regulator of at least 500 mA and bulk capacitance.
- Ship kits and boards without a battery; neither VNPost nor Russian Post accepts devices with lithium batteries in international air mail. Put the exact cell spec in the README and store the battery at 30–40% charge.
- Publish battery-life figures only after bench measurement (Nordic PPK2 or INA226 with logging) for each scenario: wired 16/44, 24/96, BT SBC, screen on. Advertise targets of 50+ h wired, 40+ h hi-res and 22+ h BT on 3000–3500 mAh, with measurements in the README as a selling point against Tangara and Sony.

## OPEN QUESTIONS
- Real current of the whole board (ESP32 + PSRAM + CS43131 + regulators) during FLAC 16/44 and 24/96 playback: all component figures come from datasheets, and the total needs a bench measurement.
- Can ESP32 DFS drop to 40 MHz or below during playback with APLL-clocked I2S (NO_LIGHT_SLEEP lock only) without clicks, and how do SDMMC and PSRAM behave at low APB frequency?
- Actual ESP32 current as an A2DP source: the ESP-FAQ figure of about 101–103 mA does not state source or sink role. How much do lower TX power and a lower SBC bitpool save?
- Does FLAC 24/96 (and 24/192) decode in real time on the ESP32 LX6 at 80 or 160 MHz? The esp_audio_codec figures are for ESP32-S3 and give no CPU frequency.
- Power draw of Bluetooth LE Audio (LC3) on ESP32-S31: no data found. esp_audio_codec lists the LC3 encoder at 46.57% CPU on ESP32-S3.
- CS43131 availability (49 pcs at JLC) and verified power figures for alternative DAC+amp chips (AK4377A, ES9219C): I did not retrieve their datasheets.
- MAX17260/MAX17055 datasheets could not be opened (analog.com timed out), so their quiescent current and accuracy in this design are not verified.
- Tangara standby current: Crowd Supply says under 50 µA, Electromaker says 4 mA. Its schematic (KiCad on Codeberg) would settle which rails are switched.
- Real efficiency of TPS63802 at 30–100 mA with 3.3 V output, and whether its switching noise is audible in the DAC analog path (layout, LC filter, LDO after the buck).
- Local battery prices and availability in Russia/CIS (18650 and Li-Po by size), and courier options (CDEK and others) for shipping devices with a battery as dangerous goods.