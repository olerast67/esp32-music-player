# Безопасность / Security

## Как сообщить об уязвимости

Уязвимости присылайте приватно через форму [Report a vulnerability](https://github.com/olerast67/esp32-music-player/security/advisories/new) на вкладке Security репозитория. Публичную задачу для уязвимости не открывайте, пока исправление не вышло. В сообщении укажите версию прошивки, плату, режим (Провод, Bluetooth, Wi-Fi) и шаги, по которым уязвимость воспроизводится. Ответ придёт в той же форме, исправление выходит новым релизом с описанием в [CHANGELOG.md](CHANGELOG.md).

Исправления выпускаются для последнего релиза и ветки `main`.

## Защита в прошивке 0.1

Проект рассчитан на личный плеер в руках владельца.

| Часть | Как устроена | Что это значит |
|---|---|---|
| Веб-интерфейс и API | Работают только в режиме Wi-Fi, входа по паролю нет | В домашней сети любое устройство этой сети может управлять плеером, загружать и удалять файлы на карте и ставить прошивку |
| Точка доступа плеера | WPA2-PSK, пароль из 8 цифр создаётся случайно и хранится в настройках | Подключиться может тот, кто видит пароль на экране плеера или знает его |
| Пароль домашней сети | Хранится открытым текстом в `/.player/settings.ini` на карте | Тот, у кого в руках карта, видит пароль Wi-Fi. API отдаёт его пустой строкой |
| Обновление по Wi-Fi и с карты | Образ проверяется по заголовку ESP32 и имени проекта, подписи нет | Плеер примет любую прошивку этого проекта, в том числе собранную кем-то другим |
| Secure Boot и шифрование flash | Выключены | Любой, у кого есть плеер и USB-кабель, может прочитать и перезаписать flash. Выключены они намеренно: владелец должен иметь возможность поставить свою сборку |
| Bluetooth | Плеер работает источником A2DP и сам подключается к выбранным наушникам, сопряжение Secure Simple Pairing без PIN-кода | Сопряжение идёт только во время поиска, который запускает владелец |

Рекомендации владельцу:

- Включайте режим Wi-Fi только на время загрузки файлов и обновления, в остальное время он выключен вместе с веб-интерфейсом.
- Точка доступа плеера безопаснее домашней сети: к ней подключаются только те, кто знает её пароль.
- Не подключайте плеер к открытым и общественным сетям.

Уязвимости в ESP-IDF, LVGL и других компонентах из [THIRD_PARTY.md](THIRD_PARTY.md) лучше сообщать их авторам. Если такая уязвимость затрагивает плеер, напишите и сюда, чтобы обновить компонент в прошивке.

---

## Reporting a vulnerability

Report vulnerabilities privately with the [Report a vulnerability](https://github.com/olerast67/esp32-music-player/security/advisories/new) form on the Security tab. Please do not open a public issue before a fix is released. Include the firmware version, the board, the output mode (wired, Bluetooth, Wi-Fi) and steps to reproduce. The answer comes through the same form; fixes ship as a new release described in [CHANGELOG.md](CHANGELOG.md).

Fixes are made for the latest release and the `main` branch.

## Security model of firmware 0.1

The project targets a personal player in the hands of its owner.

| Part | Design | Consequence |
|---|---|---|
| Web interface and API | Active only in Wi-Fi mode, no login | On a home network every device of that network can control the player, upload and delete files on the card and install firmware |
| Player hotspot | WPA2-PSK with a random 8-digit password stored in the settings | Only people who can see the password on the player's screen, or know it, can join |
| Home network password | Stored as plain text in `/.player/settings.ini` on the card | Whoever holds the card can read the Wi-Fi password. The API returns it as an empty string |
| Updates over Wi-Fi and from the card | The image is checked for the ESP32 header and the project name, there is no signature | The player accepts any firmware of this project, including builds made by someone else |
| Secure Boot and flash encryption | Disabled | Anyone with the player and a USB cable can read and rewrite the flash. This is intentional: owners must be able to install their own builds |
| Bluetooth | The player is an A2DP source and connects to headphones the owner selects; pairing uses Secure Simple Pairing without a PIN | Pairing happens only during a search the owner starts |

Recommendations for owners:

- Turn Wi-Fi mode on only to upload files or update, and the web interface is off the rest of the time.
- The player's own hotspot is safer than a home network: only people who know its password can join.
- Do not connect the player to open or public networks.

Vulnerabilities in ESP-IDF, LVGL and the other components listed in [THIRD_PARTY.md](THIRD_PARTY.md) are best reported to their authors. If such a vulnerability affects the player, tell us too so the component gets updated in the firmware.
