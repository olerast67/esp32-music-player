# VERIFY Платформа МК и беспроводные наушники

Reliability: Для характеристик из даташитов и SDK отчёт в целом надёжен: soc_caps, API A2DP, константы SBC, таблица coexistence, цены DigiKey и LCSC, лицензии BTstack, libldac и libfreeaptx, данные Tangara и Feasycom по кодекам подтверждаются первоисточниками почти дословно. Слабые места в выводах, которые влияют на решения. Утверждение об отсутствии таблиц токов у S31 опровергнуто: данные есть и не показывают выигрыша по энергии. Не замечено ограничение AAC-энкодера 160 кбит/с. Сравнение потребления с FSC-BT1058 сделано по цифре для другой роли. Разрешение Sony на LDAC касается смартфонов на Android, а в отчёте обобщено на любые источники. Вопросы квалификации SIG и товарных знаков при продаже наборов раскрыты не полностью. Роль в замере тока ESP32 из FAQ исследователь додумал. Поиск ограничен: лимит WebSearch исчерпан, поэтому проверка сделана через WebFetch первоисточников и поиск по GitHub, а список наушников с LE Audio и LDAC проверить не удалось.

- [refuted] В предварительном даташите ESP32-S31 нет таблиц токов, поэтому посчитать автономию нельзя (раздел 2 и 12 отчёта)
  -> Таблицы в даташите v0.5 есть (5-5…5-10). BT Classic TX (пик): 225 мА при 12 дБм, 185 мА при 6 дБм, 145 мА при 0 дБм, 116 мА при −17.5 дБм; RX 96 мА. Modem-sleep на 320 МГц: 25 мА (оба ядра WAITI, клоки периферии выключены) и 75 мА (включены), 91/147 мА под CoreMark; на 160 МГц 21/70 мА. Light-sleep 0.05–1 мА, deep-sleep 12 мкА. Вывод: по радио S31 не экономичнее классического ESP32, поэтому для автономии v2 выигрыша не будет. (https://documentation.espressif.com/esp32-s31_datasheet_en.html)
- [corrected] В ESP-IDF v6.1 поддержка ESP32-S31 только «preview», и Espressif советует работать от master
  -> В релизе v6.1 действительно сказано «Added preview support for ESP32-S31». Но совета работать от master в релизных заметках нет: он есть на странице developer.espressif.com/hardware/esp32s31 («update to the HEAD of master branch»). Таблица статуса периферии на этой странице по-прежнему не загружается («Loading...»). (https://developer.espressif.com/hardware/esp32s31/)
- [corrected] Независимых отчётов о работе A2DP на ESP32-S31 нет
  -> В роли Source отчётов действительно нет. Зато есть рабочий открытый проект приёмника A2DP на S31: WillyBilly06/ESP32-S31-A2DP-Codecs (N16R16V, форк IDF v6.1 с патченым Bluedroid). Он декодирует LDAC, LHDC v5, aptX/HD/LL, Opus, LC3plus, AAC и SBC. Значит, BR/EDR A2DP на S31 работает, а вендорские SEP в Bluedroid на S31 уже кто-то добавил. Этот форк стоит взять как базу для прототипа Source. (https://github.com/WillyBilly06/ESP32-S31-A2DP-Codecs)
- [corrected] Sony: LDAC отдан в AOSP, производители источников (SRC) ставят его бесплатно, лицензия нужна только для приёмника
  -> Формулировка Sony уже, чем в отчёте: код передан в AOSP, «allowing SRC (Smartphone) manufacturers to install LDAC software for FREE». Речь о смартфонах на Android. Для не-Android DAP прямого разрешения нет. Код libldac под Apache-2.0 (файл MODULE_LICENSE_APACHE2 в AOSP) даёт права на код и патентный грант контрибьютора, так что открытая прошивка юридически защищена. Но логотип и название LDAC на корпусе или в рекламе без соглашения с Sony использовать нельзя. Уточнение: при 44.1 кГц битрейты LDAC 303/606/909 кбит/с, а не 330/660/990. (https://www.sony.co.jp/en/Products/LDAC/)
- [corrected] ESP32 Classic SPP даёт 1400–1590 кбит/с; A2DP MTU по умолчанию 1008 байт
  -> Цифры верны, но в FAQ уточнено, что это «with bi-directional transmitting and receiving simultaneously» и «only for reference». В одну сторону это не пропускная способность, поэтому оценку запаса для LDAC 990 по этим данным делать нельзя. Полезная нагрузка A2DP 1008−12=996 байт. (https://docs.espressif.com/projects/esp-faq/en/latest/software-framework/bt/br-edr.html)
- [corrected] ESP32 при A2DP в среднем 101.26 мА (160 МГц, DFS, light sleep; роль приёмника)
  -> 101.26 мА в среднем и 219.4 мА максимум верны (DFS и light-sleep включены, commit b7159741). Без DFS и light-sleep в среднем 103.03 мА. Роль (Sink или Source) в FAQ не указана, «роль приёмника» додумал исследователь. (https://docs.espressif.com/projects/esp-faq/en/latest/software-framework/bt/br-edr.html)
- [corrected] FSC-BT1058 потребляет <5 мА при воспроизведении, это довод за внешний модуль (разница с ESP32 на порядок)
  -> Цифра <5 мА снята при VBAT 3.3 В, синусе 1 кГц 0 дБ и нагрузке 10 кОм, то есть в роли приёмника с выводом на ЦАП. В роли Source модуль передаёт на Class 1 (+15 дБм typ), и ток будет в разы выше. Кроме того, ESP32 всё равно работает (декодирование FLAC, UI, SD), поэтому экономится только ток радио. Сравнение «на порядок» некорректно. (https://www.feasycom.com/product/fsc-bt1058/)
- [corrected] esp_audio_codec 2.6.2: SBC 9.55% CPU, AAC 12.9% (90 кбит/с), LC3 46.57% на S3; поддерживаются ESP32 и S31; умеет ли SBC Dual Channel с bitpool 38–47 — не проверено
  -> Цифры CPU верны (ESP32-S3R8, 48 кГц стерео). S31 поддерживается с версии 2.5.0. Открытый вопрос отчёта закрыт: SBC-энкодер умеет «mono, dual, stereo, joint stereo», bitpool от 2 до 250, значит SBC XQ реализуем. Главное упущение: AAC-энкодер умеет только «Constant bitrate encoding from 12 Kbps to 160 Kbps», так что AAC 256 кбит/с этим компонентом не получить. Часть кодеков поставляется готовыми .a (папка lib/), лицензии по списку ESP-ADF COPYRIGHT. (https://components.espressif.com/components/espressif/esp_audio_codec/versions/2.6.2/readme)
- [corrected] Квалификация Bluetooth SIG с 01.03.2026: $12,000 для Adopter, $6,000 для Associate; для DIY-наборов вопрос не возникает
  -> Суммы верны. Но утверждение «можно продавать наборы без переговоров» (раздел 3.6 и 8) неполное: продажа наборов с BT-модулем за деньги тоже вывод продукта на рынок, и формально нужна декларация и листинг SIG. Даже с предквалифицированным модулем Espressif платить за Declaration придётся. Бесплатен только вариант, где автор публикует файлы, а пользователь сам покупает модуль. (https://www.bluetooth.com/develop-with-bluetooth/qualification-listing/qualification-listing-fees/)
- [corrected] FiiO BT11 и AIR LINK на QCC5181 передают LDAC, aptX Adaptive, aptX Lossless и LE Audio
  -> На странице AIR LINK подтверждены QCC5181 и передача LDAC, aptX Lossless, aptX Adaptive, aptX, aptX HD и aptX LL. LE Audio и LC3 на странице AIR LINK не упоминаются. LDAC сжимает с потерями, это подтверждено. (https://www.fiio.com/airlink)
- [corrected] ESP32-WROVER-E-N16R8 за $6.32 на DigiKey; PSRAM 8 МБ
  -> Цена $6.32 и 2810 шт. на складе, статус Active; у WROVER-IE-N16R8 тоже $6.32. Но классический ESP32 отображает в адресное пространство только 4 МБ PSRAM («up to 4 MB of virtual addresses»). Остальные 4 МБ доступны только через himem API с переключением банков, а не как обычный heap. Это важно для буферов и базы треков. (https://docs.espressif.com/projects/esp-idf/en/stable/esp32/api-guides/external-ram.html)

CONFIRMED:
- ESP32-S31 объявлен в массовом производстве 27.07.2026 и продаётся через официальный магазин Espressif на AliExpress
- ESP32-S31: BT 5.4 LE с LE Audio и BR/EDR 1/2/3 Мбит/с, USB 2.0 HS OTG, SDIO host на 2 слота, 2×I2S, APLL 120 МГц, PSRAM 16/32 МБ в корпусе (NRV16/NRV32)
- В soc_caps.h для ESP32-S31 включены SOC_BT_CLASSIC_SUPPORTED, SOC_BLE_AUDIO_SUPPORTED, SOC_SDMMC_HOST_SUPPORTED, SOC_USB_OTG_SUPPORTED, SOC_CLK_APLL_SUPPORTED, TDM/PDM, light sleep
- DigiKey: ESP32-S31-WROOM-3-N16R16V за $8.22, на складе 0, 2500 шт. ожидаются 23.02.2027; чип ESP32-S31NRV16 за $6.25
- Пример a2dp_source поддерживает ESP32 и ESP32-S31. Внутренний кодек только SBC, с внешним доступны SBC и AAC
- Внутренний SBC-энкодер Bluedroid: DEFAULT_SBC_BITRATE 328, BTC_A2DP_NON_EDR_MAX_RATE 229, такт 30 мс; в режиме внешнего кодека энкодер не компилируется
- В esp_a2d_mcc_t только sbc_info, m12_info, m24_info, atrac_info; LDAC/aptX без патча Bluedroid не зарегистрировать
- Все известные проекты ESP32 с LDAC/aptX/AAC работают только как приёмники (Sink), A2DP Source с этими кодеками не найден
- USBPods-Pico2W: RP2350 кодирует LDAC 330/660/990, AAC-LC/AAC-ELD, LHDC V5; RP2040 не поддерживается; GPL-3.0; 321 звезда
- FSC-BT1058 в роли Source: SBC, aptX, aptX HD, aptX Adaptive; LDAC, AAC, aptX-LL в Source не поддерживаются
- FSC-BT1035 (QCC3056) — передатчик BT 5.2 с aptX/HD/LL/Adaptive, I2S 8–96 кГц 24 бит, $9.90; aptX требует ключей Qualcomm
- BTstack: только некоммерческое использование; исключение Raspberry Pi только для Pico W, Pico WH, Pico 2 W, Pico 2 WH и RM2
- Всё семейство AmebaD (RTL8720DN/BW16) — только BLE 5.0, без BR/EDR, A2DP невозможен
- У ESP32-S3 нет APLL: источники I2S только PLL_F160M, PLL_D2, XTAL, внешний MCLK
- Coexistence: BR/EDR Connected + STA Connected = Y; SoftAP Connecting/Connected = C1; период >100 мс
- ESP-BLE-AUDIO на S31 в статусе preview: все роли BAP, CAP, VCP, TMAP, PBP, HAP; OTP/OTS нет
- ESP32-H4: 2×RISC-V 96 МГц, 384 КБ, BLE 5.4 LE Audio, только сэмплы с 27.03.2026
- Tangara: ESP32-WROVER-E + SAMD21, только SBC, 16 бит 44.1/48 кГц, «200 mW at 250 ohms, ~150mW at 32 ohms», Not Available; в релизах новых BT-кодеков нет
- Issue #249 в esp-hosted-mcu (пример Wi-Fi + Classic BT + BLE с ESP32 как сопроцессором) открыт 28.09.2026
- Патенты aptX частично истекли (EP0400755B1, US9398620B1), EP0398973B1 отозван; libfreeaptx под LGPL-2.1+ (форк libopenaptx 0.2.0)

OMISSIONS:
- AAC-энкодер esp_audio_codec работает только в CBR 12–160 кбит/с. iPhone и Android обычно шлют 256 кбит/с, так что «AAC как главный шаг» на этом компоненте даст 160 кбит/с, и неизвестно, будет ли это лучше SBC 328 или SBC XQ. Альтернатива FDK-AAC несовместима с GPL, и для коммерческих продаж нужна патентная лицензия на AAC (Via LA). Патентные лицензии на AAC в отчёте вообще не рассмотрены.
- В даташите S31 v0.5 уже есть таблицы токов: BT Classic TX 145 мА при 0 дБм, RX 96 мА, modem-sleep 25–75 мА на 320 МГц. По радио S31 не экономичнее ESP32, так что v2 автономию не улучшит.
- Классический ESP32 отображает только 4 МБ PSRAM, остальное доступно через himem. Для N16R8 это надо учесть или брать N16R4/N8R8.
- Готовый открытый приёмник A2DP на S31 с LDAC, LHDC, aptX и LC3plus (WillyBilly06/ESP32-S31-A2DP-Codecs, форк IDF 6.1) доказывает, что BR/EDR на S31 работает и что вендорские SEP в Bluedroid уже патчили. Это прямая база для прототипа Source, отчёт её не заметил.
- Нет проверки, какие наушники вообще принимают LDAC, aptX HD и Adaptive, AAC и LE Audio. AirPods принимают только AAC и SBC, Sony — LDAC, AAC и SBC, у Qualcomm-TWS aptX Adaptive, у Samsung свой SSC. Без такой матрицы нельзя выбрать приоритет кодеков.
- Задержка и синхронизация видео не обсуждаются. Для плеера это некритично, но для режима «USB DAC» или Bluetooth-трансмиттера от ПК важно.
- Не разобран режим работы плеера как USB DAC или BT-трансмиттер для ПК и телефона. На S31 с USB HS это реальная фишка, и готовая база уже есть в USBPods.
- Регуляторные вопросы при продаже наборов: FCC, CE, ЕАС для России и СНГ. Модули Espressif имеют сертификаты FCC и CE, но готовое устройство или набор требует своей декларации, а для ЕАЭС нотификации ФСБ на радиомодуль.
- Товарные знаки: логотипы Bluetooth, LDAC, aptX и Hi-Res Audio Wireless нельзя ставить на корпус и в рекламу без лицензии. Для YouTube-продвижения это нужно оговорить.
- Нет оценки работы LDAC в режиме Best Effort: на практике соединение часто падает до 330 кбит/с, а 990 требует хорошего эфира. Wi-Fi и корпус ухудшают ситуацию.
- Для FSC-BT1035 не проверены потребление, AT-команды (перенесены из руководства BT1026) и возможность передачи без ключей Qualcomm (что останется: SBC и базовый aptX?).
- Режим внешнего кодека отключает встроенный SBC. Значит, приложение должно само реализовать SBC и его переключение с AAC при согласовании с разными наушниками. Это заметный объём работы, в плане он не оценён.

WRONG RECS:
- «AAC через esp_audio_codec — главный шаг для AirPods/Samsung/Sony»: энкодер ограничен 160 кбит/с CBR, есть бинарные .a и вопрос патентов AAC. Приоритет стоит поставить так: сначала SBC XQ (энкодер esp_audio_codec подтверждённо умеет dual channel и bitpool до 250), AAC вторым с замером качества на 160 кбит/с или поиском другого энкодера.
- Довод за FSC-модуль по автономии («<5 мА против 101 мА, разница на порядок») некорректен: у Feasycom цифра дана для режима приёмника на нагрузку 10 кОм, а в роли Source на Class 1 ток выше, и ESP32 при этом всё равно работает. Нельзя обещать, что BT-режим с модулем «приближается к проводному», пока нет замеров.
- «Плата Hi-Fi BT с aptX HD/Adaptive за $9.90» может не дать обещанного: судя по странице, ключи aptX HD получают у Qualcomm отдельно, а частное лицо их не получит. Сначала нужен письменный ответ Feasycom, и только потом это можно писать в преимуществах.
- «Bluedroid под Apache-2.0 позволяет продавать наборы без переговоров»: лицензия стека — только часть вопроса. Продажа устройств и наборов с Bluetooth требует декларации SIG ($12k/$6k) и сертификации радио. Для чисто open-source публикации без продаж это неважно.
- v2 «ждать склада DigiKey до 23.02.2027»: чип и платы S31 уже продаются на AliExpress, есть рабочий проект A2DP на S31. Прототип v2 можно начинать сейчас, но ожидать от S31 выигрыша в автономии не стоит, по таблицам даташита его нет.
- Выбор ESP32-WROVER-E-N16R8 «ради 8 МБ PSRAM» неоптимален: напрямую доступно 4 МБ, остальное только через himem.
- Оценка автономии «ESP32 BT около 16–18 ч от 2000 мА·ч» опирается на замер FAQ неизвестной роли и без учёта ЦАП, усилителя, экрана, SD и КПД преобразователя. Реальная цифра будет ниже, её нужно мерить.