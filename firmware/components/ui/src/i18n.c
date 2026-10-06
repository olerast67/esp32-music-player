// SPDX-License-Identifier: Apache-2.0
// UI strings: Russian and English tables, plural rules, numbers and durations.
#include "ui/i18n.h"

#include <stdio.h>
#include <string.h>

typedef struct {
    const char *ru;
    const char *en;
} tr_pair_t;

// Designated initializers keep the table in sync with the enum; a missing entry is
// caught by the unit test (host/sim/tests) and falls back to English/"?" at run time.
static const tr_pair_t s_str[TR_COUNT] = {
    [TR_APP_NAME] = {"Плеер", "Player"},
    // main menu
    [TR_NOW_PLAYING] = {"Сейчас играет", "Now playing"},
    [TR_MUSIC] = {"Музыка", "Music"},
    [TR_PLAYLISTS] = {"Плейлисты", "Playlists"},
    [TR_AUDIOBOOKS] = {"Аудиокниги", "Audiobooks"},
    [TR_QUEUE] = {"Очередь", "Queue"},
    [TR_SHUFFLE_ALL] = {"Перемешать всё", "Shuffle all"},
    [TR_BLUETOOTH] = {"Bluetooth", "Bluetooth"},
    [TR_SETTINGS] = {"Настройки", "Settings"},
    [TR_FOLDERS] = {"Папки", "Folders"},
    // music
    [TR_ARTISTS] = {"Исполнители", "Artists"},
    [TR_ALBUMS] = {"Альбомы", "Albums"},
    [TR_ALL_TRACKS] = {"Все треки", "All tracks"},
    [TR_GENRES] = {"Жанры", "Genres"},
    [TR_RECENT] = {"Недавно добавленные", "Recently added"},
    [TR_UNKNOWN_ARTIST] = {"Неизвестный исполнитель", "Unknown artist"},
    [TR_UNKNOWN_ALBUM] = {"Без альбома", "Unknown album"},
    [TR_PLAY_ALL] = {"Играть всё", "Play all"},
    [TR_SHUFFLE] = {"Перемешать", "Shuffle"},
    [TR_FAVORITES] = {"Избранное", "Favourites"},
    // actions
    [TR_PLAY] = {"Играть", "Play"},
    [TR_PLAY_NEXT] = {"Играть следующим", "Play next"},
    [TR_ADD_TO_QUEUE] = {"В конец очереди", "Add to queue"},
    [TR_ADD_TO_PLAYLIST] = {"В плейлист", "Add to playlist"},
    [TR_GO_TO_ARTIST] = {"К исполнителю", "Go to artist"},
    [TR_GO_TO_ALBUM] = {"К альбому", "Go to album"},
    [TR_REMOVE] = {"Убрать из очереди", "Remove from queue"},
    [TR_CLEAR_QUEUE] = {"Очистить очередь", "Clear queue"},
    [TR_SAVE_QUEUE] = {"Сохранить как плейлист", "Save as playlist"},
    [TR_CANCEL] = {"Отмена", "Cancel"},
    [TR_OK] = {"OK", "OK"},
    [TR_YES] = {"Да", "Yes"},
    [TR_NO] = {"Нет", "No"},
    [TR_BACK] = {"Назад", "Back"},
    // now playing / status
    [TR_NOTHING_PLAYING] = {"Ничего не играет", "Nothing playing"},
    [TR_PAUSED] = {"Пауза", "Paused"},
    [TR_STOPPED] = {"Остановлено", "Stopped"},
    [TR_REPEAT] = {"Повтор", "Repeat"},
    [TR_REPEAT_OFF] = {"Выключен", "Off"},
    [TR_REPEAT_ALL] = {"Вся очередь", "Whole queue"},
    [TR_REPEAT_ONE] = {"Один трек", "One track"},
    [TR_ON] = {"Вкл.", "On"},
    [TR_OFF] = {"Выкл.", "Off"},
    [TR_BITPERFECT] = {"bit-perfect → ЦАП", "bit-perfect → DAC"},
    [TR_DSP_BYPASS] = {"обход DSP", "DSP bypass"},
    [TR_SIGNAL_PATH] = {"О тракте", "Signal path"},
    [TR_VOLUME] = {"Громкость", "Volume"},
    [TR_HOLD] = {"Блокировка", "Hold"},
    [TR_SLEEP_TIMER] = {"Таймер сна", "Sleep timer"},
    [TR_MINUTES_SHORT] = {"мин", "min"},
    // settings
    [TR_OUTPUT_MODE] = {"Режим выхода", "Output mode"},
    [TR_MODE_WIRED] = {"Провод", "Wired"},
    [TR_MODE_BLUETOOTH] = {"Bluetooth", "Bluetooth"},
    [TR_MODE_WIFI] = {"Wi-Fi", "Wi-Fi"},
    [TR_SOUND] = {"Звук", "Sound"},
    [TR_EQUALIZER] = {"Эквалайзер", "Equalizer"},
    [TR_AUTOEQ_PROFILES] = {"Профили AutoEQ", "AutoEQ profiles"},
    [TR_PREAMP] = {"Предусиление", "Preamp"},
    [TR_REPLAYGAIN] = {"ReplayGain", "ReplayGain"},
    [TR_RG_TRACK] = {"По треку", "Track"},
    [TR_RG_ALBUM] = {"По альбому", "Album"},
    [TR_RG_AUTO] = {"Авто", "Auto"},
    [TR_CROSSFEED] = {"Кроссфид", "Crossfeed"},
    [TR_GAPLESS] = {"Без пауз между треками", "Gapless playback"},
    [TR_VOLUME_LIMIT] = {"Предел громкости", "Volume limit"},
    [TR_DISPLAY] = {"Экран", "Display"},
    [TR_BRIGHTNESS] = {"Яркость", "Brightness"},
    [TR_AUTO_BRIGHTNESS] = {"Автояркость", "Auto brightness"},
    [TR_SCREEN_TIMEOUT] = {"Гасить экран через", "Screen off after"},
    [TR_THEME] = {"Тема", "Theme"},
    [TR_THEME_DARK] = {"Тёмная", "Dark"},
    [TR_THEME_LIGHT] = {"Светлая", "Light"},
    [TR_THEME_CONTRAST] = {"Контрастная", "High contrast"},
    [TR_LANGUAGE] = {"Язык", "Language"},
    [TR_CONTROLS] = {"Управление", "Controls"},
    [TR_WHEEL_DIRECTION] = {"Направление колеса", "Wheel direction"},
    [TR_WHEEL_ROLE] = {"Колесо в плеере", "Wheel in player"},
    [TR_WHEEL_VOLUME] = {"Громкость", "Volume"},
    [TR_WHEEL_SEEK] = {"Перемотка", "Seek"},
    [TR_HOLD_ALLOWS_VOLUME] = {"Громкость при блокировке", "Volume keys on hold"},
    [TR_HEADSET_BUTTONS] = {"Кнопки гарнитуры", "Headset buttons"},
    [TR_CARD] = {"Карта памяти", "Memory card"},
    [TR_RESCAN_LIBRARY] = {"Обновить медиатеку", "Update library"},
    [TR_FORMAT_CARD] = {"Форматировать в FAT32", "Format to FAT32"},
    [TR_WIFI_WEB] = {"Wi-Fi и веб-интерфейс", "Wi-Fi and web"},
    [TR_ABOUT_PATH] = {"О тракте", "Signal path"},
    [TR_ABOUT_PLAYER] = {"О плеере", "About"},
    [TR_VERSION] = {"Версия", "Version"},
    [TR_LICENSES] = {"Лицензии", "Licenses"},
    [TR_AUTO_OFF] = {"Автовыключение", "Auto power off"},
    [TR_SCROBBLE_LOG] = {"Журнал прослушиваний", "Scrobble log"},
    [TR_POWER_OFF] = {"Выключить", "Power off"},
    [TR_NEVER] = {"Никогда", "Never"},
    // bluetooth
    [TR_BT_DEVICES] = {"Устройства", "Devices"},
    [TR_BT_SCAN] = {"Найти наушники", "Find headphones"},
    [TR_BT_SCANNING] = {"Поиск…", "Searching…"},
    [TR_BT_CONNECTED] = {"Подключено", "Connected"},
    [TR_BT_CONNECTING] = {"Подключение…", "Connecting…"},
    [TR_BT_DISCONNECTED] = {"Не подключено", "Not connected"},
    [TR_BT_FORGET] = {"Забыть устройство", "Forget device"},
    [TR_BT_CODEC] = {"Кодек", "Codec"},
    [TR_BT_SBC_XQ] = {"SBC-XQ, выше битрейт", "SBC-XQ, higher bitrate"},
    [TR_BT_OFF_HINT] = {"Сейчас звук идёт по проводу. Наушники Bluetooth работают в режиме «Bluetooth».",
                        "Audio goes to the wired output now. Bluetooth headphones work in Bluetooth mode."},
    // wifi
    [TR_WIFI_OFF] = {"Wi-Fi выключен", "Wi-Fi is off"},
    [TR_WIFI_STARTING] = {"Запуск Wi-Fi…", "Starting Wi-Fi…"},
    [TR_WIFI_OPEN_BROWSER] = {"Откройте адрес в браузере телефона или компьютера",
                              "Open the address in a phone or computer browser"},
    [TR_WIFI_NETWORK] = {"Сеть", "Network"},
    [TR_WIFI_PASSWORD] = {"Пароль", "Password"},
    [TR_WIFI_AP] = {"Точка доступа плеера", "Player hotspot"},
    // library / storage
    [TR_SCANNING] = {"Сканирование медиатеки", "Scanning library"},
    [TR_SCAN_DONE] = {"Медиатека обновлена", "Library updated"},
    [TR_NO_CARD] = {"Нет карты памяти", "No memory card"},
    [TR_CARD_ERROR] = {"Карта не читается", "The card cannot be read"},
    [TR_EMPTY] = {"Пусто", "Empty"},
    [TR_TRACKS_FMT] = {"трек|трека|треков", "track|tracks"},
    [TR_ALBUMS_FMT] = {"альбом|альбома|альбомов", "album|albums"},
    [TR_ARTISTS_FMT] = {"исполнитель|исполнителя|исполнителей", "artist|artists"},
    [TR_USB_MODE] = {"Режим картридера", "Card reader mode"},
    [TR_USB_HINT] = {"Карта открыта на компьютере. Извлеките её в системе и отключите кабель, "
                     "чтобы снова слушать музыку.",
                     "The card is open on the computer. Eject it there and unplug the cable to listen again."},
    // battery / power
    [TR_BATTERY_LOW] = {"Батарея разряжена", "Battery empty"},
    [TR_CHARGING] = {"Зарядка", "Charging"},
    [TR_FORMAT_CONFIRM] = {"Все файлы на карте будут удалены.", "All files on the card will be erased."},
    [TR_EFUSE_CONFIRM] = {"Плеер один раз настроит питание flash-памяти (eFuse 3,3 В). Без этого карта памяти "
                          "на выводе GPIO12 может мешать запуску. Отменить настройку нельзя.",
                          "The player sets the flash voltage once (eFuse 3.3 V). Without it the memory card on "
                          "GPIO12 can prevent booting. This cannot be undone."},

    // plural counters
    [TR_FILES_FMT] = {"файл|файла|файлов", "file|files"},
    [TR_CHAPTERS_FMT] = {"глава|главы|глав", "chapter|chapters"},
    [TR_DEVICES_FMT] = {"устройство|устройства|устройств", "device|devices"},
    // units
    [TR_UNIT_DB] = {"дБ", "dB"},
    [TR_UNIT_KHZ] = {"кГц", "kHz"},
    [TR_UNIT_KBPS] = {"кбит/с", "kbps"},
    [TR_UNIT_BITS] = {"бит", "bit"},
    [TR_UNIT_SECONDS_SHORT] = {"с", "s"},
    [TR_UNIT_HOURS_SHORT] = {"ч", "h"},
    [TR_UNIT_PERCENT] = {"\xC2\xA0%", "%"},
    [TR_UNIT_VOLTS] = {"В", "V"},
    [TR_UNIT_KB] = {"КБ", "KB"},
    [TR_UNIT_MB] = {"МБ", "MB"},
    [TR_UNIT_GB] = {"ГБ", "GB"},
    // library and browsing
    [TR_CONTINUE] = {"Продолжить", "Continue"},
    [TR_PLAY_FOLDER] = {"Играть папку", "Play folder"},
    [TR_NO_LIBRARY] = {"Медиатека не готова", "Library is not ready"},
    [TR_NO_LIBRARY_HINT] = {"Карта сканируется. Музыку уже можно слушать из папок.",
                            "The card is being scanned. Folders already work."},
    [TR_LIBRARY_EMPTY_HINT] = {"На карте не нашлось музыки.", "No music found on the card."},
    [TR_FOLDER_EMPTY] = {"В папке нет музыки", "No music in this folder"},
    [TR_PLAYLIST_EMPTY] = {"Плейлист пуст", "The playlist is empty"},
    [TR_QUEUE_EMPTY] = {"Очередь пуста", "The queue is empty"},
    [TR_QUEUE_EMPTY_HINT] = {"Выберите альбом или трек, и он появится здесь.",
                             "Pick an album or a track and it shows up here."},
    [TR_ADDED_TO_QUEUE] = {"Добавлено в конец очереди", "Added to the queue"},
    [TR_WILL_PLAY_NEXT] = {"Сыграет следующим", "Plays next"},
    [TR_ADDED_TO_FMT] = {"Добавлено в «%s»", "Added to “%s”"},
    [TR_QUEUE_SAVED_FMT] = {"Сохранено как «%s»", "Saved as “%s”"},
    [TR_QUEUE_NAME_FMT] = {"Очередь %u", "Queue %u"},
    [TR_CLEAR_QUEUE_CONFIRM] = {"Очистить очередь?", "Clear the queue?"},
    [TR_SAVE_FAILED] = {"Не удалось сохранить", "Could not save"},
    [TR_TRACK_OF_FMT] = {"%s из %s", "%s of %s"},
    [TR_LOADING] = {"Загрузка…", "Loading…"},
    [TR_UNKNOWN_GENRE] = {"Без жанра", "No genre"},
    [TR_UNKNOWN_TITLE] = {"Без названия", "Untitled"},
    // now playing
    [TR_NOTHING_PLAYING_HINT] = {"Выберите музыку в меню", "Choose music in the menu"},
    [TR_WHEEL_NOW_VOLUME] = {"Колесо: громкость", "Wheel: volume"},
    [TR_WHEEL_NOW_SEEK] = {"Колесо: перемотка", "Wheel: seek"},
    [TR_VOLUME_AT_LIMIT] = {"предел", "limit"},
    [TR_EQ_SHORT] = {"EQ", "EQ"},
    [TR_RG_SHORT] = {"RG", "RG"},
    [TR_CROSSFEED_SHORT] = {"CF", "CF"},
    [TR_SLEEP_FIRED] = {"Таймер сна остановил музыку", "Sleep timer stopped playback"},
    [TR_SLEEP_SET_FMT] = {"Таймер сна: %s", "Sleep timer: %s"},
    // settings
    [TR_EQ_PRESET] = {"Пресет", "Preset"},
    [TR_EQ_LOAD_FAILED] = {"Не удалось прочитать профиль", "Could not read the profile"},
    [TR_RG_PREAMP] = {"Предусиление RG", "RG preamp"},
    [TR_CROSSFEED_LEVEL] = {"Сила кроссфида", "Crossfeed level"},
    [TR_START_VOLUME] = {"Громкость при включении", "Start volume limit"},
    [TR_WHEEL_NORMAL] = {"Обычное", "Normal"},
    [TR_WHEEL_REVERSED] = {"Обратное", "Reversed"},
    [TR_REBUILD_LIBRARY] = {"Пересобрать медиатеку", "Rebuild library"},
    [TR_REBUILD_CONFIRM] = {"Индекс соберётся заново. Большая карта займёт несколько минут.",
                            "The index is built from scratch. A large card takes a few minutes."},
    [TR_FORMAT_CONFIRM2] = {"Точно форматировать? Файлы нельзя будет вернуть.",
                            "Format for sure? The files cannot be recovered."},
    [TR_FORMATTING] = {"Форматирование…", "Formatting…"},
    [TR_FORMAT_DONE] = {"Карта отформатирована", "Card formatted"},
    [TR_FORMAT_FAILED] = {"Не удалось отформатировать", "Formatting failed"},
    [TR_RESUME_ON_START] = {"Продолжать при включении", "Resume on start"},
    [TR_IGNORE_ARTICLES] = {"Сортировать без The и A", "Sort without The and A"},
    [TR_SYSTEM] = {"Система", "System"},
    [TR_BT_AUTO_RECONNECT] = {"Подключаться автоматически", "Reconnect automatically"},
    [TR_REBOOT] = {"Перезагрузить", "Restart"},
    [TR_SCAN_STARTED] = {"Обновляю медиатеку…", "Updating library…"},
    [TR_SCAN_PROGRESS_FMT] = {"Медиатека: %s из %s", "Library: %s of %s"},
    [TR_STORAGE_FREE_FMT] = {"%s из %s", "%s of %s"},
    [TR_FREE_SPACE] = {"Свободно", "Free space"},
    [TR_FILESYSTEM] = {"Файловая система", "File system"},
    [TR_LIBRARY] = {"Медиатека", "Library"},
    // signal path
    [TR_SP_SOURCE] = {"Файл", "File"},
    [TR_SP_PROCESSING] = {"Обработка", "Processing"},
    [TR_SP_NONE] = {"нет", "none"},
    [TR_SP_VOLUME_STAGE] = {"Громкость", "Volume"},
    [TR_SP_VOLUME_HW] = {"в ЦАПе", "in the DAC"},
    [TR_SP_VOLUME_SW] = {"цифровая", "digital"},
    [TR_SP_OUTPUT] = {"На выходе", "Output"},
    [TR_SP_DEVICE] = {"Устройство", "Device"},
    [TR_SP_BITPERFECT_FULL] = {"bit-perfect до входа ЦАПа", "bit-perfect up to the DAC input"},
    [TR_SP_PROCESSED] = {"Звук проходит обработку", "Audio is processed"},
    [TR_SP_RESAMPLE] = {"ресэмплер", "resampler"},
    [TR_SP_DITHER] = {"дизеринг", "dither"},
    [TR_SP_LIMITER] = {"лимитер", "limiter"},
    [TR_SP_DOP] = {"DSD через DoP", "DSD over DoP"},
    [TR_SP_BT_NOTE] = {"Bluetooth сжимает звук кодеком", "Bluetooth compresses audio with a codec"},
    // about
    [TR_BOARD] = {"Плата", "Board"},
    [TR_DAC] = {"ЦАП", "DAC"},
    [TR_IDF] = {"ESP-IDF", "ESP-IDF"},
    [TR_FREE_RAM] = {"Свободно RAM", "Free RAM"},
    [TR_FREE_PSRAM] = {"Свободно PSRAM", "Free PSRAM"},
    [TR_UPTIME] = {"Работает", "Uptime"},
    [TR_BATTERY] = {"Аккумулятор", "Battery"},
    [TR_LICENSES_MISSING] = {"Текст лицензий не найден", "License text not found"},
    // bluetooth
    [TR_BT_CONNECT] = {"Подключить", "Connect"},
    [TR_BT_DISCONNECT] = {"Отключить", "Disconnect"},
    [TR_BT_SWITCH_MODE] = {"Включить режим Bluetooth", "Switch to Bluetooth"},
    [TR_BT_NO_DEVICES] = {"Устройств пока нет", "No devices yet"},
    [TR_BT_PAIRED] = {"сопряжено", "paired"},
    [TR_BT_BITPOOL] = {"bitpool", "bitpool"},
    [TR_BT_STOP_SCAN] = {"Остановить поиск", "Stop searching"},
    // wi-fi
    [TR_WIFI_ADDRESS] = {"Адрес", "Address"},
    [TR_WIFI_CLIENTS] = {"Подключено", "Connected"},
    [TR_WIFI_ERROR] = {"Ошибка Wi-Fi", "Wi-Fi error"},
    [TR_WIFI_SWITCH_MODE] = {"Включить режим Wi-Fi", "Switch to Wi-Fi"},
    [TR_WIFI_OFF_HINT] = {"Настройки, плейлисты и загрузка файлов из браузера. Работает в режиме Wi-Fi.",
                          "Settings, playlists and file upload from a browser. Works in Wi-Fi mode."},
    [TR_WIFI_CONNECTED] = {"Подключено к сети", "Connected to network"},
    [TR_WIFI_STATUS] = {"Состояние", "Status"},
    // system screens
    // FatFs is built without exFAT (FF_FS_EXFAT 0 in ESP-IDF): keep these in line with it.
    [TR_NO_CARD_HINT] = {"Вставьте microSD с музыкой в FAT32. Карты от 64 ГБ продаются в exFAT: "
                         "их нужно отформатировать.",
                         "Insert a microSD card with music in FAT32. Cards of 64 GB and more come as exFAT "
                         "and need formatting."},
    [TR_CARD_ERROR_HINT] = {"Нужна FAT32, а карта в exFAT или повреждена. Сохраните музыку на компьютере "
                            "и отформатируйте карту.",
                            "The card must be FAT32; this one is exFAT or damaged. Save the music on a computer "
                            "and format the card to FAT32."},
    [TR_BATTERY_LOW_HINT] = {"Подключите зарядку. Плеер сохранит позицию и выключится.",
                             "Connect the charger. The player saves the position and turns off."},
    [TR_EFUSE_TITLE] = {"Первое включение", "First start"},
    [TR_PLAYBACK_ERROR_FMT] = {"Не удалось открыть «%s»", "Could not open “%s”"},
    [TR_HEADPHONES_OUT] = {"Наушники отключены, пауза", "Headphones unplugged, paused"},
    [TR_HOLD_HINT] = {"Кнопки заблокированы", "Buttons are locked"},
    [TR_HOLD_OFF_HINT] = {"Кнопки разблокированы", "Buttons unlocked"},
    [TR_BATTERY_LOW_TOAST] = {"Заряд батареи на исходе", "Battery is running low"},
    [TR_MODE_SWITCHING] = {"Переключаю выход…", "Switching output…"},
    // playlists
    [TR_REMOVE_FROM_PLAYLIST] = {"Убрать из плейлиста", "Remove from playlist"},
    [TR_ALREADY_IN_FMT] = {"Уже есть в «%s»", "Already in “%s”"},
    [TR_PLAYLIST_TRUNCATED_FMT] = {"Сохранены первые %u треков", "Saved the first %u tracks"},
    [TR_ON_CARD] = {"на карте", "on the card"},
    // empty and partial lists
    [TR_AUDIOBOOKS_EMPTY_HINT] = {"Положите книги в папку «Аудиокниги» или укажите им жанр Audiobook.",
                                  "Put books in an “Audiobooks” folder or give them the genre Audiobook."},
    [TR_FOLDER_TRUNCATED] = {"Показаны не все файлы", "Not all files are shown"},
};

