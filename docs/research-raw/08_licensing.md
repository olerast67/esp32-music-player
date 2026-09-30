# Лицензии, патенты, сертификация, закон

# Лицензии, патенты, сертификация и закон для open-source DAP на ESP32

Дата: 30.09.2026. Лимит WebSearch в этой сессии кончился, поэтому все факты я брал напрямую из первоисточников через WebFetch, GitHub API и Codeberg API: тексты лицензий, репозитории, регламенты, страницы Bluetooth SIG, Via LA, IATA, eCFR. Где первоисточник проверить не удалось, так и написано, оценки помечены словом «оценка».

## 0. Итог

1. **Прошивка.** Рекомендую GPL-3.0-or-later с явным дополнительным разрешением по разделу 7 GPLv3 на линковку с закрытыми библиотеками Espressif (Wi-Fi, BT-контроллер, PHY). Так сделан ближайший аналог: прошивка Tangara выпущена под GPL-3.0-only. Если вы хотите когда-нибудь продавать устройство с закрытыми кодеками Espressif или давать компаниям закрытые форки, подойдёт Apache-2.0.
2. **Железо.** CERN-OHL-S-2.0, как у Tangara (одобрена OSI 15.01.2021). Документация и 3D-модели корпуса под CC BY-SA 4.0. Любые лицензии с условием «только некоммерческое» (NC) исключены: они нарушают определение открытого железа OSHWA.
3. **Кодеки в официальной сборке.** Только свободные: MP3 (minimp3 или dr_mp3), FLAC (dr_flac или libFLAC), Opus, Vorbis (Tremor), WavPack, ALAC, WAV, APE. AAC добавлять только опцией сборки через faad2: патенты на AAC ещё действуют, а Via LA собирает роялти. FDK-AAC, libhelix, esp_audio_codec и BTstack в GPL-проект не брать.
4. **Lossless.** С карты памяти и по проводу: да (FLAC, ALAC, WAV, WavPack, APE). По Bluetooth на ESP32: нет. SBC сжимает с потерями, LDAC и aptX тоже, а aptX Lossless закрыт и принадлежит Qualcomm.
5. **Легально слушать можно:** свои файлы, интернет-радио, свой медиасервер (Navidrome/OpenSubsonic, Jellyfin, UPnP), звук с телефона по Bluetooth в режиме приёмника. Spotify через cspot нарушает Developer Terms Spotify, к тому же Spotify не работает в РФ с 2022 года. Яндекс Музыка через неофициальный API нарушает правила Яндекса. Ни то, ни другое в официальную прошивку не включать.
6. **Продажа.** Пока вы выкладываете только файлы, а люди собирают плеер сами, почти ничего оформлять не нужно. Готовые платы или наборы с модулем ESP32 уже считаются Bluetooth-продуктом: квалификация Bluetooth SIG с 01.03.2026 стоит **$12 000** (членство Adopter бесплатное). Плюс FCC, CE или ЕАЭС для каждого рынка отдельно. Исключения для наборов нет ни в FCC, ни в ЕС.
7. **Имя.** Нельзя: iPod, Walkman, производные от «Pod», логотипы Bluetooth, Hi-Res, LDAC, aptX, AirPlay. Нельзя копировать дизайн iPod.

---

## 1. Лицензия прошивки

### 1.1. Базовые компоненты

