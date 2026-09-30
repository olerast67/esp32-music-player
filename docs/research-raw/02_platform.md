# Платформа МК и беспроводные наушники

# Платформа МК и беспроводные наушники для open-source DAP (срез на 30.09.2026)

## 0. Главные выводы

1. **Обычные наушники (AirPods, Sony, бюджетные TWS) подключаются по Bluetooth Classic A2DP.** Из чипов Espressif Classic (BR/EDR) есть только у **классического ESP32** и у **ESP32-S31**. У ESP32-S3, C6, H4, у BW16/RTL8720DN и nRF5340 Classic нет, значит нет и A2DP ([ESP-FAQ BR/EDR](https://docs.espressif.com/projects/esp-faq/en/latest/software-framework/bt/br-edr.html), [esp-hosted-mcu](https://github.com/espressif/esp-hosted-mcu), [AmebaD](https://www.amebaiot.com/en/amebad/)).
2. **v1 делать на классическом ESP32 (WROVER-E).** Он проверен на Tangara, стоит $6.32 и умеет A2DP Source. В стоковом ESP-IDF внутренний кодек только SBC со скоростью по умолчанию 328 кбит/с. Через режим «external codec» можно отдавать SBC и AAC, которые кодирует само приложение ([README примера a2dp_source](https://raw.githubusercontent.com/espressif/esp-idf/master/examples/bluetooth/bluedroid/classic_bt/a2dp_source/README.md), [btc_a2dp_source.c](https://raw.githubusercontent.com/espressif/esp-idf/master/components/bt/host/bluedroid/btc/profile/std/a2dp/btc_a2dp_source.c)).
3. **LDAC на передачу с ESP32 пока никто не сделал.** Я не нашёл ни одного такого проекта: все проекты ESP32 с LDAC и aptX работают как приёмники. При этом энкодер LDAC открыт под Apache-2.0, и есть рабочий пример на МК: прошивка USBPods на Pico 2 W (RP2350) кодирует LDAC 330/660/990 кбит/с, AAC и LHDC V5 ([репозиторий](https://github.com/wasdwasd0105/PicoW-usb2bt-audio)). На ESP32 это реально, но проверять нужно отдельным прототипом.
4. **Внешний модуль на Qualcomm (Feasycom) даёт на передачу aptX, aptX HD и aptX Adaptive, но не LDAC и не AAC.** Цена $9.90–13.90, управление по UART AT. У FSC-BT1058 (QCC5181) LDAC и AAC в роли Source прямо помечены как неподдерживаемые ([документация Feasycom](https://document.feasycom.com/docs/fsc-audio/EN/latest/bt1058/3-functional-features.html)).
5. **v2 делать на ESP32-S31.** В одном чипе есть BR/EDR, LE Audio, USB 2.0 HS OTG, SDIO host на 2 слота и APLL. Массовое производство объявлено 27.07.2026. Но в ESP-IDF v6.1 поддержка только «preview», а модули на DigiKey появятся на складе ориентировочно 23.02.2027.
6. **Lossless по Bluetooth в DIY не получится.** LDAC 990 остаётся сжатием с потерями ([Wikipedia LDAC](https://en.wikipedia.org/wiki/LDAC_(codec))). aptX Lossless работает только в готовых передатчиках на QCC5181 с фирменной прошивкой, например FiiO AIR LINK ([FiiO](https://www.fiio.com/airlink)). Lossless остаётся за проводным выходом.

---

## 1. Сравнение платформ

| Платформа | Ядро / память | BR/EDR A2DP | LE Audio | USB | SD-карта | Тактирование аудио | Статус и цена | Вывод |
|---|---|---|---|---|---|---|---|---|
| **ESP32 (WROVER-E)** | 2×Xtensa LX6 240 МГц, PSRAM 8 МБ (N16R8) | **Да**: BT 4.2 BR/EDR, EDR 2/3 Мбит/с ([даташит](https://documentation.espressif.com/esp32_datasheet_en.html)) | Нет | **Нет USB** | SD/MMC host, SD 3.01, до 80 МГц | **APLL есть** | Массовый. $6.32 за ESP32-WROVER-E-N16R8 ([DigiKey](https://www.digikey.com/en/products/result?keywords=ESP32-WROVER-E-N16R8)). Компактный ESP32-PICO-MINI-02-N8R2 за $5.64 ([LCSC](https://www.lcsc.com/product-detail/C2980306.html)) | **Лучший для v1** |
| **ESP32-S3** | 2×LX7 240 МГц | **Нет**, только BLE ([даташит](https://documentation.espressif.com/esp32-s3_datasheet_en.html)) | Нет | USB OTG Full-Speed | SD/MMC host | **APLL нет**: источники I2S только PLL_F160M, PLL_D2, XTAL и внешний MCLK ([clk_tree_defs.h](https://raw.githubusercontent.com/espressif/esp-idf/master/components/soc/esp32s3/include/soc/clk_tree_defs.h)) | $5.08 за N16R8 ([LCSC](https://www.lcsc.com/product-detail/C2913202.html)) | Годится только вместе с внешним BT-модулем |
| **ESP32-P4 (+C6)** | 2×RISC-V 400 МГц, 768 КБ + 16/32 МБ PSRAM | Своего радио нет. У C6 только BLE. Схема «ESP32 как сопроцессор BR/EDR по HCI через esp-hosted» заявлена, но готового примера с Classic BT нет: [issue #249](https://github.com/espressif/esp-hosted-mcu/issues/249) открыт 28.09.2026 | — | **USB 2.0 HS OTG + FS OTG** | SD/MMC, SDIO 3.0 | **APLL есть** ([I2S P4](https://docs.espressif.com/projects/esp-idf/en/stable/esp32p4/api-reference/peripherals/i2s.html)) | Чип $6.82, нет в наличии, 2000 шт. ожидаются 09.03.2027 ([DigiKey](https://www.digikey.com/en/products/result?keywords=ESP32-P4NRW32X)) | Для плеера сложно: два чипа и нет A2DP «из коробки» |
| **ESP32-S31** | 2×RISC-V 320 МГц (у одного ядра SIMD), 512 КБ SRAM + 8–32 МБ PSRAM в корпусе | **Да**: BR 1 Мбит/с, EDR 2/3 Мбит/с. Пример a2dp_source заявлен для ESP32 и ESP32-S31 | **Да**, BT 5.4, BIS/CIS | **USB 2.0 HS OTG** | SDIO host на 2 слота | **APLL есть** (`I2S_CLK_SRC_APLL`) | В массовом производстве с 27.07.2026. Модуль $8.22, склад 0, ETA 23.02.2027. Devkit $19.70–20.33 | **Лучший для v2** |
| **ESP32-H4** | 2×RISC-V 96 МГц, 384 КБ | Нет | Да | USB-OTG указан | Не указан | — | Только сэмплы, анонс 27.03.2026 ([Espressif](https://www.espressif.com/en/news/ESP32_H4_Sample)) | Максимум сопроцессор LE Audio |
| **BW16 (RTL8720DN)** | KM4 200 МГц + KM0 20 МГц, 512 КБ SRAM, 2 МБ flash, до 13 GPIO | **Нет**: у всего семейства AmebaD только BLE 5.0 ([AmebaD](https://www.amebaiot.com/en/amebad/), [CNX](https://www.cnx-software.com/2020/01/17/realtek-rtl8720dn-dual-band-wifi-bluetooth-5-0-iot-module/)) | Нет | — | I2S и SDIO на BW16 по открытым источникам не подтвердил, GPIO мало | — | От $4 по данным 2020 года | **Отпадает** |
| **Pico 2 W (RP2350 + CYW43439)** | 2×Cortex-M33 150 МГц, 520 КБ | **Да**: BT 5.2, BTstack Classic, есть пример a2dp_source_demo ([Pico SDK](https://www.raspberrypi.com/documentation/pico-sdk/networking.html)) | Данных нет | USB 1.1 FS | Встроенного SDIO host нет, только PIO или SPI | APLL нет | $7 ([Raspberry Pi](https://www.raspberrypi.com/news/raspberry-pi-pico-2-w-on-sale-now/)) | Интересен как BT-сопроцессор: LDAC на нём уже работает |
| **nRF5340** | M33 128 МГц (1 МБ/512 КБ) + сетевое ядро M33 64 МГц | **Нет**, только LE | **Да**, зрелый стек: unicast client/server, broadcast source/sink ([NCS](https://developer.nordicsemi.com/nRF_Connect_SDK/doc/latest/nrf/applications/nrf5340_audio/)) | FS | — | — | $9.74 ([DigiKey](https://www.digikey.com/en/products/result?keywords=NRF5340-QKAA-R7)) | Только сопроцессор LE Audio |
| **STM32H743** | Cortex-M7, 2 МБ flash | Радио нет | Нет | OTG, параметры HS PHY в этот раз не проверял | SDMMC | Дробные PLL | $16.67 ([DigiKey](https://www.digikey.com/en/products/result?keywords=STM32H743VIT6)) | Только проводной вариант + внешний BT |
| **i.MX RT1062 / Teensy 4.1** | M7 600 МГц, 1 МБ RAM | Радио нет | Нет | **480 Мбит/с, device + host** | Нативный SDIO 4 бит | 2×I2S/TDM | Чип $13.04, нет в наличии, срок поставки 39 недель ([DigiKey](https://www.digikey.com/en/products/result?keywords=MIMXRT1062DVL6B)). Teensy 4.1 $31.50 ([SparkFun](https://www.sparkfun.com/teensy-4-1.html), [PJRC](https://www.pjrc.com/store/teensy41.html)) | Сильный проводной вариант, BT только внешним модулем |

---

## 2. ESP32-S31: статус на осень 2026

- **Производство.** 27.07.2026 объявлено, что чип в массовом производстве и продаётся через официальный магазин Espressif на AliExpress ([новость](https://www.espressif.com/en/news/ESP32_S31_Mass_Production)).
- **Что в железе** ([даташит v0.5 preliminary](https://documentation.espressif.com/esp32-s31_datasheet_en.html)):
  - Bluetooth 5.4 LE с LE Audio (BIS/CIS) и BR/EDR;
  - Wi-Fi 6 2.4 ГГц;
  - USB 2.0 HS OTG и отдельно USB Serial/JTAG;
  - SDIO host на 2 слота;
  - 2×I2S, APLL 120 МГц;
  - PSRAM 16 или 32 МБ в корпусе (NRV16, NRV32).
- **Поддержка в ESP-IDF.** В [soc_caps.h](https://raw.githubusercontent.com/espressif/esp-idf/master/components/soc/esp32s31/include/soc/soc_caps.h) включены `SOC_BT_CLASSIC_SUPPORTED`, `SOC_BLE_AUDIO_SUPPORTED`, `SOC_SDMMC_HOST_SUPPORTED`, `SOC_USB_OTG_SUPPORTED`, `SOC_CLK_APLL_SUPPORTED`, `SOC_I2S_SUPPORTS_TDM/PDM` и `SOC_LIGHT_SLEEP_SUPPORTED`. APLL подтверждается и в [clk_tree_defs.h](https://raw.githubusercontent.com/espressif/esp-idf/master/components/soc/esp32s31/include/soc/clk_tree_defs.h).
- **Уровень поддержки.** В ESP-IDF v6.1 заявлено «Added preview support for ESP32-S31» ([release v6.1](https://github.com/espressif/esp-idf/releases/tag/v6.1)). Espressif предлагает работать от master. Таблица статуса по периферии на [developer.espressif.com](https://developer.espressif.com/hardware/esp32s31/) грузится скриптом, прочитать её я не смог.
- **A2DP.** Пример `a2dp_source` заявлен для ESP32 и ESP32-S31. Независимых отчётов «A2DP Source на S31 работает стабильно» я не нашёл. HFP на S31 поддерживает только путь звука через HCI.
- **Модули** ([даташит WROOM-3 v0.7](https://documentation.espressif.com/esp32-s31-wroom-3_datasheet_en.html)):
  - ESP32-S31-WROOM-3: N16R8V, N8R16V, N16R16V, N32R16V, N16R32V; размер 22×30×3.5 мм;
  - WROOM-3U под внешнюю антенну: 22×24 мм;
  - пины USB_DP/DM (40/41) выведены, то есть HS доступен.
- **Цены и наличие** ([DigiKey](https://www.digikey.com/en/products/result?keywords=ESP32-S31-WROOM-3), [CNX](https://www.cnx-software.com/2026/05/22/esp32-s31-development-boards-iot-smart-audio-and-hmi-applications/)):
  - ESP32-S31-WROOM-3-N16R16V: $8.22, на складе 0, 2500 шт. ожидаются 23.02.2027;
  - чип ESP32-S31NRV16: $6.25;
  - Function-CoreBoard-1: $19.70 на AliExpress, $20.33 на DigiKey;
  - Korvo-1: $58.41 и $63.07.
- **Энергопотребление.** Таблиц токов в выдержке из предварительного даташита нет. Данных для расчёта автономии пока нет.

---

## 3. Bluetooth на ESP32 средствами ESP-IDF (Bluedroid, Apache-2.0)

### 3.1. Что есть «из коробки»

- **Внутренний кодек: только SBC.** С внешним (`BT_A2DP_USE_EXTERNAL_CODEC`) доступны SBC и AAC через регистрацию Stream Endpoint. Кодирует приложение, стек только отправляет кадры через `esp_a2d_source_audio_data_send()` ([README](https://raw.githubusercontent.com/espressif/esp-idf/master/examples/bluetooth/bluedroid/classic_bt/a2dp_source/README.md), [API](https://docs.espressif.com/projects/esp-idf/en/stable/esp32/api-reference/bluetooth/esp_a2dp.html)).
- **Параметры внутреннего SBC.** По умолчанию `DEFAULT_SBC_BITRATE 328`. Для приёмников без EDR потолок `BTC_A2DP_NON_EDR_MAX_RATE 229`. Такт медиазадачи 30 мс. В режиме внешнего кодека этот энкодер вообще не компилируется ([btc_a2dp_source.c](https://raw.githubusercontent.com/espressif/esp-idf/master/components/bt/host/bluedroid/btc/profile/std/a2dp/btc_a2dp_source.c)).
- **Ограничения MTU.** A2DP MTU по умолчанию 1008 байт. AAC-кадр должен быть не больше MTU−20 из-за упаковки в LATM.
- **Вендорские кодеки.** Тип `ESP_A2D_MCT_NON_A2DP (0xff)` объявлен, но в `esp_a2d_mcc_t` есть только `sbc_info`, `m12_info`, `m24_info` и `atrac_info` ([esp_a2dp_api.h](https://raw.githubusercontent.com/espressif/esp-idf/master/components/bt/host/bluedroid/api/include/api/esp_a2dp_api.h)). Поэтому LDAC или aptX без патча Bluedroid не зарегистрировать. Для роли приёмника такой патч уже есть в форке `v5.1.4-a2dp-codecs` ([cfint/esp32-a2dp-sink](https://github.com/cfint/esp32-a2dp-sink)).
- **AAC и версия IDF.** По данным библиотеки pschatzmann, AAC требует ESP-IDF 6.1 или новее; на старых версиях только SBC. Лицензия библиотеки Apache-2.0 ([ESP32-A2DP](https://github.com/pschatzmann/ESP32-A2DP)).

### 3.2. Качество SBC и «SBC XQ»

- **Обычный SBC.** Bitpool 53 в Joint Stereo даёт 328 кбит/с, профиль «High Quality». Это и есть умолчание ESP-IDF.
- **SBC XQ.** Dual Channel с bitpool 38 даёт 452 кбит/с (EDR 2 Мбит/с), bitpool 47 даёт 551 кбит/с (EDR 3 Мбит/с). По A2DP 1.2 приёмник обязан принимать до 512 кбит/с в двухканальных режимах. По данным статьи, Dual Channel поддерживают почти все наушники ([Habr](https://habr.com/en/articles/456476/)).
- **Как получить на ESP32.** Нужен режим external codec и свой SBC-энкодер. В [esp_audio_codec](https://components.espressif.com/components/espressif/esp_audio_codec) v2.6.2 есть SBC-энкодер: 9.55% CPU на ESP32-S3 при 48 кГц стерео. Поддерживает ли он Dual Channel с произвольным bitpool, я не проверил.

### 3.3. AAC

Путь: внешний кодек в IDF 6.1 плюс AAC-энкодер из esp_audio_codec. На ESP32-S3 он занимает 12.9% CPU и 51.4 КБ памяти при 90 кбит/с. Для классического ESP32 и битрейта 256 кбит/с цифр нет. **Моя оценка: 20–40% одного ядра, нужно мерить.** Лицензию esp_audio_codec нужно сверить по разделу Copyrights and Licenses. ESP-ADF распространяется под Espressif MIT: бесплатно на чипах Espressif ([LICENSE](https://raw.githubusercontent.com/espressif/esp-adf/master/LICENSE)).

### 3.4. LDAC

- **Лицензия.** Энкодер libldac из AOSP открыт под Apache-2.0. Sony пишет, что производители источников (SRC) ставят LDAC бесплатно, а лицензия нужна только для приёмника (SNK) ([Sony LDAC](https://www.sony.co.jp/en/Products/LDAC/)).
- **Проекты на ESP32.** A2DP Source с LDAC или aptX не найден. [cfint](https://github.com/cfint/esp32-a2dp-sink) и [WillyBilly06](https://github.com/WillyBilly06/ESP32-A2DP-SINK-WITH-CODECS-UPDATED) делают только приёмник (LDAC до 96/24, aptX, AAC, MIT). Для декодирования на ESP32 им нужны 240 МГц и flash/PSRAM на 80 МГц.
- **Пример на МК.** [USBPods-Pico2W](https://github.com/wasdwasd0105/PicoW-usb2bt-audio), GPL-3.0, 321 звезда. Кодирует LDAC 330/660/990 кбит/с при 44.1/48 кГц и меняет битрейт на лету. Также умеет AAC-LC и AAC-ELD (FDK-AAC) и LHDC V5. На RP2040 не работает, нужен RP2350. Частоту CPU в README не указывают.
- **Хватит ли радио.** Classic SPP на ESP32 даёт 1400–1590 кбит/с на открытом пространстве ([ESP-FAQ](https://docs.espressif.com/projects/esp-faq/en/latest/software-framework/bt/br-edr.html)). LDAC 990 теоретически помещается, но запас маленький. **Оценка: реалистично 660 кбит/с.**
- **Хватит ли CPU.** Автор BTstack в 2022 году сомневался, что «десктопные» кодеки с плавающей точкой успеют на ESP32 ([btstack-dev](https://groups.google.com/g/btstack-dev/c/RXlMQD5YV_g)). Пример на RP2350 говорит, что МК такого класса справляется. **Нужен прототип.**

### 3.5. aptX / aptX HD

- **Лицензия кода.** [libfreeaptx](https://github.com/regularhunter/libfreeaptx) под LGPL-2.1+, это форк libopenaptx 0.2.0.
- **Патенты.** По [Wikipedia](https://en.wikipedia.org/wiki/AptX) часть патентов истекла (EP0400755B1, US9398620B1), часть отозвана (EP0398973B1). Название aptX остаётся товарным знаком Qualcomm, aptX Adaptive и Lossless закрыты.
- **Проекты.** A2DP Source с aptX на ESP32 не найден.
- **Нагрузка.** aptX устроен проще LDAC. **Оценка: нагрузка ниже, чем у LDAC; не мерил.**

### 3.6. BTstack вместо Bluedroid

- **Лицензия.** Стандартная лицензия BTstack разрешает только некоммерческое использование, коммерческая лицензия у BlueKitchen ([LICENSE](https://github.com/bluekitchen/btstack/blob/master/LICENSE)).
- **Исключение Raspberry Pi.** Их дополнительная лицензия разрешает коммерческое использование, но только на Pico W, Pico WH, Pico 2 W, Pico 2 WH и модуле RM2 ([LICENSE.RP](https://github.com/raspberrypi/pico-sdk/blob/master/src/rp2_common/pico_btstack/LICENSE.RP)). Своя плата с голым RP2350 и CYW43439 под неё не попадает, а плата с модулем RM2 попадает.
- **Вывод для ESP32.** Лучше Bluedroid под Apache-2.0: тогда можно продавать наборы без переговоров с BlueKitchen.

---

## 4. Внешний Bluetooth-модуль с входом I2S

| Модуль | Чип | Роль | Кодеки на передачу | Вход | Управление | Цена | Источник |
|---|---|---|---|---|---|---|---|
| **FSC-BT1035** | QCC3056, BT 5.2 | Передатчик | SBC, aptX, aptX HD, aptX LL, aptX Adaptive | I2S/PCM 8–96 кГц, 24 бит | UART | **$9.90** | [feasystore](https://www.feasystore.com/product/fsc-bt1035/), [feasycom](https://www.feasycom.com/product/fsc-bt1035/) |
| **FSC-BT1058** | QCC5181, BT 5.3 + LE Audio | Приёмопередатчик, Source и Sink не одновременно | В роли Source: SBC, aptX, aptX HD, aptX Adaptive. **LDAC, AAC и aptX-LL в Source не поддерживаются** | I2S, USB, SPDIF, аналог | UART AT, пример `AT+A2DPCONN=<mac>` → `+A2DPENC=1` (SBC) | **$13.90**, £17.95 от 10 шт. | [feasystore](https://www.feasystore.com/product/fsc-bt1058/), [функции](https://document.feasycom.com/docs/fsc-audio/EN/latest/bt1058/3-functional-features.html), [примеры](https://document.feasycom.com/docs/fsc-audio/EN/latest/bt1058/7-dev-examples.html), [BCD Atlantik](https://www.bcdatlantik.shop/products/feasycom-fsc-bt1058-audio-module/28944000011332003) |
| FSC-BT1026E | QCC5125 | **Приёмник** | Как передатчик не годится | I2S | UART AT | — | [feasycom](https://www.feasycom.com/product/fsc-bt1026e/) |
| FSC-BT806 | CSR8670/8675 | Упоминается в поиске как модуль с aptX, aptX LL и aptX HD | — | — | — | — | Устаревшая платформа, не проверял |

- **AT-команды семейства BT1026** ([руководство](https://document.feasycom.com/docs/audio/BT1026_EN/latest/BT1026_programming_user_guide.html)):
  - `AT+PROFILE`: бит 6 включает A2DP Source;
  - `AT+A2DPCFG`: биты AAC, aptX, aptX-LL, aptX-HD, aptX-AD и LDAC;
  - `AT+AUXCFG=3`: вход I2S;
  - `AT+I2SCFG`: master или slave, 44.1 или 48 кГц;
  - `AT+SCAN`: поиск наушников.
- **Лицензии aptX.** Для aptX, aptX HD и Adaptive нужны лицензионные ключи Qualcomm. В FAQ Feasycom про BT1006C сказано, что лицензия включена ([FAQ](https://document.feasycom.com/docs/fsc-faq/EN/latest/faqs.html)). Входят ли ключи в цену BT1035 и BT1058, нужно спросить у Feasycom письменно.
- **Потребление.** Для FSC-BT1058 заявлено <5 мА при воспроизведении и <100 мкА в ожидании ([feasycom](https://www.feasycom.com/product/fsc-bt1058/)). У ESP32 при A2DP среднее 101 мА (см. раздел 7). Роли в этих замерах разные, но разница примерно на порядок. Для автономии это главный довод за внешний модуль. **Нужно мерить в роли Source.**
- **LDAC и aptX Lossless на передачу умеет QCC5181, но только с фирменной прошивкой.** Пример: FiiO BT11 и AIR LINK передают LDAC, aptX Adaptive, aptX Lossless и LE Audio ([BT11](https://www.fiio.com/newsinfo/964676.html), [AIR LINK](https://www.fiio.com/airlink)). Как модуль для DIY с такой прошивкой я этого не нашёл.
- **USB-донгл вместо модуля.** На S31 или P4 с USB host можно подключить такой донгл как звуковую карту через [usb_host_uac](https://components.espressif.com/components/espressif/usb_host_uac) v1.5.0. Компонент поддерживает только UAC 1.0, цели S2, S3, S31, P4 и H4. Совместимость с конкретными донглами не проверена.

---

## 5. LE Audio, LC3 и Auracast

- **Кодеки и лицензии.** LC3 royalty-free, а LC3plus нет и с LC3 несовместим ([Wikipedia LC3](https://en.wikipedia.org/wiki/LC3_(codec))). [liblc3](https://github.com/google/liblc3) от Google под Apache-2.0, опционально умеет LC3plus HR 48/96 кГц.
- **Системы с LC3.** Android 13+, Windows 11 22H2+, Linux через BlueZ/PipeWire.
- **Наушники.** Проверенный пример только один: Galaxy Buds2 Pro получили Auracast обновлением в октябре 2023 ([Wikipedia Bluetooth](https://en.wikipedia.org/wiki/Bluetooth)). Надёжного свежего списка моделей на 2026 год я не получил: сайты Sony, Samsung и Google не открылись. Это открытый вопрос.
- **ESP32-S31.** ESP-BLE-AUDIO в статусе **preview**: все шесть ролей BAP, CAP, VCP, TMAP, PBP (Auracast) и HAP; OTP/OTS не поддерживаются ([статус](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s31/api-guides/esp-ble-audio/ble-audio-feature-support-status.html)). LC3-энкодер в esp_audio_codec занимает 46.57% CPU на S3 при 48 кГц стерео, это тяжело.
- **ESP32-H4.** LE Audio есть, но это только сэмплы, 96 МГц и нет Classic.
- **nRF5340.** Самый зрелый стек, но без Classic.
- **FSC-BT1058.** Умеет Auracast-источник и LC3.
- **Стоит ли закладывать.** В v1 на LE Audio не опираться. В v2 на S31 добавить **Auracast-трансляцию на несколько наушников сразу**. Это «фишка» почти без затрат на железо, если стек выйдет из preview.

---

## 6. Wi-Fi и BT на одном радио ESP32

- **Как делится эфир.** По времени: период делится на слоты Wi-Fi, BT и BLE; в режиме STA connected период около 100 мс ([coexist](https://docs.espressif.com/projects/esp-idf/en/stable/esp32/api-guides/coexist.html)).
- **Таблица совместимости с BR/EDR connected:**
  - STA scan, connecting, connected: **Y**, стабильно;
  - SoftAP connecting и connected: **C1**, нестабильно;
  - Sniffer: C1.
- **Известная проблема.** В ESP-FAQ описан сценарий Wi-Fi + BLE + A2DP, где при BLE-сканировании звук теряется и отстаёт. Советы: кольцевой буфер или пауза музыки с сигналом ([esp-faq](https://github.com/espressif/esp-faq/blob/097027e9e/docs/en/software-framework/coexistence.rst)).
- **Опыт сообщества.** В вики pschatzmann прямо написано, что A2DP и Wi-Fi вместе не работают ([wiki](https://github.com/pschatzmann/ESP32-A2DP/wiki/WIFI-and-A2DP-Coexistence)). Это жёстче официальной документации, но показывает практику.
- **Антенна и корпус.** В прошивке Tangara v1.3.0 подняли мощность передатчика BT, чтобы уменьшить заикания и обрывы ([релизы](https://codeberg.org/cool-tech-zone/tangara-fw/releases)).
- **Рекомендация:**
  - Wi-Fi включать только в отдельном режиме «передача файлов / OTA», A2DP в это время останавливать;
  - если нужна точка доступа, делать это в режиме без BT;
  - под металлический корпус брать модуль с U.FL (WROVER-IE или S31-WROOM-3U).

---

## 7. Потребление и автономия (для раздела батареи)

- **ESP32 при A2DP** ([ESP-FAQ](https://docs.espressif.com/projects/esp-faq/en/latest/software-framework/bt/br-edr.html)). Условия: 160 МГц, DFS, light sleep, роль приёмника. Во время музыки в среднем **101.26 мА**, максимум 219.4 мА. В режиме sniff в среднем 19.7 мА.
- **ESP32 с выключенным радио** ([даташит](https://documentation.espressif.com/esp32_datasheet_en.html)): 20–31 мА на 80 МГц, 27–44 мА на 160 МГц. Передача BT на 0 дБм занимает около 130 мА.
- **Оценка для аккумулятора 2000 мА·ч** (грубая, без DAC, усилителя и экрана): через BT на встроенном радио ESP32 около 16–18 ч. Проводной режим с выключенным радио примерно в 2–3 раза дольше. С внешним QCC-модулем BT-режим приближается к проводному.

---

## 8. Лицензии в области BT

| Компонент | Лицензия | Что это значит |
|---|---|---|
| ESP-IDF и Bluedroid | Apache-2.0 | Свободно, в том числе для продажи |
| ESP-ADF | Espressif MIT, бесплатно на чипах Espressif | Нормально для этого проекта |
| BTstack | Некоммерческая; у Raspberry Pi исключение для Pico W, Pico 2 W и RM2 | Для ESP32 не брать, если планируются продажи наборов |
| libldac (энкодер) | Apache-2.0; по Sony источник бесплатен | Можно |
| libfreeaptx | LGPL-2.1+; aptX — товарный знак Qualcomm | Серая зона. Не использовать логотип; связывать динамически или отдавать исходники |
| FDK-AAC | Лицензия FDK, с GPL несовместима (в USBPods нужна отдельная оговорка) | Осторожно |
| liblc3 | Apache-2.0; LC3 royalty-free | Можно |
| aptX в модулях Qualcomm | Нужен ключ Qualcomm | Уточнить у Feasycom |
| Квалификация Bluetooth SIG | $12,000 для Adopter, $6,000 для Associate, с 01.03.2026 ([SIG](https://www.bluetooth.com/develop-with-bluetooth/qualification-listing/qualification-listing-fees/)) | Нужна только при **продаже** готовых устройств. Для DIY «собери сам» этот вопрос не возникает |

---

## 9. Рекомендации

**v1 (реально собрать в 2026 году):**
- **Основа.** ESP32-WROVER-E-N16R8 за $6.32 или WROVER-IE для внешней антенны. ESP-IDF 6.1, Bluedroid, A2DP Source, AVRCP.
- **Кодеки по этапам:**
  1. SBC 328 кбит/с из коробки;
  2. SBC XQ 452/551 кбит/с через external codec;
  3. AAC через external codec и esp_audio_codec: главный шаг для AirPods, Samsung и Sony;
  4. LDAC как экспериментальная ветка (патч Bluedroid под вендорский SEP + libldac).
- **Разъём на плате под FSC-BT1035 за $9.90.** Это «Hi-Fi BT» с aptX, aptX HD и Adaptive и с заметно меньшим потреблением. ESP32 отдаёт ему тот же I2S, что и DAC, и управляет по UART AT.
- **Wi-Fi** только в режиме передачи файлов и OTA, BT в это время выключен.
- **USB у классического ESP32 нет.** Нужен мост USB–SD или сопроцессор, как SAMD21 в Tangara. Это другой раздел исследования.

**Запасной путь к LDAC:** Pico 2 W за $7 как BT-сопроцессор. На нём уже работают LDAC, AAC и LHDC ([USBPods](https://github.com/wasdwasd0105/PicoW-usb2bt-audio)), но прошивку придётся переделать под вход I2S. Код под GPL-3.0, BTstack разрешён только на платах Raspberry Pi.

**v2 (2027):** ESP32-S31-WROOM-3(U), когда появится на складе и выйдет из preview в IDF. На одном чипе A2DP и LE Audio с Auracast, USB 2.0 HS для быстрой заливки музыки, SDIO и APLL. Запас по CPU на 320 МГц с SIMD пригодится для LDAC и LC3. Вариант «ESP32-P4 + ESP32 как BT-сопроцессор» не брать, пока нет примера с Classic BT.

**Что не брать:** BW16, ESP32-S3, C6, H4 и nRF5340 как единственное радио. У них нет A2DP.

---

## 10. Конкретные преимущества в области BT (для позиционирования)

1. **AAC и SBC XQ на передачу.** Tangara, по данным Crowd Supply и CNX, заявляет только SBC; в её релизах до v2.x новых BT-кодеков не видно ([Crowd Supply](https://www.crowdsupply.com/cool-tech-zone/tangara), [релизы](https://codeberg.org/cool-tech-zone/tangara-fw/releases)).
2. **Первый открытый A2DP Source с LDAC на ESP32**, если прототип взлетит. Готовых аналогов не нашёл.
3. **Опциональная плата «Hi-Fi BT»** с aptX HD и Adaptive и меньшим потреблением в BT-режиме.
4. **В v2 Auracast:** одна музыка на несколько наушников сразу.

Для сверки с другим разделом: у Tangara на Crowd Supply указано «200 mW at 250 ohms, ~150 mW at 32 ohms», а не 200 мВт на 32 Ом, как было в прошлом брифе. Сама страница Tangara сейчас в статусе «Not Available».

---

## 11. Цены МК и BT-части

| Позиция | Цена | Источник |
|---|---|---|
| ESP32-WROVER-E-N16R8 | $6.32 | DigiKey |
| ESP32-PICO-MINI-02-N8R2 | $5.64 | LCSC |
| ESP32-S3-WROOM-1-N16R8 | $5.08 | LCSC |
| ESP32-S31-WROOM-3-N16R16V | $8.22, нет в наличии | DigiKey |
| ESP32-S31 Function-CoreBoard-1 | $19.70–20.33 | CNX, DigiKey |
| ESP32-P4NRW32X (чип) | $6.82, нет в наличии | DigiKey |
| Pico 2 W | $7 | Raspberry Pi |
| nRF5340-QKAA | $9.74 | DigiKey |
| STM32H743VIT6 | $16.67 | DigiKey |
| MIMXRT1062DVL6B / Teensy 4.1 | $13.04 / $31.50 | DigiKey, SparkFun |
| FSC-BT1035 / FSC-BT1058 | $9.90 / $13.90 | feasystore |

**Оценка по вариантам:**
- v1 базовый: МК вместе с BT около **$6–7**;
- v1 с платой «Hi-Fi BT»: около **$16–20**;
- v1 с сопроцессором LDAC на Pico 2 W: около **$13–14**;
- v2 на S31: около **$8–9**, когда модуль появится на складе.

---

## 12. Что не удалось проверить

- Реальная работа A2DP Source на ESP32-S31: примеры заявлены, независимых тестов нет.
- Потребление ESP32-S31: таблиц в выдержке из предварительного даташита нет.
- Список наушников с LE Audio на 2026 год.
- Нагрузка LDAC, aptX и AAC 256 кбит/с на классическом ESP32.
- Включены ли ключи aptX в цену Feasycom BT1035 и BT1058.
- Совместимость донглов FiiO с UAC 1.0.
- Умеет ли SBC-энкодер esp_audio_codec Dual Channel с bitpool 38–47.

## RECOMMENDATIONS
- v1: build on the classic ESP32 (ESP32-WROVER-E-N16R8 at $6.32, or WROVER-IE with U.FL for a metal case) using ESP-IDF 6.1 and Bluedroid (Apache-2.0), A2DP Source and AVRCP.
- Roll out codecs in stages: stock SBC 328 kbps, then SBC XQ (Dual Channel, bitpool 38/47, 452/551 kbps) via BT_A2DP_USE_EXTERNAL_CODEC, then AAC via external codec with the esp_audio_codec encoder (the main win for AirPods/Samsung/Sony), then LDAC as an experimental branch.
- Before committing to the LDAC feature, run a 1–2 week prototype: port libldac (Apache-2.0) to ESP32, measure CPU at 660/990 kbps and patch Bluedroid for a vendor SEP (use the cfint sink fork as the reference for the reverse direction).
- Leave a connector/footprint on the board for an optional 'Hi-Fi BT' module FSC-BT1035 (QCC3056, $9.90, aptX/aptX HD/Adaptive) fed from the same I2S as the DAC and controlled over UART AT. Get written confirmation from Feasycom on whether aptX keys are included in the price.
- Do not count on LDAC in Feasycom modules: in Source mode they have no LDAC and no AAC. For LDAC, the only paths are software on the MCU or a Pico 2 W co-processor (USBPods as the proven base).
- Use Wi-Fi on ESP32 only in a separate 'file transfer / OTA' mode with A2DP stopped; avoid SoftAP during BT playback (C1 instability in Espressif's coexistence table).
- Use Bluedroid rather than BTstack on ESP32: BTstack's license is non-commercial, and Raspberry Pi's exception covers only their boards and the RM2 module.
- v2: target ESP32-S31-WROOM-3(U) (BR/EDR + LE Audio + USB 2.0 HS + SDIO + APLL, 320 MHz) once modules are in stock (DigiKey ETA 23.02.2027) and IDF support leaves preview; buy a Function-CoreBoard-1 ($19.70–20.33) now for early A2DP Source and USB HS MSC tests.
- Add Auracast broadcast (one source to several headphones) as a v2 feature on ESP32-S31, but do not make it a dependency in v1.
- Measure power in prototypes: ESP32 A2DP (~100 mA per ESP-FAQ) vs radio off vs an external QCC module in Source role, and build the battery life claims from those measurements.
- Rule out BW16, ESP32-S3/C6/H4 and nRF5340 as the only radio: none of them has A2DP for ordinary headphones.

## OPEN QUESTIONS
- Does A2DP Source on ESP32-S31 work reliably with current IDF master/v6.1 (preview), and what is its current draw during BT streaming? The preliminary datasheet shows no current tables.
- How much CPU do the libldac encoder at 660/990 kbps, aptX (libfreeaptx) and AAC at 256 kbps take on the classic ESP32 at 240 MHz?
- Does the esp_audio_codec SBC encoder support Dual Channel with an arbitrary bitpool (38–47) for SBC XQ, or is libsbc needed? What is the exact license of esp_audio_codec (prebuilt binaries?)?
- Are Qualcomm aptX/aptX HD/Adaptive license keys included in the price of FSC-BT1035 and FSC-BT1058? What is the actual current draw of these modules in A2DP Source mode?
- Which popular headphones (including in the Russia/CIS market) support LE Audio/LC3 and Auracast in 2026? I could not get a reliable list from manufacturer sites.
- Do QCC5181 dongles (FiiO BT11 / AIR LINK) work as UAC 1.0 with espressif/usb_host_uac on ESP32-S31/P4?
- Will Espressif publish a working example of Classic BT (A2DP) on an ESP32-P4 host with ESP32 as the esp-hosted co-processor (issue #249)?
- What is the actual SBC bitpool/bitrate in Tangara firmware v2.x, and have they added AAC? I found no mention in the release notes.
- Can the USBPods firmware (RP2350) be adapted for I2S input from ESP32 so that Pico 2 W can serve as an LDAC co-processor, and how do GPL-3.0 and FDK-AAC combine with the project's license?