static ui_lang_t s_lang = LANG_RU;

void i18n_set_lang(ui_lang_t lang) { s_lang = (lang == LANG_EN) ? LANG_EN : LANG_RU; }

ui_lang_t i18n_get_lang(void) { return s_lang; }

const char *tr(tr_id_t id) {
    if ((unsigned)id >= TR_COUNT) return "?";
    const tr_pair_t *p = &s_str[id];
    const char *s = (s_lang == LANG_EN) ? p->en : p->ru;
    if (!s) s = p->en ? p->en : (p->ru ? p->ru : "?");
    return s;
}

// Russian: 1, 21, 101 -> form 0; 2-4, 22-24 -> form 1; 0, 5-20, 25-30, 111-114 -> form 2.
static unsigned plural_form(uint32_t n) {
    if (s_lang == LANG_EN) return n == 1 ? 0u : 1u;
    uint32_t m10 = n % 10u, m100 = n % 100u;
    if (m10 == 1 && m100 != 11) return 0;
    if (m10 >= 2 && m10 <= 4 && (m100 < 12 || m100 > 14)) return 1;
    return 2;
}

const char *tr_plural(tr_id_t id, uint32_t n, char *out, size_t out_size) {
    if (!out || out_size == 0) return "";
    out[0] = '\0';
    const char *forms = tr(id);
    unsigned want = plural_form(n);
    // Pick the wanted '|'-separated form, or the last one when fewer forms exist.
    const char *start = forms;
    for (unsigned i = 0; i < want; i++) {
        const char *bar = strchr(start, '|');
        if (!bar) break;
        start = bar + 1;
    }
    const char *end = strchr(start, '|');
    size_t len = end ? (size_t)(end - start) : strlen(start);
    if (len >= out_size) len = out_size - 1;
    memcpy(out, start, len);
    out[len] = '\0';
    return out;
}