| Компонент | Лицензия | Совместимость с GPLv3 | Источник |
|---|---|---|---|
| ESP-IDF | Apache-2.0 | да (с GPLv2 несовместима) | [github.com/espressif/esp-idf](https://github.com/espressif/esp-idf), [FSF list](https://www.gnu.org/licenses/license-list.html) |
| Бинарные библиотеки Wi-Fi (esp32-wifi-lib) | Apache-2.0 в форме «Object», исходников нет | лицензия совместима, но исходников нет (см. 1.2) | [esp32-wifi-lib](https://github.com/espressif/esp32-wifi-lib) |
| Бинарные библиотеки BT-контроллера (esp32-bt-lib) | Apache-2.0 в форме «Object» | так же | [esp32-bt-lib](https://github.com/espressif/esp32-bt-lib) |
| Bluedroid (хост-стек BR/EDR, A2DP) | Apache-2.0 (Broadcom, из Android) | да | [a2d_api.c](https://raw.githubusercontent.com/espressif/esp-idf/master/components/bt/host/bluedroid/stack/a2dp/a2d_api.c) |
| NimBLE | Apache-2.0 | да | [ESP-IDF COPYRIGHT](https://docs.espressif.com/projects/esp-idf/en/stable/esp32/COPYRIGHT.html) |
| FatFs | BSD-подобная (1-clause), по словам автора совместима с GPL | да | [elm-chan appnote](http://elm-chan.org/fsw/ff/doc/appnote.html) |
| LVGL | MIT | да | [github.com/lvgl/lvgl](https://github.com/lvgl/lvgl) |
| LevelDB | BSD-3-Clause, поддержка «very limited» | да | [google/leveldb](https://github.com/google/leveldb) |
| ESP-ADF | «ESPRESSIF MIT License»: разрешение дано «for use on all ESPRESSIF SYSTEMS products» | нет, это дополнительное ограничение (мой анализ) | [ESP-ADF LICENSE](https://raw.githubusercontent.com/espressif/esp-adf/master/LICENSE) |
| esp_audio_codec v2.6.2 (AAC, MP3, FLAC, Opus, ALAC, LC3, SBC и др.) | «Espressif Modified MIT»: «EXCLUSIVELY with Espressif Systems products», только готовые `.a`, исходников нет | нет | [LICENSE](https://raw.githubusercontent.com/espressif/esp-adf-libs/master/esp_audio_codec/LICENSE), [реестр компонентов](https://components.espressif.com/components/espressif/esp_audio_codec) |
| BTstack | BSD-подобная, но «solely for personal benefit and not for any commercial purpose» | это не open source; коммерческая лицензия через BlueKitchen | [BTstack LICENSE](https://github.com/bluekitchen/btstack/blob/master/LICENSE) |

В esp_audio_codec я проверил содержимое каталога через GitHub API. В `src/` лежат только три файла регистрации кодеков, сами кодеки находятся в `lib/<chip>/libesp_audio_codec.a`.

### 1.2. GPL и закрытые библиотеки Espressif

Суть проблемы. Библиотеки Wi-Fi и BT формально выпущены под Apache-2.0, а Apache-2.0 совместима с GPLv3. Но GPLv3 требует раскрывать «Corresponding Source» всей программы, а исходников этих библиотек не существует. Исключение для системных библиотек (System Library) к ним применимо спорно. Надёжный способ из FAQ FSF такой: правообладатель добавляет «Additional permission under GNU GPL version 3 section 7». Добавить его может только правообладатель, поэтому на чужой GPL-код (cspot, libmad, faad2) оно не распространяется ([GPL FAQ](https://www.gnu.org/licenses/gpl-faq.html#GPLIncompatibleLibs)).

Как это решили другие проекты:

| Проект | Лицензия | Что внутри | Вывод |
|---|---|---|---|
| **Tangara** (прошивка) | `GPL-3.0-only` в заголовках файлов, соответствие стандарту REUSE | libmad (GPL-2.0-or-later), dr_flac (Unlicense), opus, tremor, wavpack (BSD-3), ALAC, LVGL (MIT), LevelDB, шрифты OFL-1.1-RFN. AAC нет | Явного исключения для закрытых библиотек в увиденных файлах нет, риск просто принят ([REUSE.toml](https://codeberg.org/cool-tech-zone/tangara-fw/raw/branch/main/REUSE.toml), [список LICENSES через API](https://codeberg.org/api/v1/repos/cool-tech-zone/tangara-fw/contents/LICENSES), [main.cpp](https://codeberg.org/cool-tech-zone/tangara-fw/raw/branch/main/src/main/main.cpp)) |
| **squeezelite-esp32** | **У репозитория нет общей лицензии**: GitHub API возвращает `license: null`. Ядро squeezelite под GPL-3.0-or-later, файлы для ESP32 под MIT | В `components/codecs/lib` лежат готовые `libhelix-aac.a` (RPSL), `libmad.a` (GPL), `libFLAC.a`, `libopus.a` | Лицензии смешаны и конфликтуют (RPSL несовместима с GPL). Копировать оттуда код можно только пофайлово, по заголовкам ([API](https://api.github.com/repos/sle118/squeezelite-esp32), [codecs/lib](https://github.com/sle118/squeezelite-esp32/tree/master-v4.3/components/codecs/lib)) |
| **squeezelite (upstream)** | GPLv3 и исключение по разделу 7 для OpenSSL | показывает, что такие исключения на практике используют | [LICENSE.txt](https://raw.githubusercontent.com/ralph-irving/squeezelite/master/LICENSE.txt) |

### 1.3. Аудиокодеки: лицензии и совместимость

| Библиотека | Лицензия | GPLv3-проект | Apache/MIT-проект | Замечание |
|---|---|---|---|---|
| minimp3 | CC0-1.0 | да | да | [lieff/minimp3](https://github.com/lieff/minimp3) |
| dr_flac / dr_mp3 / dr_wav | public domain | да | да | [mackron/dr_libs](https://github.com/mackron/dr_libs) |
| libFLAC | BSD-подобная Xiph (утилиты под GPL) | да | да | [xiph/flac](https://github.com/xiph/flac) |
| libopus | BSD-3 + бесплатные патентные гранты Xiph, Microsoft, Broadcom | да | да | [opus-codec.org/license](https://opus-codec.org/license/) |
| Tremor (Vorbis) | BSD-3 (по REUSE Tangara) | да | да | |
| WavPack | BSD-3 | да | да | [dbry/WavPack](https://github.com/dbry/WavPack) |
| Monkey's Audio (APE) | BSD-3 | да | да | [monkeysaudio.com/license](https://www.monkeysaudio.com/license.html) |
| ALAC (Apple) | Apache-2.0, есть патентный грант от Apple как контрибьютора | да | да | [macosforge/alac](https://github.com/macosforge/alac), репозиторий в архиве с 27.08.2026 |
| libmad | GPL-2.0-or-later | да (как GPLv3) | нет | [Tangara REUSE](https://codeberg.org/cool-tech-zone/tangara-fw/raw/branch/main/REUSE.toml) |
| **faad2** (AAC, HE-AAC) | GPL-2.0-or-later, есть коммерческая лицензия от Nero | да | нет | патентов не покрывает ([knik0/faad2](https://github.com/knik0/faad2)) |
| **FDK-AAC** | FDK license: «NO EXPRESS OR IMPLIED LICENSES TO ANY PATENT CLAIMS», брать плату запрещено | **нет**: FSF считает её несовместимой с любой версией GPL | да, но без патентной лицензии | [NOTICE](https://raw.githubusercontent.com/mstorsjo/fdk-aac/master/NOTICE), [FSF](https://www.gnu.org/licenses/license-list.html) |
| **libhelix** (MP3, AAC) | RPSL | **нет**: по FSF «GPL-incompatible», есть требование судиться в Сиэтле | можно, с оговорками RPSL | [arduino-libhelix](https://github.com/pschatzmann/arduino-libhelix) |
| esp_audio_codec | Espressif Modified MIT, только бинарники | нет | да, только на чипах Espressif | см. 1.1 |
| libldac (кодер LDAC) | Apache-2.0 (AOSP) | да | да | [AOSP libldac](https://android.googlesource.com/platform/external/libldac/+/refs/heads/main/) |
| libfreeaptx | LGPL-2.1-or-later | да | да, если открыт код всей прошивки (требование перелинковки LGPL) | [libfreeaptx](https://github.com/iamthehorker/libfreeaptx). Исходный libopenaptx под GPLv3+ с дополнительными ограничениями автора, его не брать ([pali/libopenaptx](https://github.com/pali/libopenaptx)) |
| liblc3 | Apache-2.0, есть функции LC3plus | да | да | LC3plus не бесплатен (см. раздел 2) ([google/liblc3](https://github.com/google/liblc3)) |
| arduino-audio-tools | GPL-3.0 | да | нет | [pschatzmann/arduino-audio-tools](https://github.com/pschatzmann/arduino-audio-tools) |
| ESP32-A2DP | Apache-2.0: SBC, AAC через audio-tools, aptX и LDAC нет | да | да | [pschatzmann/ESP32-A2DP](https://github.com/pschatzmann/ESP32-A2DP) |

A2DP в ESP-IDF v6.1 перечисляет SBC, MPEG-1/2, AAC, ATRAC и вендорские кодеки. Внешние кодеки подключаются опцией `BT_A2DP_USE_EXTERNAL_CODEC` ([esp_a2dp docs](https://docs.espressif.com/projects/esp-idf/en/stable/esp32/api-reference/bluetooth/esp_a2dp.html)). Это открывает техническую возможность для AAC, aptX или LDAC-источника, но по производительности я это не проверял.

### 1.4. Сетевые функции

| Компонент | Лицензия | Юридический статус |
|---|---|---|
| cspot (Spotify Connect на ESP32) | GPL-3.0-or-later, без исключений | нарушает [Spotify Developer Terms v10 от 15.05.2025](https://developer.spotify.com/terms): запрет «reverse-engineer», стриминг только на «Approved Devices» с письменного одобрения. Нужен Premium ([cspot](https://github.com/feelfreelinux/cspot)) |
| librespot | MIT | сами авторы пишут: «probably forbidden by them. Use at your own risk». Протокол часто меняется: v0.7.0 от 24.08.2025, v0.8.0 от 10.11.2025 ([librespot](https://github.com/librespot-org/librespot)) |
| shairport-sync (приёмник AirPlay для Linux) | MIT-подобная, у alac.c своя лицензия | протокол восстановлен реверс-инжинирингом, «not officially published» ([LICENSES](https://raw.githubusercontent.com/mikebrady/shairport-sync/master/LICENSES)) |
| BTstack | только некоммерческое использование | нельзя в проекте, который потом будут продавать |

### 1.5. Рекомендация по прошивке

**Вариант A (рекомендую): GPL-3.0-or-later с исключением для Espressif.**
- Улучшения остаются открытыми, так же устроены Tangara и Rockbox. Автор как правообладатель сохраняет право продавать платы.
- В `LICENSE` добавить исключение по шаблону FSF, например: «Additional permission under GNU GPL version 3 section 7: If you modify this Program, or any covered work, by linking or combining it with the binary-only libraries distributed by Espressif Systems as part of ESP-IDF (Wi-Fi, Bluetooth controller, PHY, coexistence, ROM code), the licensors of this Program grant you additional permission to convey the resulting work.»
- Контрибьюторов принимать с DCO (Signed-off-by) под той же лицензией вместе с исключением. В каждый файл ставить SPDX-заголовок (подход REUSE, как у Tangara).
- Можно брать faad2 и libmad. Нельзя брать FDK-AAC, libhelix, esp_audio_codec, ESP-ADF и BTstack.
- Защита от «тивоизации» (раздел 6 GPLv3) требует выдавать «Installation Information» для потребительских устройств. Если вы продаёте готовые плееры, не включайте Secure Boot без возможности поставить свой ключ.

**Вариант B: Apache-2.0.** Совместима со всем, включая esp_audio_codec (готовый AAC и оптимизированные декодеры) и платный BTstack. Даёт явный патентный грант от контрибьюторов. Минус: любой может выпустить закрытый клон. GPL-код (cspot, libmad, faad2, arduino-audio-tools) использовать нельзя.

---

## 2. Патенты на 2026 год

| Формат | Статус | Что делать | Источник |
|---|---|---|---|
| **MP3** | Свободен. Патентная программа Technicolor и Fraunhofer прекращена 23.04.2017, последний патент в США истёк 16.04.2017 | включать | [Fraunhofer IIS](https://www.iis.fraunhofer.de/en/ff/amm/consumer-electronics/mp3.html), [Wikipedia MP3](https://en.wikipedia.org/wiki/MP3) |
| **AAC-LC / HE-AAC** | Пул Via LA действует. $0.98 за устройство на первые 500 тыс.; вступительный взнос $15 000 или **$1 000 для малых компаний** (до 15 сотрудников и выручка до $1 млн). Лицензия нужна производителям «end-user encoder and/or decoder products». По отчётам в SEC последний базовый патент AAC истекает в 2028, последний на расширения в 2031 | опция сборки, выключена в официальных бинарниках; при продаже устройств считать роялти | [Via LA AAC](https://via-la.com/licensing-programs/aac/), [Wikipedia AAC](https://en.wikipedia.org/wiki/Advanced_Audio_Coding) |
| **FLAC** | «unencumbered by patents», стандарт RFC 9639 (декабрь 2024) | включать | [xiph.org/flac](https://xiph.org/flac/) |
| **Opus** | Бесплатные безотзывные гранты Xiph, Microsoft, Broadcom. При этом Vectis продвигает свой пул (Dolby, Fraunhofer, NTT); Xiph считает претензии необоснованными | включать; риск низкий, но не нулевой | [opus-codec.org/license](https://opus-codec.org/license/), [Wikipedia Opus](https://en.wikipedia.org/wiki/Opus_(audio_format)) |
| **Vorbis, WavPack, APE, WAV** | известных патентных пулов нет (для Vorbis и WavPack в этой сессии не перепроверял) | включать | |
| **ALAC** | Apache-2.0 с патентным грантом Apple | включать | [macosforge/alac](https://github.com/macosforge/alac) |
| **exFAT** | Патенты Microsoft (US 8321439, US 8606830, US 9639554, US 10614032 и др.). 28.08.2019 Microsoft опубликовала спецификацию и поддержала включение в Linux System Definition OIN. **Защита OIN действует только для «Linux System»**, прошивку на FreeRTOS она не покрывает. Автор FatFs пишет, что для коммерческих продуктов с exFAT «a license by Microsoft will be needed» | по умолчанию FAT32 (FatFs умеет форматировать в FAT32 и большие карты), exFAT только опцией; в продаваемых устройствах без лицензии не включать | [Microsoft](https://opensource.microsoft.com/blog/2019/08/28/exfat-linux-kernel/), [OIN](https://openinventionnetwork.com/linux-system/), [FatFs](http://elm-chan.org/fsw/ff/doc/appnote.html), [Wikipedia exFAT](https://en.wikipedia.org/wiki/ExFAT) |
| **SBC** | входит в спецификацию A2DP, покрывается патентной лицензией Bluetooth для квалифицированных продуктов | включать | |
| **LDAC** | Кодер под Apache-2.0 в AOSP с Android 8.0, передатчики используют его без роялти. Декодер закрыт. Патентный грант идёт по разделу 3 Apache-2.0 от Sony как контрибьютора (мой анализ). Логотип и название как марка требуют лицензии Sony | как передатчик (плеер в наушники) допустимо, но без логотипа | [Wikipedia LDAC](https://en.wikipedia.org/wiki/LDAC_(codec)) |
| **aptX / aptX HD** | EP0400755B1 истёк, EP0398973B1 отозван, US9398620B1 истёк (по Wikipedia). aptX Adaptive и Lossless закрыты, марка принадлежит Qualcomm | libfreeaptx технически можно, логотип aptX нельзя | [Wikipedia aptX](https://en.wikipedia.org/wiki/AptX) |
| **LC3** | бесплатен в рамках Bluetooth. **LC3plus (ETSI) не бесплатен** | на классическом ESP32 LE Audio нет; в liblc3 собирать с `LC3_PLUS=0` | [Wikipedia LC3](https://en.wikipedia.org/wiki/LC3_(codec)), [liblc3](https://github.com/google/liblc3) |
| **MQA** | закрытый формат; Tidal отказался от него в июле 2024 | не делать | [Wikipedia Tidal](https://en.wikipedia.org/wiki/Tidal_(service)) |

Практический смысл. Если вы распространяете только исходники и схему, патентные обязательства ложатся на того, кто производит и продаёт устройства. Если продаёте сами, нужно лицензировать AAC (от $1 000 плюс $0.98 за штуку) или убрать его из прошивки. Про exFAT решать отдельно.

---

## 3. Лицензия на железо

| Лицензия | Суть | Когда подходит |
|---|---|---|
| **CERN-OHL-S-2.0** | сильный копилефт: при передаче изделий нужно дать «Complete Source» или ссылку на исходники. «Available Components» (купленные модули, микросхемы) открывать не нужно | **рекомендую**, её использует Tangara ([LICENSE tangara-hw](https://codeberg.org/cool-tech-zone/tangara-hw/raw/branch/main/LICENSE), [SPDX](https://spdx.org/licenses/CERN-OHL-S-2.0.html)). Одобрена OSI 15.01.2021 ([OSI](https://opensource.org/license/cern-ohl-s)) |
| CERN-OHL-W-2.0 | слабый копилефт: «External Material», подключённый через документированный интерфейс, открывать не нужно (раздел 4.2) | если нужно разрешить закрытые платы расширения ([SPDX](https://spdx.org/licenses/CERN-OHL-W-2.0.html)) |
| CERN-OHL-P-2.0 | разрешительная | максимум свободы, но закрытые клоны разрешены |
| CC BY-SA 4.0 | для документации, фото, 3D-моделей корпуса | вместе с CERN-OHL |
| CC BY-NC-SA | **нельзя** | определение OSHW запрещает ограничения «in a specific field of endeavor» ([OSHW Definition](https://www.oshwa.org/definition/)) |

**Сертификация OSHWA.** Допускает закрытые сторонние компоненты («third party closed components outside of their control»), то есть модуль ESP32 с закрытыми библиотеками не мешает ([требования](https://certification.oshwa.org/requirements.html)). Стоимость на проверенных страницах не указана. По моим сведениям сертификация бесплатная, перед подачей стоит проверить. Каждое изделие со знаком нужно регистрировать отдельно.

**Шрифты интерфейса с кириллицей.** Под OFL-1.1 вшивать шрифты в прошивку можно. Но урезание набора глифов и перевод в растр считаются изменённой версией, и шрифт с Reserved Font Name тогда нужно переименовать ([OFL FAQ](https://openfontlicense.org/ofl-faq/)). Tangara использует шрифт fusion под OFL-1.1-RFN.

---

## 4. Bluetooth SIG

- **Кто обязан.** «ALL Bluetooth Products must be qualified» до начала продажи или распространения и до использования марки. Квалифицирует компания под своим членством, поставщик модуля сделать это за вас не может. Исключений для хобби, open source, наборов и отладочных плат на странице **нет** ([Qualification](https://www.bluetooth.com/develop-with-bluetooth/qualification-listing/)).
- **Цены с 01.03.2026.** Членство Adopter бесплатно, квалификация **$12 000**. Contributing Adopter (малая компания) платит $3 500 в год, первая квалификация стоит $8 000. Associate (малая) платит $11 250 в год, каждая квалификация $6 000. Следующие продукты на том же дизайне идут без платы ([Fees](https://www.bluetooth.com/develop-with-bluetooth/qualification-listing/qualification-listing-fees/)).
- **Марка и логотип.** Пользоваться ими можно только при двух условиях: компания состоит в SIG и товар прошёл квалификацию ([Branding](https://www.bluetooth.com/develop-with-bluetooth/marketing-branding/)).
- **Что это значит для вас:**
  - **Только файлы на GitHub, человек сам заказывает плату и модуль.** Вы не продаёте продукт, квалификация не нужна. Писать в README «поддерживает Bluetooth-наушники» как описание можно (мой анализ), логотип ставить нельзя.
  - **Голая плата без модуля ESP32.** Серая зона. Покупатель сам ставит сертифицированный модуль, но SIG может считать это распространением продукта.
  - **Набор или готовое устройство с модулем.** Нужна квалификация за $12 000 на один дизайн. Модуль Espressif с BQB не освобождает от платы за конечный продукт (явного освобождения на страницах SIG нет).

---

## 5. Радиосертификация и продажа

### 5.1. США (FCC)
- **Самодельное устройство.** §15.23: не требует авторизации, если оно «not marketed, are not constructed from a kit», сделано не более 5 штук и для себя ([47 CFR 15.23](https://www.law.cornell.edu/cfr/text/47/15.23)). **Набор под это исключение не попадает**, FCC прямо определяет «kit» в §15.3 ([15.3](https://www.law.cornell.edu/cfr/text/47/15.3)).
- **Предсертифицированный модуль** снимает требования к радиочасти. На корпусе нужна надпись «Contains Transmitter Module FCC ID: …» ([15.212](https://www.law.cornell.edu/cfr/text/47/15.212)). Сам плеер как цифровое устройство класса B проходит SDoC или сертификацию ([15.101](https://www.law.cornell.edu/cfr/text/47/15.101)).
- **Отладочные наборы** допустимы только для разработчиков, с пометкой «For evaluation only; not FCC approved for resale» ([2.803](https://www.law.cornell.edu/cfr/text/47/2.803)).

### 5.2. ЕС (CE, RED)
- RED распространяется на изделие целиком. Делегированный регламент 2022/30 по кибербезопасности применяется с августа 2025 и будет отменён регламентом 2026/339 с 11.12.2027, когда вступит в полную силу Cyber Resilience Act ([EC RED](https://single-market-economy.ec.europa.eu/sectors/electrical-and-electronic-engineering-industries-eei/radio-equipment-directive-red_en)).
- Исключение для наборов есть только одно: «custom built evaluation kits destined for professionals» для НИОКР. Узлы, которые конечный пользователь встраивает сам, тоже подпадают под EMCD ([EMC Guide 2018, разд. 1.4.5 и 1.5.3](https://ec.europa.eu/docsroom/documents/33601/attachments/1/translations/en/renditions/native)). То есть потребительский DIY-набор в ЕС требует CE.
- У модулей ESP32-WROOM-32E и WROVER-E есть CE, FCC, IC, MIC, KCC, SRRC, NCC, BQB ([Espressif certificates](https://www.espressif.com/en/support/documents/certificates)).

### 5.3. ЕАЭС (Россия)
- **ТР ТС 020/2011 (ЭМС).** В приложении 3, где перечислено обязательное *сертифицирование*, есть «аудио- и видеоаппаратура». Компоненты для производителей регламент не охватывает ([ТР ТС 020/2011](https://www.alta.ru/tamdoc/11sr0879/)). Распространяется ли пункт на плеер с батарейным питанием, уточнить у органа по сертификации.
- **Нотификация ФСБ** для товаров с шифрованием (Wi-Fi и BT) проходит по Решению Коллегии ЕЭК №30 от 21.04.2015 с изменениями от 26.08.2025 №75 ([alta.ru](https://www.alta.ru/tamdoc/15kr0030/)). Перечень категорий и исключение для ввоза физлицом для себя в полном тексте я **не проверил**.
- **1% в пользу правообладателей.** По ст. 1245 ГК РФ и Постановлению №829 от 14.10.2010 изготовители и импортёры оборудования для воспроизведения, включая плееры, платят 1% от стоимости через РСП ([ru.wikipedia РСП](https://ru.wikipedia.org/wiki/Российский_союз_правообладателей)). Касается юрлиц, которые ввозят партии.
- **Маркетплейсы** (Ozon, Wildberries) потребуют документы ЕАЭС. При продаже из Вьетнама напрямую покупателю тот ввозит товар для личного пользования, формально это другой режим. Эту схему в первоисточниках я не проверял.

### 5.4. Аккумуляторы при пересылке
- С 01.01.2026 по IATA литий-ионные элементы **больше 2,7 Вт·ч, упакованные вместе с оборудованием** (UN3481, PI 966 Section II), отправляются с зарядом **не выше 30%**. Для батарей внутри оборудования (PI 967) это только рекомендация. Элемент 2000 мА·ч × 3,7 В = 7,4 Вт·ч, так что ограничение на него распространяется ([IATA Lithium Battery Guidance 2026](https://www.iata.org/contentassets/05e6d8742b0047259bf3a700bc9d42b9/lithium-battery-guidance-document.pdf)).
- Практический вывод: отправлять наборы **без аккумулятора**, покупатель берёт элемент на месте. Правила почты Вьетнама для международных посылок я не проверял.

### 5.5. Экспортный контроль (осторожно)
- §746.8(a)(5) EAR требует лицензию на экспорт и реэкспорт в Россию для позиций из Supplement 4 ([15 CFR 746.8](https://www.law.cornell.edu/cfr/text/15/746.8)). По моему запросу коды 8542, 8519, 8518 и 8507 в Supplement 4 и 7 не нашлись, но точность такого поиска я не гарантирую.
- Если в наборе есть американские микросхемы (TI, ADI, Cirrus), перед продажами в РФ стоит отдельно проверить их классификацию. Китайский ESP32 под EAR не подпадает, если в нём нет американского содержимого.

### 5.6. Вьетнам
Правила допуска радиооборудования (QCVN, сертификация Минсвязи, с 2025 года Министерства науки и технологий) в этой сессии **не проверены**. У Espressif вьетнамские сертификаты есть для части модулей (ESP32-WROVER-E, ESP32-S3-MINI-1).

---

## 6. Стриминг: что можно слушать через плеер

| Источник | Lossless | Официальный путь для DIY на ESP32 | Статус |
|---|---|---|---|
| Свои файлы на microSD или во flash | да: FLAC, ALAC, WAV, WavPack, APE | это основная функция | законно; в РФ частное копирование разрешено ст. 1273 ГК |
| Интернет-радио | обычно нет | [Radio Browser API](https://api.radio-browser.info/): «free… in free and non free software», нужен понятный User-Agent | законно |
| Свой сервер: Navidrome (GPL-3.0, Subsonic и OpenSubsonic), Jellyfin, UPnP AV | да, отдаёт оригинальный FLAC | открытые API ([OpenSubsonic](https://opensubsonic.netlify.app/), [Navidrome](https://github.com/navidrome/navidrome)) | законно, лучшая «облачная» фишка |
| Телефон, плеер работает Bluetooth-приёмником (A2DP sink) | нет, SBC | Bluedroid | законно; так можно слушать Яндекс Музыку с телефона |
| AirPlay 1 (приёмник) | ALAC 44,1/16, шифрование AES | протокол восстановлен реверсом; для производителей есть MFi, частным лицам Apple предлагает сторонние решения ([MFi](https://mfi.apple.com/en/who-should-join), [Wikipedia AirPlay](https://en.wikipedia.org/wiki/AirPlay)) | для хобби риск низкий; слово AirPlay в названии и логотип нельзя |
| DLNA | зависит от сервера | организация DLNA распущена 05.01.2017, сертификацией занимается SpireSpark. UPnP остаётся открытым стандартом OCF ([Wikipedia DLNA](https://en.wikipedia.org/wiki/DLNA)) | писать «UPnP-рендерер», без логотипа DLNA |
| Spotify (cspot) | Spotify Lossless 24/44,1 с 10.09.2025 | нет: Developer Terms v10 | не работает в РФ с 2022; нарушает условия; в официальную прошивку не включать |
| Яндекс Музыка | FLAC до 1411 кбит/с с августа 2024 ([ru.wikipedia](https://ru.wikipedia.org/wiki/Яндекс_Музыка)) | публичного SDK я не нашёл; есть неофициальная [yandex-music-api](https://github.com/MarshalX/yandex-music-api) (LGPL-3.0, «undocumented and made only for personal use»). Пользовательское соглашение Яндекса от 18.09.2025, п. 3.1, позволяет Яндексу запрещать автоматическое обращение ([yandex.ru/legal/rules](https://yandex.ru/legal/rules/)) | нарушает условия, есть риск блокировки аккаунта; если там стоит DRM, обход подпадает под ст. 1299 ГК. Не включать |
| Звук (Сбер) | FLAC с июня 2021 | публичного API не нашёл | не включать |
| Tidal | FLAC до 24/192 | TIDAL SDK (Apache-2.0) только для Web, Android, iOS ([tidal-sdk](https://github.com/tidal-music/tidal-sdk)); встраиваемого SDK для DIY не нашёл | в 61 стране, про РФ данных не нашёл |
| Qobuz | до 24/192 | Qobuz Connect (май 2025) только для партнёров | нет в РФ и во Вьетнаме ([Wikipedia Qobuz](https://en.wikipedia.org/wiki/Qobuz)) |
| Deezer | FLAC 16/44,1 | API для каталога; встраиваемого SDK для плеера не нашёл | для DIY не подходит |

Ответ на вопрос «будет ли lossless»: да, для файлов и своего сервера. Выход на провод может передавать данные без изменений до ЦАП (зависит от схемы). По Bluetooth нет ни на каком кодеке, доступном ESP32.

---

## 7. Название и товарные знаки

- **Apple.** iPod, AirPlay, iTunes зарегистрированы Apple ([список марок](https://www.apple.com/legal/intellectual-property/trademark/appletmlist.html)). Правила Apple прямо запрещают использовать марку Apple в названии продукта и любые «variation, phonetic equivalent… takeoff», в примерах запретов есть «iPodMart». Нельзя копировать фирменную упаковку и дизайн. Допускается ссылочная формулировка вроде «for use with» ([Guidelines](https://www.apple.com/legal/intellectual-property/guidelinesfor3rdparties.html)). Колесо прокрутки защищено патентами Apple (например, US7710394B2 от 2010), было и дело о патенте Норихико Сайто ([Wikipedia Click wheel](https://en.wikipedia.org/wiki/Click_wheel)). Энкодер-кольцо можно, силуэт iPod нельзя.
- **Sony Walkman** остаётся действующей маркой, Sony выпускает плееры серий A, ZX, WM1. Общим термином её признали только в Австрии в 2002 году ([Wikipedia Walkman](https://en.wikipedia.org/wiki/Walkman)).
- **Hi-Res Audio.** Логотип JAS требует воспроизведения 96/24 (FLAC и WAV), ЦАП не ниже 96/24, аналоговой части от 40 кГц, процедуры прослушивания и заявки ([JAS](https://www.jas-audio.or.jp/english/hi-res-logo-en)). Без лицензии не использовать даже при подходящих характеристиках.
- **Логотипы Bluetooth, aptX, LDAC, Spotify, Яндекс** использовать нельзя.
- Перед выбором имени проверить его в базах WIPO Global Brand Database, ФИПС (Роспатент) и USPTO. Эти базы в этой сессии я не открывал.

---

## 8. USB VID/PID

- Свой VID в USB-IF стоит $6 000. [pid.codes](https://pid.codes/) бесплатно выдаёт PID под VID 0x1209 любому open-source-железу.
- Espressif выдаёт PID под своим VID 0x303A для устройств на своих чипах с USB, заявка подаётся через PR в [espressif/usb-pids](https://github.com/espressif/usb-pids).
- Для классического ESP32 без USB это неактуально, мост CH340 или CP210x работает под VID своего производителя. Актуально для ESP32-S3 и P4 (режим USB-накопителя, USB-ЦАП UAC).

---

## 9. Итог

### 9.1. Набор лицензий
| Что | Лицензия |
|---|---|
| Прошивка (свой код) | GPL-3.0-or-later с исключением по разделу 7 для закрытых библиотек Espressif, SPDX-заголовки, REUSE, DCO |
| Сторонние библиотеки | только совместимые (разделы 1.1 и 1.3), лицензии хранить в `LICENSES/` |
| Схема и плата (KiCad) | CERN-OHL-S-2.0 |
| Корпус (STEP, STL) | CERN-OHL-S-2.0 или CC BY-SA 4.0 |
| Документация, фото, иконки | CC BY-SA 4.0 |
| Шрифты | OFL-1.1, при урезании глифов переименовать шрифт с RFN |
| Имя и логотип проекта | свой знак, проверенный по базам; в `TRADEMARKS.md` написать, что форкам нельзя выдавать себя за официальную сборку |

### 9.2. Можно
- Выкладывать схему, плату и прошивку на GitHub и объяснять в роликах, как собрать.
- Официальная прошивка: MP3, FLAC, ALAC, WAV, Opus, Vorbis, WavPack, APE; FAT32; SBC-источник и SBC-приёмник; интернет-радио; OpenSubsonic и UPnP; AirPlay 1 как экспериментальная функция.
- Писать «работает с Bluetooth-наушниками», без логотипа.
- Продавать голые платы без модуля и без аккумулятора (серая зона по SIG, но минимальная).
- Получить бесплатный USB PID.

### 9.3. Нельзя или только после оформления
- Продавать наборы или готовые устройства с модулем ESP32 как Bluetooth-продукт без квалификации SIG ($12 000).
- В США продавать без FCC Part 15B и маркировки «Contains FCC ID», в ЕС без CE (RED, EMC), в ЕАЭС без сертификата или декларации и нотификации.
- AAC или exFAT в продаваемых устройствах без лицензий Via LA и Microsoft.
- BTstack, FDK-AAC, libhelix, esp_audio_codec и ESP-ADF в GPL-проекте.
- Spotify (cspot, librespot) и Яндекс Музыка через неофициальный API в официальной прошивке.
- Названия iPod, Walkman, «*Pod», дизайн под iPod, логотипы Hi-Res, Bluetooth, aptX, LDAC, AirPlay, DLNA.
- Отправлять литиевые аккумуляторы вместе с набором с зарядом выше 30%.
- Лицензии с условием NC на железо.

### 9.4. Модели распространения
| Модель | Bluetooth SIG | FCC / CE / ЕАЭС | Патенты AAC и exFAT |
|---|---|---|---|
| Только файлы, пользователь сам заказывает на JLCPCB | не нужно | не нужно (FCC 15.23 для ≤5 шт. для себя) | ответственность на пользователе |
| Голые платы без модуля и без аккумулятора | серая зона | формально узел, для ЕС EMCD 1.5.3 | опция сборки |
| Набор с модулем | $12 000 | нужно (для наборов исключений нет) | лицензировать или выключить |
| Готовое устройство | $12 000 | нужно | лицензировать или выключить; в РФ плюс 1% РСП для импортёра |

Грубая оценка стоимости сертификации, не из первоисточников: FCC SDoC для цифрового устройства около $1–3 тыс. при готовом радиомодуле, CE (RED + EMC + безопасность) около $3–8 тыс., ЕАЭС (сертификат ЭМС и нотификация) около $0,5–2 тыс. Перед решением запросить коммерческие предложения у лабораторий.

---

## 10. Что не удалось проверить
- Требования Вьетнама к радиооборудованию при импорте, продаже и экспорте.
- Полный перечень категорий для нотификации ФСБ и исключение для ввоза физлицом для себя.
- Распространяется ли сертификация по ТР ТС 020/2011 на плеер с батарейным питанием или хватает декларации.
- Сроки окончания патентов exFAT в США, РФ и Вьетнаме.
- Какие патенты реально входят в пул Vectis на Opus и предъявлялись ли претензии к DIY.
- Стоимость сертификации OSHWA (по моим сведениям бесплатно).
- Есть ли DRM в lossless-потоке Яндекс Музыки.
- Хватит ли ESP32 на LDAC или aptX в реальном времени.
- Проходили ли Tangara квалификацию Bluetooth SIG и FCC.


## RECOMMENDATIONS
- Прошивку выпустить под GPL-3.0-or-later с явным исключением по разделу 7 GPLv3 для закрытых библиотек Espressif; SPDX-заголовки в каждом файле (REUSE, как у Tangara), контрибьюторов принимать с DCO. Если нужны закрытые кодеки Espressif или закрытые коммерческие форки, выбрать Apache-2.0.
- Железо выпустить под CERN-OHL-S-2.0, корпус и документацию под CC BY-SA 4.0; лицензии NC не использовать; подать на сертификацию OSHWA.
- Официальная сборка с кодеками только под свободными лицензиями и без патентов: minimp3 или dr_mp3, dr_flac или libFLAC, libopus, Tremor, WavPack, ALAC, WAV, APE. AAC через faad2 только опцией сборки, в официальных бинарниках выключен.
- Не брать в GPL-проект BTstack (только некоммерческое), FDK-AAC, libhelix (RPSL), esp_audio_codec и ESP-ADF (только для чипов Espressif, только бинарники). Код из squeezelite-esp32 брать только пофайлово по заголовкам: у репозитория нет общей лицензии.
- Файловая система по умолчанию FAT32; exFAT только опцией, в продаваемых устройствах не включать без лицензии Microsoft.
- Spotify (cspot, librespot) и Яндекс Музыку через неофициальный API в официальную прошивку не включать. Как легальные сетевые функции предлагать интернет-радио (Radio Browser), OpenSubsonic и Navidrome, UPnP и режим Bluetooth-приёмника от телефона.
- Честно отвечать про lossless: да для файлов и своего сервера, нет по Bluetooth (у ESP32 только SBC и сжатие с потерями).
- На первом этапе выкладывать только файлы; наборы продавать без модуля ESP32 и без аккумулятора. Готовые устройства или наборы с модулем продавать только после квалификации Bluetooth SIG ($12 000) и сертификации для нужного рынка (FCC, CE, ЕАЭС).
- Название придумать своё и проверить по базам WIPO, ФИПС и USPTO; не использовать iPod, Walkman, «*Pod», логотипы Bluetooth, Hi-Res, aptX, LDAC, AirPlay, DLNA; не копировать силуэт и колесо iPod.
- Для режимов USB (на ESP32-S3 или P4) получить бесплатный PID у pid.codes (VID 0x1209) или у Espressif (VID 0x303A).
- Если продаёте готовые устройства, не включать Secure Boot без возможности поставить свой ключ: этого требует GPLv3 (Installation Information).
- Перед продажами в РФ проверить нотификацию ФСБ, форму подтверждения по ТР ТС 020/2011, экспортную классификацию американских микросхем (EAR §746.8) и правила Вьетнама.

## OPEN QUESTIONS
- Какие правила Вьетнама действуют для радиооборудования (QCVN и сертификация Минсвязи, теперь Министерства науки и технологий) при импорте модулей и экспорте наборов?
- Какой точный перечень категорий для нотификации ФСБ по Решению ЕЭК №30 (с изменениями от 26.08.2025) и есть ли исключение для ввоза физлицом для себя?
- Для плеера с батарейным питанием по ТР ТС 020/2011 нужна сертификация или хватает декларации?
- Платит ли SIG-взнос $12 000 производитель конечного продукта на модуле с BQB, если он ничего не меняет в Bluetooth-части? Прямой ответ SIG не найден.
- Когда именно истекают ключевые патенты exFAT в США, РФ и Вьетнаме?
- Какие патенты реально входят в пул Vectis на Opus и предъявлялись ли претензии к небольшим производителям?
- Сколько стоит сертификация OSHWA? На проверенных страницах цена не указана.
- Есть ли DRM в lossless-потоке Яндекс Музыки? От этого зависит, подпадает ли клиент под ст. 1299 ГК РФ.
- Хватит ли классическому ESP32 производительности на кодирование LDAC или aptX HD в реальном времени через BT_A2DP_USE_EXTERNAL_CODEC?
- Проходила ли Tangara квалификацию Bluetooth SIG и FCC или CE? Данных не найдено.
- Нужна ли патентная лицензия Via LA тому, кто распространяет открытую прошивку с AAC, или только производителю конечных устройств?