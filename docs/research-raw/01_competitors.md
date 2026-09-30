# Аналоги и рынок

# Аналоги и рынок: open-source DAP на ESP32 (состояние на 30.09.2026)

## 0. Главное

1. **Tangara сейчас не купить.** К июлю 2025 года собрали около 1300 штук, после этого команда ушла на паузу: «Tangara will be unavailable for a while», предзаказы не принимают ([апдейт Crowd Supply](https://www.crowdsupply.com/cool-tech-zone/tangara/updates/shipping-news-and-more)). Прошивка жива: последний релиз v2.1.0 вышел 23.02.2026, последний коммит 17.08.2026 ([Codeberg](https://codeberg.org/cool-tech-zone/tangara-fw/releases)). Но на странице продукта по-прежнему написано: 16 бит, 44.1/48 кГц, только SBC ([Crowd Supply](https://www.crowdsupply.com/cool-tech-zone/tangara)).
2. **Готовых открытых плееров с Bluetooth-аудио (A2DP) кроме Tangara я не нашёл.** Новые DIY-проекты 2023–2026 годов (RHYTHM, JPL.mp3, Music32-V2, musesp) собраны на ESP32-S3, а у S3 нет Classic BT. Echo от разработчика Rockbox собран на STM32H7 и тоже без BT.
3. **По цене и аналоговым характеристикам дешёвый Китай не обойти.** Snowsky Echo Mini стоит около $50 и имеет шумовую полку 0.8 мкВ и 250 мВт на балансном выходе ([FiiO](https://www.fiio.com/echomini_parameters)). HiBy R1 стоит $69 и передаёт LDAC и aptX ([HiBy](https://store.hiby.com/products/hiby-r1)). Соревноваться с ними надо открытостью, ремонтопригодностью, Bluetooth, удобством и функциями, а не ценой.
4. **Главные жалобы на рынке:** нет gapless, SBC-only, лимиты медиатеки, медленная индексация, баги прошивок, разряд в режиме ожидания у Android-плееров, нет приёма по BT, нет PEQ на высоких частотах дискретизации, закрытость и брошенные устройства (раздел 4).
5. **Рынок растёт.** Поиск iPod Classic на eBay вырос на 25% (январь–октябрь 2025 к 2024), цены на iPod на 60% выше, чем в 2023 ([BGR со ссылкой на Axios/NYT](https://www.bgr.com/2158017/ipods-making-comeback-thanks-to-gen-z-loophole/)). В r/DigitalAudioPlayer около 106 тыс. участников ([reddapi](https://reddapi.dev/subreddits/digitalaudioplayer/insights)).

---

## 1. Открытые проекты-плееры

### 1.1 Tangara (Cool Tech Zone): полное состояние

**Железо и заявленные характеристики** ([Crowd Supply](https://www.crowdsupply.com/cool-tech-zone/tangara)):

| Параметр | Значение |
|---|---|
| Цена | $249 плюс доставка ($8 США, $18 мир) |
| Статус | «Not Available», заказы не принимают |
| SoC | ESP32-WROVER-E (2×240 МГц, 520 КБ + 8 МБ PSRAM, 16 МБ flash), сопроцессор SAMD21 (USB, заряд, питание) |
| ЦАП / усилитель | WM8523 / INA1620 |
| Мощность | на странице написано «200 mW at 250 ohms, ~150mW at 32 ohms». **В прошлом штурме было 200 мВт на 32 Ом, это ошибка: на 32 Ом около 150 мВт** |
| THD+N / SNR | <0.03% / 106 дБ(A) |
| Аккумулятор | 2200 мА·ч, JST, «обычно >20 ч» |
| Память | 16 МБ встроенной, SDXC до 2 ТБ |
| Форматы | WAV, MP3, FLAC, Opus, Vorbis; ALAC добавили в v1.4.0 |
| Выход | 16 бит 44.1/48 кГц, хотя ЦАП умеет 24/192 |
| BT | только SBC; в апреле 2024 добавили «48 kHz SBC-XQ» ([апдейт](https://www.crowdsupply.com/cool-tech-zone/tangara/updates/our-new-forum-pcb-revisions-case-improvements-firmware-features-and-other-developments)) |
| Управление | емкостное колесо 1.6", 2 боковые кнопки, переключатель блокировки, вибромотор ERM |
| Экран | 1.8" TFT 160×128 |
| Вес / размеры | 150 г, 57×101×22 мм |
| Тираж | около 1300 шт. ([апдейт июль 2025](https://www.crowdsupply.com/cool-tech-zone/tangara/updates/shipping-news-and-more)), сбор на Crowd Supply «3,212% funded» |

**Прошивка 2025–2026** ([Codeberg releases](https://codeberg.org/cool-tech-zone/tangara-fw/releases), [стр. 2](https://codeberg.org/cool-tech-zone/tangara-fw/releases?page=2)):

| Версия | Дата | Что появилось |
|---|---|---|
| v1.0.0 | 11.10.2024 | первый стабильный релиз |
| v1.1.2 | 17.01.2025 | gapless для MP3, жёсткий сброс |
| v1.2.x | янв–фев 2025 | переделали тактильную отдачу, TTS, исправления BT |
| v1.4.0 | 08.08.2025 | ALAC (m4a), ESP-IDF 5.5 |
| v1.4.1 | 05.09.2025 | новые жесты колеса, ускорили FLAC-декодер, шрифт с дополнительными глифами |
| v1.5.0 | 20.10.2025 | сохранение очереди как плейлиста, инкрементальная индексация |
| v2.0.0 | 13.12.2025 | быстрее загрузка, LittleFS, контекстное меню, «забыть BT-устройство», меньше заиканий |
| v2.1.0 | 23.02.2026 | индекс «Tracks By Directory», исправления |

- **24 бит и hi-res:** ни в одной версии до v2.1.0 в заметках о релизах их нет. Страница продукта всё так же пишет 16 бит 44.1/48 кГц.
- **BT-кодеки:** SBC и SBC-XQ. AAC, aptX и LDAC не появились. В трекере есть открытый запрос на AirPlay (#464).
- **Сообщество:** в репозитории 1418 коммитов, 87 звёзд, 45 форков ([Codeberg](https://codeberg.org/cool-tech-zone/tangara-fw)); открытых issues 139, закрытых 140 ([issues](https://codeberg.org/cool-tech-zone/tangara-fw/issues)). Сайт cooltech.zone и форум во время проверки отдавали 502.

**Известные проблемы по отзывам владельцев:**

| Проблема | Источник |
|---|---|
| Bluetooth «essentially doesn't work», сбои с AirPods и рядом моделей | [Amanda Stjerna, февраль 2026](https://amandastjerna.se/blog/tangara/) |
| Частые вылеты с повреждением базы; USB Mass Storage «deeply broken»; медленная перестройка базы на устройстве; нет обложек | там же |
| «Over a dozen» вылетов за два дня; BT заикается, радиус около 4 м; диакритика отображается квадратами; колесо нетактильное, вслепую пользоваться неудобно; джек сверху; шипение на средних вкладышах | [Ondrovo, апрель 2025](https://www.ondrovo.com/a/20250412-tangara-impressions/) |
| Выпадение SD-карты при движении | issue #459 ([Codeberg](https://codeberg.org/cool-tech-zone/tangara-fw/issues)) |
| Позитив: 8–9 ч непрерывной игры, заряд ещё остаётся; BT с Grado GW100x подключился без проблем | [Jason Gullickson](https://jasongullickson.com/tangara-first-impressions.html) |
| Разбор схемы до релиза: линейный стабилизатор AP7365 позволяет использовать примерно 3/4 ёмкости (это оценка автора); линейный зарядник MCP73871 греется; на схеме аккумулятор 1000 мА·ч против 2200 в маркетинге; два MCU и компоненты от одного поставщика повышают риск | [halestrom](https://halestrom.net/darksleep/blog/053_tangara/) |

Вывод по Tangara: концепция работает, спрос есть (около 1300 штук по $249). Слабые места: Bluetooth, стабильность, USB через сопроцессор, 16 бит, цена, сейчас устройство нельзя купить.

### 1.2 Echo (amachronic): открытое железо под Rockbox
- STM32H743 на 480 МГц в Rev1, STM32H7R3 в Rev2; кодек TLV320AIC3104 до 96 кГц; сменный аккумулятор BL-5C около 1000 мА·ч; microSD; лицензия CERN-OHL-S v2; 279 звёзд. Rev1 механически неудачная, Rev2 не закончена, порт Rockbox «far from usable». Bluetooth нет ([GitHub](https://github.com/amachronic/echoplayer)).
- На HN (апрель 2025) просили колесо прокрутки и аккумулятор 18650 ([HN](https://news.ycombinator.com/item?id=43777677)). На Lobsters первый вопрос был «Aw, no Bluetooth?» ([Lobsters](https://lobste.rs/s/lwrpus/echo_open_hardware_music_player)).

### 1.3 Rockbox
- Версия 4.0 вышла в апреле 2025, первый релиз с 2019 года. Все цели собираются одним GCC 4.9.4, заявлено 83 устройства ([LWN](https://lwn.net/Articles/1016207/)). Из устройств, которые ещё выпускаются, Hackaday называет только AIGO EROS Q/K ([Hackaday](https://hackaday.com/2025/04/19/rockbox-4-0-released/)). Surfans F20 является его клоном.
- Разработка активная: коммиты идут до 30.09.2026 ([GitHub mirror](https://github.com/Rockbox/rockbox/commits/master)). Новые нестабильные порты: **HiBy R1 и R3ProII (28.12.2025)**, Hidizs AP80 PRO MAX (14.08.2026), Anbernic RG Nano, 3DS ([новости сайта](https://raw.githubusercontent.com/Rockbox/www/master/index.t)). Страница порта HiBy закрыта антиботом, поэтому что там работает, я не проверил.
- Ограничение: Bluetooth и USB-аудио в Rockbox нет, и пользователи возвращаются ради них на стоковую прошивку ([Lobsters](https://lobste.rs/s/8lxlev/rockbox_4_0_released)). Сильные стороны: gapless, эквалайзер, пресеты AutoEQ в .cfg ([head-fi](https://www.head-fi.org/threads/discoprojoe%E2%80%99s-rockbox-eq-presets-version-5-1-complete-user-guide.875507/), [rockbox-eq-presets](https://github.com/blockfeed/rockbox-eq-presets)).

### 1.4 ESPuino и TonUINO (детские и RFID-плееры, это соседняя ниша)
- **ESPuino:** ESP32-WROVER, RFID, веб-интерфейс с загрузкой файлов, BT A2DP sink и source, MQTT, веб-радио; GPL-3.0; 427 звёзд ([GitHub](https://github.com/biologist79/ESPuino)). Проект показывает, что загрузка файлов по Wi-Fi через браузер и BT source на ESP32 работают в реальных устройствах.
- **TonUINO-TNG:** Arduino и DFPlayer Mini (MP3-модуль), RFID-карты; GPL-3.0; версия v3.3.3 от 17.09.2026 ([GitHub](https://github.com/tonuino/TonUINO-TNG)). О hi-fi речи нет.

### 1.5 Другие DIY-плееры 2023–2026

| Проект | MCU / аудио | BT-аудио | Статус |
|---|---|---|---|
| RHYTHM ([hackaday.io](https://hackaday.io/project/206597-rhythm), [hackster](https://www.hackster.io/probablyharmless1231/rhythm-open-source-hi-res-music-player-b07842)) | ESP32-S3 N16R8, ES9038Q2M, 2×TPA6132A2, заявлено 32 бит/192 кГц, EQ | нет | прототип, сентябрь 2026 |
| JPL.mp3 ([Hackaday, 08.2025](https://hackaday.com/2025/08/01/diy-mp3-player-inspired-by-the-ipod/)) | ESP32-S3, PCM5102, база SQLite, механическое колесо, поля для классики | нет | единичный |
| Music32-V2 ([hackaday.io](https://hackaday.io/project/192376-music32-v2-portable-music-player/details)) | ESP32-S3, ES8327 (24/96), 2500 мА·ч, колесо | нет; автор пишет, что для BT в V3 нужна смена MCU | WIP с 2023 |
| musesp ([GitHub](https://github.com/shlokdee/musesp)), esp32-dap ([GitHub](https://github.com/nellahonusova/esp32-dap)) | ESP32-S3, I2S-ЦАП (PCM5102A) | нет | ранние, 5 коммитов, 2 звезды |
| RPi_Pico_WAV_Player ([GitHub](https://github.com/elehobica/RPi_Pico_WAV_Player)) | RP2040/RP2350, WAV до 24/192 | нет | работает, только WAV |
| teensy_audio_player ([GitHub](https://github.com/jcj83429/teensy_audio_player)) | Teensy 4.1: MP3/AAC/FLAC/Opus | нет | хобби |
| Loud ESP ([Crowd Supply](https://www.crowdsupply.com/audio-and-music)) | ESP32 аудио-платформа для разработки с тачскрином | не проверено | в наличии |

**Вывод:** из открытых проектов только Tangara даёт BT-аудио на обычные наушники, и его сейчас не продают. Все свежие ESP32-S3-проекты работают только по проводу.

---

## 2. Коммерческие DAP 2024–2026

| Модель | Цена, USD | ЦАП | Мощность 32 Ом SE / BAL | Батарея / время | Память | BT передача (приём) | ОС / открытость |
|---|---|---|---|---|---|---|---|
| Snowsky Echo Mini | 49.99–52.99 ([HiFi Oasis](https://www.hifioasis.com/reviews/snowsky-echo-mini-review/)) | CS43131×2 на [странице параметров](https://www.fiio.com/echomini_parameters); на [промо-странице](https://www.fiio.com/echomini) указан ES9068AS×2, видимо это ревизия | 100 / 250 мВт | 1100 мА·ч, заявлено 15 ч, в тесте 10–13 ч | 512 МБ или 8 ГБ + microSD до 256 ГБ | только SBC, BT 5.3 (нет) | закрытая RTOS |
| Snowsky Echo Nano | 49.99 ([hifihub](https://www.hifihub.com.br/en/product-launches/snowsky-echo-nano-release-date-and-specs-revealed)) | CS43131 | 120 мВт | н/д | microSD | н/д | закрытая |
| Snowsky Echo | от €79 ([Notebookcheck](https://www.notebookcheck.com/FiiO-SnowSky-Echo-startet-als-79-Euro-Musikplayer-mit-Retro-Metallgehaeuse.1242255.0.html)) | CS43198×2 | 260 мВт | 14 ч | microSD до 256 ГБ | только SBC | закрытая |
| HiBy R1 | 69, было 85 ([HiBy](https://store.hiby.com/products/hiby-r1)) | CS43131 | около 101 мВт ([headphonezone](https://www.headphonezone.in/products/hiby-r1)) | 1150 мА·ч, 15 ч, в тесте 12–14 ч ([HiFi Oasis](https://www.hifioasis.com/reviews/hiby-r1-review/)) | только microSD до 2 ТБ | LDAC, aptX (только TX), AAC, SBC; **приёма нет** | HiBy OS (Linux), закрытая; есть нестабильный порт Rockbox |
| HiBy R3 II 2025 | 179 ([HiBy](https://store.hiby.com/products/hiby-r3-ii-2025)) | ES9219C×2 | до 340 мВт | 2000 мА·ч (R3 II) | microSD | LDAC и др. | HiBy OS |
| HiBy R4 | 249 ([HiBy](https://store.hiby.com/products/hiby-r4)) | ES9018C2M×4 | до 525 мВт BAL (класс A) | 4500 мА·ч | 32 ГБ + microSD | LDAC и др. | Android 12 |
| Shanling M0 Pro | 129 ([Shanling](https://en.shanling.com/article-IntroM0Pro.html)) | ES9219C×2 | 90 / 236 мВт | 650 мА·ч, 14.5 ч | microSD до 2 ТБ | LDAC, aptX, AAC, SBC (приём LDAC/AAC/SBC) | закрытая |
| Shanling M1 Plus | 209 ([Headfonia](https://www.headfonia.com/shanling-m1-plus-review/)) | ES9069Q | 195 / 660 мВт | 2100 мА·ч, 12.5 ч SE | microSD | LDAC и aptX HD в обе стороны, Wi-Fi, AirPlay | закрытая |
| FiiO JM21 | 199.99 ([Headfonics](https://headfonics.com/fiio-jm21-review/)) | CS43198×2 | 245 / 700 мВт ([FiiO](https://www.fiio.com/jm21)) | 2400 мА·ч, 12.5 ч SE / 9.5 ч BAL | 32 ГБ (22 доступно) + microSD | SBC/AAC/aptX/aptX HD/LHDC/LDAC (приём SBC/AAC/LDAC) | Android 13 |
| Sony NW-A306 | 349.99 ([PR Newswire](https://www.prnewswire.com/news-releases/sony-electronics-unveils-two-new-walkman-with-enhanced-sound-quality-and-longer-battery-life-including-the-nw-zx707-premium-walkman-301731408.html)) | S-Master HX | 35 мВт на 16 Ом | 36 ч FLAC 44.1, около 10 ч с LDAC ([What Hi-Fi](https://www.whathifi.com/reviews/sony-nw-a306)) | 32 ГБ + microSD | SBC/AAC/aptX HD/LDAC | Android 12; в ряде регионов снимают с продаж ([Walkman Blog](https://thewalkmanblog.com/2026/09/10/three-new-sony-walkman-models-certified/)) |
| Sony NW-ZX707 | 899.99 | S-Master HX | н/д | 25 ч FLAC 44.1 | 64 ГБ | LDAC и др. | Android 12; на замену ожидается NW-ZX900 (сертификация 09.2026) |
| Surfans F20 | 123.99 ([Surfans](https://www.surfans.net/products/surfans-f20)) | ES9018K2M | 70 мВт | 1500 мА·ч | microSD до 512 ГБ | LDAC, aptX, BT 5.2 (двусторонний) | закрытая; **поддерживается Rockbox** |
| Surfans F28 | 179 ([Surfans](https://www.surfans.net/products/surfans-f28)) | ES9018K2M×2 | 125 / 450 мВт | 2500 мА·ч, около 12 ч | 128 ГБ по [листингу Amazon](https://www.amazon.com/Surfans-HiFi-Music-Player-128GB/dp/B0F845MM41) + microSD до 512 ГБ | LDAC, aptX | не Android, закрытая |
| TempoTec V3 | около 200 ([Headfonics](https://headfonics.com/tempotec-v3-review/)) | AK4493SEQ×2 | 330 / 610 мВт | 3500 мА·ч | microSD | BT 5.1 | закрытая |
| TempoTec V6 | около 300 | AK4493SEQ×2 | 330 / 610 мВт | 4500 мА·ч, 9 ч BAL high gain ([TempoTec](https://www.tempotec.net/pages/tempotec-v6-details)) | microSD | LDAC/AAC/UAT/aptX/aptX HD/SBC | **Android 8.1** |
| Ruizu X02 | около 20–22 ([AliExpress](https://www.aliexpress.com/w/wholesale-ruizu-x02-mp3-player.html)) | н/д | н/д | заявлено до 80 ч | 4–32 ГБ + microSD до 128 ГБ | нет (у X02B BT 5.3) | закрытая |
| AGPTEK A09X | цену не нашёл | н/д | н/д | 500 мА·ч: 48 ч по проводу / **6.5 ч по BT** ([Amazon](https://www.amazon.com/Bluetooth-AGPTEK-Portable-Lossless-Recorder/dp/B0B6FMHNT1)) | 32 ГБ + до 128 ГБ | BT 5.3, кодеки не указаны | закрытая |

### 2.1 iPod и моды (iFlash + Rockbox + Bluetooth)

| Компонент | Цена | Источник |
|---|---|---|
| iPod Classic/Video б/у | $80–250, отдельные экземпляры до $600; цены на 60% выше, чем в 2023 | [BGR/NYT](https://www.bgr.com/2158017/ipods-making-comeback-thanks-to-gen-z-loophole/) |
| iFlash-Solo / uDUAL / Quad | $33 / $40 / $42 | [iflash.xyz](https://www.iflash.xyz/store/iflash-quad/) |
| BT-передатчик в dock-разъём Kokkia i10s (BT 5.0) / i10 Pro (aptX) | $119.99 / $139.99 | [EOE](https://eoe.works/collections/bluetooth-transmitters-for-apple-ipod) |
| Задняя крышка с USB-C и встроенным BT 5.2 | $169.99, нет в наличии | там же |
| Готовые модифицированные iPod (2 ТБ, BT, большой аккумулятор) | «from around $239» | [сводка по запросу](https://www.accio.com/business/trending-ipod-classic), источник слабый |
| Прошивка | Rockbox или форк Rockpod (MFi digital out, Cover Flow), в прошивке BT нет | [Rockpod](https://github.com/nuxcodes/rockpod) |

Итог: iPod с модами обходится в $150–400, требует пайки, донор старый, Bluetooth работает через отдельный модуль-передатчик, а не через прошивку.

---

## 3. Спрос и аудитория

- Около 1300 Tangara продано по $249 при сборе «3,212% funded». Это прямое доказательство, что открытый плеер за $250 покупают ([Crowd Supply](https://www.crowdsupply.com/cool-tech-zone/tangara)).
- Бум iPod у зумеров: поиск iPod Classic на eBay +25%, листингов iPod на eBay +30% в 2025 году. Мотивы: нет уведомлений, нет алгоритмов и рекламы, работает офлайн, можно в школе, где запрещены смартфоны ([BGR](https://www.bgr.com/2158017/ipods-making-comeback-thanks-to-gen-z-loophole/)).
- r/DigitalAudioPlayer: около 106 тыс. участников ([reddapi](https://reddapi.dev/subreddits/digitalaudioplayer/insights)).
- На HN под Tangara пишут, что дешёвые китайские плееры «frequently malfunction»: пропускают треки, теряют метаданные ([HN](https://news.ycombinator.com/item?id=38704037)).

---

## 4. На что жалуются пользователи

Reddit напрямую не открывается (блок на fetch), поэтому жалобы собраны из обзоров, Head-Fi, HN и Lobsters.

| Жалоба | Примеры и источники | Как закрываем |
|---|---|---|
| Нет gapless | Echo Mini: на момент обзора пауза около 0.5 с между треками ([HiFi Oasis](https://www.hifioasis.com/reviews/snowsky-echo-mini-review/)), позже появился gapless с огрехами (форум Head-Fi, со слов); у Tangara gapless только для MP3 с v1.1.2 | gapless для всех форматов с первого дня |
| Только SBC, нет AirPods | Echo Mini, Echo, Tangara | SBC-XQ, затем aptX и AAC (раздел 5) |
| Лимиты и кривая медиатека | Echo Mini: максимум 8192 трека, название трека берётся из имени файла, нет M3U, плейлисты не выгрузить ([HiFi Oasis](https://www.hifioasis.com/reviews/snowsky-echo-mini-review/)); HiBy R1: Album Artist показывает треки, UI тормозит на больших библиотеках ([HiFi Oasis](https://www.hifioasis.com/reviews/hiby-r1-review/)); NW-A306 по несколько минут «recreating database» ([owsiak](https://www.owsiak.org/sony-nw-a306-review/)) | индекс считается на ПК или в фоне, поддержка M3U, без лимитов |
| Медленная индексация и падения базы | Tangara ([Stjerna](https://amandastjerna.se/blog/tangara/), [Ondrovo](https://www.ondrovo.com/a/20250412-tangara-impressions/)) | индексатор на ПК (скрипт) плюс инкрементальный на устройстве |
| Разряд в ожидании и медленный старт (Android) | NW-A306: за ночь «half of the power is gone» ([owsiak](https://www.owsiak.org/sony-nw-a306-review/)) | deep sleep ESP32 и настоящее выключение |
| Устаревший Android | TempoTec V6 на Android 8.1 ([TempoTec](https://www.tempotec.net/pages/tempotec-v6-details)) | нет Android; открытая прошивка, которую может поддерживать сообщество |
| BT съедает батарею | AGPTEK A09X: 48 ч по проводу против 6.5 ч по BT | отдельный замер и оптимизация BT-режима |
| PEQ с ограничениями | HiBy R1: MSEB/PEQ только до 96 кГц ([HiBy guide](https://guide.hiby.com/en/docs/products/audio_player/hiby_r1/guide/)); Echo Mini: 5 полос, до 16 бит ([HiFi Oasis](https://www.hifioasis.com/reviews/snowsky-echo-mini-review/)); FiiO Music без полноценного PEQ ([head-fi](https://www.head-fi.org/threads/looking-for-a-dap-with-a-parametric-eq.952550/)) | PEQ на биквадах и импорт AutoEQ из файла |
| Нет приёма по BT и нет USB-ЦАП | HiBy R1 не работает как BT-приёмник и USB-ЦАП ([поиск по отзывам](https://www.headphonezone.in/products/hiby-r1)) | режим A2DP sink на ESP32 |
| Шипение на чувствительных IEM | Tangara: у SNR 106 дБ отзыв отмечает шум на средних вкладышах ([Ondrovo](https://www.ondrovo.com/a/20250412-tangara-impressions/)); общий разбор на [Head-Fi](https://www.head-fi.org/threads/whats-that-idiot-castleofargh-always-talking-about-a-dap-hissing-i-cant-hear-a-thing.777273/) | режим low gain и опубликованные замеры шума |
| Неудобное управление | колесо Tangara нетактильное; у Echo Mini одни кнопки на всё с разной длиной нажатия; Echo (amachronic) критикуют за d-pad | физические кнопки плюс энкодер с щелчками |
| Хрупкость и SD | у Tangara выпадает SD, отказал картридер | push-push слот, крепление, фиксация крышкой |
| Кириллица | у Tangara диакритика отображается квадратами ([Ondrovo](https://www.ondrovo.com/a/20250412-tangara-impressions/)); как дешёвые плееры показывают теги в CP1251, я не проверял | шрифт с кириллицей и автоопределение CP1251 |
| Закрытость и брошенные модели | NW-A306 и ZX707 снимают с продаж ([Walkman Blog](https://thewalkmanblog.com/2026/09/10/three-new-sony-walkman-models-certified/)); Rockbox портируют на сток с опозданием на годы | открытая прошивка и схема |

---

## 5. Технические рамки для преимуществ на ESP32

- **ESP-IDF v6.1, A2DP:** поддерживаются SBC и AAC. В режиме `BT_A2DP_USE_EXTERNAL_CODEC` стек только транспортирует данные, а закодированные кадры отдаёт приложение ([docs](https://docs.espressif.com/projects/esp-idf/en/stable/esp32/api-reference/bluetooth/esp_a2dp.html)). Значит, для AAC нужен свой кодер (вопрос лицензии), aptX и LDAC стоковый стек не даёт.
- **Энтузиасты уже декодируют LDAC, aptX и aptX HD на ESP32-WROOM в режиме sink** на пропатченном ESP-IDF 5.5.2 (MIT, libldac-dec, libfreeaptx). Для LDAC нужно около 40 КБ свободной кучи, на 96 кГц бывают заикания ([GitHub](https://github.com/WillyBilly06/ESP32-A2DP-SINK-WITH-CODECS-UPDATED)). Есть такой же проект на ESP32-S31 с LDAC, LHDC v5 и LC3plus, но только sink и с кодеками вендоров ([GitHub](https://github.com/WillyBilly06/ESP32-S31-A2DP-Codecs)).
- **Проектов A2DP source (передача на наушники) с aptX или LDAC на ESP32 на GitHub не нашлось** ([поиск](https://github.com/search?q=esp32+a2dp+source+ldac+OR+aptx+encoder&type=repositories)). Если сделать, это будет первым публичным решением.
- **libfreeaptx:** кодер и декодер aptX и aptX HD, LGPL-2.1+ ([GitHub](https://github.com/regularhunter/libfreeaptx)). Библиотека ESP32-A2DP: Apache 2.0, 2.8 тыс. звёзд, source и sink, SBC и AAC ([GitHub](https://github.com/pschatzmann/ESP32-A2DP)).
- На классическом ESP32 нет USB, поэтому USB-ЦАП и USB Mass Storage без дополнительной микросхемы не сделать. Tangara добавила ради этого SAMD21, и MSC у неё работает плохо.

---

## 6. Пустая ниша

Открытый плеер, который можно собрать самому:
1. **с нормальным Bluetooth**: A2DP к любым наушникам, кодеки лучше SBC, стабильное переподключение;
2. **с честным проводным 24-бит выходом** и опубликованными замерами;
3. **с физическими кнопками** для управления вслепую;
4. **без больных мест Tangara**: база, USB, линейное питание, хрупкий слот SD;
5. **с понятной ценой BOM** заметно ниже $249, в продаже или в сборке у автора;
6. **с русским интерфейсом**.

Сейчас такое место на рынке никто не занимает. Tangara не продаётся и застряла на 16 битах и SBC. Echo без BT и не закончен. ESP32-S3-проекты без BT. Коммерческие плееры закрыты.

---

## 7. Преимущества, реально достижимые на ESP32

Уровни достижимости: A = есть рабочие примеры на ESP32; B = технически вероятно, нужен прототип; C = под вопросом.

| # | Преимущество | У кого нет | Достижимость |
|---|---|---|---|
| 1 | Проводной выход 24 бит до 96 кГц (I2S, APLL на ESP32 для сеток 44.1 и 48) | Tangara (16/48) | A/B |
| 2 | BT: SBC-XQ с первого дня, затем aptX и aptX HD через libfreeaptx | Tangara, Echo Mini, Echo, Snowsky Echo (SBC) | B (нужен замер CPU) |
| 3 | AAC по BT (для AirPods) через external codec ESP-IDF 6.1 | те же | B/C (лицензия и CPU) |
| 4 | Режим BT-приёмника: плеер работает как BT-ЦАП для телефона | HiBy R1, Echo Mini, Tangara | A (A2DP sink штатно есть у ESP32) |
| 5 | Gapless для FLAC, Opus, MP3, ALAC | Echo Mini (на момент обзора), Tangara (только MP3) | A/B |
| 6 | PEQ до 10 полос и импорт AutoEQ из файла на SD (совместимо с .cfg Rockbox) на всех частотах | Echo Mini (5 полос), HiBy R1 (≤96 кГц), Tangara | A/B |
| 7 | Индекс медиатеки на ПК (скрипт) плюс инкрементальный на устройстве, без лимита в 8192 трека, M3U | Echo Mini, Tangara | A |
| 8 | Загрузка музыки по Wi-Fi через браузер (drag-and-drop) и синхронизация с домашним сервером | Tangara (MSC сломан), Echo Mini | A (есть у ESPuino) |
| 9 | OTA-обновление по Wi-Fi с резервным разделом, чтобы нельзя было «окирпичить» | Echo Mini (прошивка через файл) | A |
| 10 | Физические кнопки и энкодер с щелчками, блокировка, управление вслепую | Tangara (сенсорное колесо) | A |
| 11 | Сменный стандартный аккумулятор, импульсное питание вместо LDO, fuel gauge | Tangara (LDO, JST), Echo Mini (несъёмный) | A |
| 12 | Реальное выключение и deep sleep в µА, без разряда за ночь | NW-A306 и Android-плееры | A |
| 13 | Режимы low gain и тишины для IEM, замеры шума в репозитории | Tangara (SNR 106 дБ) | B (зависит от ЦАП и платы) |
| 14 | Кириллица, CP1251-теги, CUE-файлы, русский интерфейс | Tangara (глифы) | A |
| 15 | Лог прослушиваний в формате Rockbox .scrobbler.log с выгрузкой на Last.fm или ListenBrainz по Wi-Fi | Echo Mini, HiBy R1 (не проверено) | A/B |
| 16 | Закладки для аудиокниг и подкастов, таймер сна, скорость | Echo Mini (не проверено) | A |

Честно о рисках: одновременная работа BT и Wi-Fi на ESP32 может давать заикания. Проверить это можно только прототипом. Анализ одного, без общего Wi-Fi-трафика, лучше делать на отдельном этапе.

---

## 8. Итоговое сравнение

«Наш» столбец описывает цели, не проверенные прототипом. Цену BOM считает другое направление исследования.

| Параметр | Наш плеер (цель) | Tangara | Snowsky Echo Mini | HiBy R1 | iPod + iFlash + Rockbox |
|---|---|---|---|---|---|
| Цена | BOM из соседнего раздела; стоит держать ниже $100 | $249, не продаётся | $50–53 | $69 | $150–400 с модами |
| Открытость | прошивка, схема, плата, корпус | прошивка и железо открыты | закрыто | закрыто (есть нестабильный порт Rockbox) | прошивка открыта, железо Apple |
| Доступность | сборка по инструкции, наборы | нет | в продаже | в продаже | б/у донор и пайка |
| Провод: разрядность | 24 бит до 96 кГц | 16 бит 44.1/48 | до 24/192, DSD256 | до 32/384 | зависит от модели |
| Мощность 32 Ом | цель 100–150 мВт SE (оценка) | около 150 мВт | 100 / 250 мВт | около 101 мВт | н/д |
| Шум | замеры опубликуем | SNR 106 дБ | 0.8 мкВ | SNR 122.3 дБ | н/д |
| BT-кодеки | SBC-XQ, затем aptX и aptX HD, AAC как цель | SBC, SBC-XQ | SBC | LDAC, aptX, AAC, SBC | через внешний модуль, не прошивкой |
| BT-приём | да (цель) | нет | нет | нет | нет |
| Wi-Fi | загрузка, OTA, скробблинг | есть в SoC, не используется для этого | нет | Tidal, Qobuz | нет |
| Gapless | все форматы | MP3 | не было, потом частично | да | да |
| PEQ / AutoEQ | да, импорт файла | н/д | 5 полос | MSEB/PEQ ≤96 кГц | да, .cfg |
| Медиатека | индекс на ПК, M3U, без лимита | на устройстве, медленная | ≤8192 трека, без M3U | тормозит на больших | хорошая |
| Управление | кнопки и энкодер | сенсорное колесо | кнопки | тачскрин 3" | механическое колесо |
| Батарея | сменная, импульсное питание | 2200 мА·ч, >20 ч, LDO | 1100 мА·ч, 10–13 ч в тесте | 1150 мА·ч, 12–14 ч в тесте | зависит от мода |
| Кириллица | да | глифы частично | не проверено | не проверено | да |
| Обновления | OTA по Wi-Fi | через Companion | файл на карту | OTA | вручную |

---

## 9. Что из этого следует для продвижения

- Историю стоит строить на фактах, а не на слове «аудиофильский»: открытый iPod-стиль плеер с нормальным BT, который Tangara не сделала, по цене деталей ниже Echo Mini × 2. Последнее сравнение будет верным, только если BOM это подтвердит.
- Аудитория за пределами СНГ есть: r/DigitalAudioPlayer (около 106 тыс.), Hackaday и Hackster (все проекты выше попадали туда), HN, Lobsters. Там первым делом спрашивают про Bluetooth.
- Для зумеров работает тема «офлайн, без рекламы и алгоритмов».
- Опубликованные замеры (шум, мощность, время работы по проводу и по BT) выделят проект среди DIY-плееров, которые меряют редко.

## 10. Что не удалось проверить

- Reddit не открывается напрямую; сайт и форум cooltech.zone отдавали 502; вики Rockbox закрыта антиботом, поэтому статус порта на HiBy R1 я не проверил.
- Официальные страницы FiiO по ЦАП Echo Mini расходятся (CS43131 против ES9068AS).
- Цены и наличие в России (Ozon, WB, 4PDA) не проверял, лимит поиска исчерпан.
- Производительность кодирования aptX HD и LDAC на ESP32 в роли source нигде не измерена.


## RECOMMENDATIONS
- Не соревноваться с Echo Mini и HiBy R1 по цене и паспортным SNR; позиционировать проект как открытый, ремонтопригодный плеер с работающим Bluetooth, физическими кнопками и функциями, которых нет у Tangara и дешёвых плееров
- Брать SoC с BR/EDR: классический ESP32 сейчас или ESP32-S31, когда он станет доступен. ESP32-S3 закрывает путь к A2DP на обычные наушники, у всех S3-проектов BT нет
- План кодеков: SBC-XQ в v1, затем aptX и aptX HD через libfreeaptx после замера нагрузки на CPU, затем AAC через external codec ESP-IDF 6.1 после проверки лицензии кодера, LDAC оставить исследованием
- В v1 обязательно: gapless для всех форматов, PEQ с импортом AutoEQ, индексатор медиатеки на ПК плюс инкрементальный на устройстве, M3U, закладки для аудиокниг, OTA с резервным разделом
- Закрыть болячки Tangara: импульсное питание вместо LDO, надёжный слот microSD с фиксацией, стабильный BT с переподключением, загрузка по Wi-Fi вместо сломанного USB MSC или отдельный мост USB-SD
- Сделать режим A2DP sink (плеер как BT-ЦАП для телефона): у HiBy R1, Echo Mini и Tangara его нет
- Опубликовать в репозитории замеры шума, мощности и времени работы по проводу и по BT; режим low gain для чувствительных IEM
- С первого дня кириллица, автоопределение CP1251 в тегах, CUE; это заметно для аудитории из России и СНГ
- Совместимость с экосистемой Rockbox: формат EQ .cfg и .scrobbler.log, чтобы использовать готовые пресеты AutoEQ и скробблеры
- Сделать прототип на проверку одновременной работы A2DP и Wi-Fi до того, как обещать функции, которым нужны оба радио сразу
- При продвижении выходить на r/DigitalAudioPlayer, Hackaday tips, Hackster, HN и Lobsters, где первым делом спрашивают про Bluetooth; использовать тему «офлайн, без рекламы и алгоритмов» из бума iPod

## OPEN QUESTIONS
- Потянет ли классический ESP32 в реальном времени кодирование aptX HD или LDAC вместе с декодированием FLAC и UI? Публичных замеров для A2DP source нет
- Насколько стабильна одновременная работа A2DP и Wi-Fi на ESP32 при загрузке файлов, OTA и скробблинге?
- Какой ЦАП реально стоит в Echo Mini: страница параметров FiiO пишет CS43131×2, промо-страница ES9068AS×2 (ревизия?)
- Что работает в нестабильном порте Rockbox на HiBy R1 (BT, USB, батарея)? Вики Rockbox закрыта антиботом
- Планирует ли Cool Tech Zone вторую партию или ревизию Tangara и 24-битный выход? Сайт и форум недоступны (502)
- Цены и наличие Echo Mini, HiBy R1 и других моделей в России и СНГ (Ozon, WB, 4PDA) не проверены
- Лицензионные условия распространения бинарных прошивок с AAC, aptX и LDAC (отдельная область исследования)
- Жалобы с Reddit собраны косвенно: прямой доступ к reddit.com закрыт, прямых цитат из тредов нет