void tr_number(uint32_t n, char *out, size_t out_size) {
    if (!out || out_size == 0) return;
    char digits[16];
    int nd = snprintf(digits, sizeof digits, "%u", (unsigned)n);
    // Russian groups with a no-break space only from 10 000 (typographic rule: 5000, 12 345).
    const char *sep = (s_lang == LANG_EN) ? "," : "\xC2\xA0";
    bool group = (s_lang == LANG_EN) ? (n >= 1000u) : (n >= 10000u);
    size_t o = 0;
    for (int i = 0; i < nd; i++) {
        if (group && i > 0 && (nd - i) % 3 == 0) {
            for (const char *p = sep; *p && o + 1 < out_size; p++) out[o++] = *p;
        }
        if (o + 1 < out_size) out[o++] = digits[i];
    }
    out[o] = '\0';
}

void tr_count(tr_id_t id, uint32_t n, char *out, size_t out_size) {
    if (!out || out_size == 0) return;
    char num[24], word[48];
    tr_number(n, num, sizeof num);
    tr_plural(id, n, word, sizeof word);
    snprintf(out, out_size, "%s %s", num, word);
}

void tr_duration(uint32_t ms, char *out, size_t out_size) {
    if (!out || out_size == 0) return;
    uint32_t s = ms / 1000u;
    uint32_t h = s / 3600u, m = (s / 60u) % 60u, sec = s % 60u;
    if (h > 0)
        snprintf(out, out_size, "%u:%02u:%02u", (unsigned)h, (unsigned)m, (unsigned)sec);
    else
        snprintf(out, out_size, "%u:%02u", (unsigned)m, (unsigned)sec);
}

void tr_duration_words(uint32_t seconds, char *out, size_t out_size) {
    if (!out || out_size == 0) return;
    if (seconds < 60u) {
        snprintf(out, out_size, "%u %s", (unsigned)seconds, tr(TR_UNIT_SECONDS_SHORT));
        return;
    }
    uint32_t minutes = (seconds + 30u) / 60u;
    uint32_t h = minutes / 60u, m = minutes % 60u;
    if (h == 0)
        snprintf(out, out_size, "%u %s", (unsigned)m, tr(TR_MINUTES_SHORT));
    else if (m == 0)
        snprintf(out, out_size, "%u %s", (unsigned)h, tr(TR_UNIT_HOURS_SHORT));
    else
        snprintf(out, out_size, "%u %s %u %s", (unsigned)h, tr(TR_UNIT_HOURS_SHORT), (unsigned)m, tr(TR_MINUTES_SHORT));
}
