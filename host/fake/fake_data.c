// SPDX-License-Identifier: Apache-2.0
// Demo catalogue for the simulator: about 40 artists (Russian and English names,
// plus Latin-1 and Vietnamese diacritics), ~120 albums, genres, years and two
// audiobooks. Track lists of a few albums are real; the rest are generated from a
// word pool so the lists look natural. Deterministic by construction.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fake.h"

enum { F16 = 0, F24_48, F24_96, F24_192, M320, M256, OGG, DSD, W16, F16_48 };

typedef struct {
    const char *artist;
    const char *album;
    uint16_t year;
    const char *genre;
    uint8_t fmt;
    uint8_t ntracks;     // generated tracks when list == NULL
    const char *list;    // '|' separated track titles
    bool no_cover;
    bool book;
} demo_album_t;

static const char *const k_ok_computer =
    "Airbag|Paranoid Android|Subterranean Homesick Alien|Exit Music (For a Film)|Let Down|Karma Police|"
    "Fitter Happier|Electioneering|Climbing Up the Walls|No Surprises|Lucky|The Tourist";
static const char *const k_dsotm =
    "Speak to Me|Breathe|On the Run|Time|The Great Gig in the Sky|Money|Us and Them|Any Colour You Like|"
    "Brain Damage|Eclipse";
static const char *const k_discovery =
    "One More Time|Aerodynamic|Digital Love|Harder, Better, Faster, Stronger|Crescendolls|Nightvision|"
    "Superheroes|High Life|Something About Us|Voyager|Veridis Quo|Short Circuit|Face to Face|Too Long";
static const char *const k_kind_of_blue = "So What|Freddie Freeloader|Blue in Green|All Blues|Flamenco Sketches";
static const char *const k_gruppa_krovi =
    "Группа крови|Закрой за мной дверь, я ухожу|Война|Спокойная ночь|Мама, мы все тяжело больны|Бошетунмай|"
    "Легенда|Попробуй спеть вместе со мной|Прохожий|Дальше действовать будем мы";
static const char *const k_master =
    "Глава 1. Никогда не разговаривайте с неизвестными|Глава 2. Понтий Пилат|Глава 3. Седьмое доказательство|"
    "Глава 4. Погоня|Глава 5. Было дело в Грибоедове|Глава 6. Шизофрения, как и было сказано|"
    "Глава 7. Нехорошая квартира|Глава 8. Поединок между профессором и поэтом|Глава 9. Коровьевские штуки|"
    "Глава 10. Вести из Ялты|Глава 11. Раздвоение Ивана|Глава 12. Черная магия и ее разоблачение";
static const char *const k_scarlet =
    "Part 1. Mr. Sherlock Holmes|The Science of Deduction|The Lauriston Garden Mystery|What John Rance Had to Tell|"
    "Our Advertisement Brings a Visitor|Tobias Gregson Shows What He Can Do|Light in the Darkness";

static const demo_album_t k_albums[] = {
    {"Кино", "Группа крови", 1988, "Рок", F16, 0, NULL, false, false},
    {"Кино", "Звезда по имени Солнце", 1989, "Рок", F16, 10, NULL, false, false},
    {"Кино", "Чёрный альбом", 1990, "Рок", F24_96, 10, NULL, false, false},
    {"Кино", "Начальник Камчатки", 1984, "Рок", M320, 12, NULL, true, false},
    {"Земфира", "Земфира", 1999, "Рок", F16, 13, NULL, false, false},
    {"Земфира", "Прости меня моя любовь", 2000, "Рок", F16, 12, NULL, false, false},
    {"Земфира", "Вендетта", 2005, "Рок", F24_48, 12, NULL, false, false},
    {"Земфира", "Бордерлайн", 2021, "Рок", F24_48, 12, NULL, false, false},
    {"Сплин", "Гранатовый альбом", 1998, "Рок", M320, 14, NULL, false, false},
    {"Сплин", "Альтависта", 2000, "Рок", M320, 13, NULL, false, false},
    {"Сплин", "Новые люди", 2003, "Рок", F16, 12, NULL, true, false},
    {"Аквариум", "Радио Африка", 1983, "Рок", F16, 13, NULL, false, false},
    {"Аквариум", "Равноденствие", 1987, "Рок", F16, 10, NULL, false, false},
    {"Аквариум", "Русский альбом", 1992, "Фолк", F16, 14, NULL, false, false},
    {"ДДТ", "Актриса Весна", 1992, "Рок", F16, 11, NULL, false, false},
    {"ДДТ", "Чёрный пёс Петербург", 1993, "Рок", F16, 12, NULL, false, false},
    {"ДДТ", "Мир номер ноль", 1999, "Рок", M256, 12, NULL, true, false},
    {"Мумий Тролль", "Морская", 1997, "Поп-рок", F16, 13, NULL, false, false},
    {"Мумий Тролль", "Икра", 1998, "Поп-рок", F16, 13, NULL, false, false},
    {"Би-2", "Би-2", 2000, "Рок", M320, 13, NULL, false, false},
    {"Би-2", "Мяу кисс ми", 2006, "Рок", M320, 14, NULL, false, false},
    {"Наутилус Помпилиус", "Разлука", 1986, "Рок", F16, 10, NULL, false, false},
    {"Наутилус Помпилиус", "Князь тишины", 1989, "Рок", F16, 9, NULL, false, false},
    {"Агата Кристи", "Позорная звезда", 1993, "Рок", F16, 11, NULL, false, false},
    {"Агата Кристи", "Опиум", 1995, "Рок", F16, 12, NULL, false, false},
    {"Пикник", "Египтянин", 2001, "Рок", F16, 11, NULL, false, false},
    {"Пикник", "Железные мантры", 2007, "Рок", F24_48, 10, NULL, false, false},
    {"Мельница", "Дорога сна", 2003, "Фолк", F16, 13, NULL, false, false},
    {"Мельница", "Зов крови", 2006, "Фолк", F16, 12, NULL, false, false},
    {"Мельница", "Алхимия", 2015, "Фолк", F24_96, 12, NULL, false, false},
    {"Молчат Дома", "С крыш наших домов", 2017, "Пост-панк", F16, 9, NULL, false, false},
    {"Молчат Дома", "Этажи", 2018, "Пост-панк", F16, 10, NULL, false, false},
    {"Молчат Дома", "Монумент", 2020, "Пост-панк", F24_48, 9, NULL, false, false},
    {"Ночные Снайперы", "Детский лепет", 1998, "Рок", M320, 14, NULL, false, false},
    {"Ленинград", "Пуля", 1999, "Ска-панк", M320, 16, NULL, true, false},
    {"Звери", "Районы-кварталы", 2004, "Поп-рок", M256, 12, NULL, false, false},
    {"Radiohead", "The Bends", 1995, "Alternative", F16, 12, NULL, false, false},
    {"Radiohead", "OK Computer", 1997, "Alternative", F24_96, 0, NULL, false, false},
    {"Radiohead", "Kid A", 2000, "Alternative", F16, 10, NULL, false, false},
    {"Radiohead", "In Rainbows", 2007, "Alternative", F24_48, 10, NULL, false, false},
    {"Daft Punk", "Homework", 1997, "Electronic", F16, 16, NULL, false, false},
    {"Daft Punk", "Discovery", 2001, "Electronic", F16, 0, NULL, false, false},
    {"Daft Punk", "Random Access Memories", 2013, "Electronic", F24_96, 13, NULL, false, false},
    {"Pink Floyd", "The Piper at the Gates of Dawn", 1967, "Rock", F16, 11, NULL, false, false},
    {"Pink Floyd", "The Dark Side of the Moon", 1973, "Rock", F24_192, 0, NULL, false, false},
    {"Pink Floyd", "Wish You Were Here", 1975, "Rock", F24_96, 5, NULL, false, false},
    {"Pink Floyd", "The Wall", 1979, "Rock", F16, 26, NULL, false, false},
    {"The Beatles", "Revolver", 1966, "Rock", F16, 14, NULL, false, false},
    {"The Beatles", "Abbey Road", 1969, "Rock", F24_96, 17, NULL, false, false},
    {"Massive Attack", "Blue Lines", 1991, "Trip-hop", F16, 9, NULL, false, false},
    {"Massive Attack", "Mezzanine", 1998, "Trip-hop", F16, 11, NULL, false, false},
    {"Portishead", "Dummy", 1994, "Trip-hop", F16, 11, NULL, false, false},
    {"Portishead", "Third", 2008, "Trip-hop", F16, 11, NULL, false, false},
    {"Björk", "Homogenic", 1997, "Electronic", F16, 10, NULL, false, false},
    {"Björk", "Vespertine", 2001, "Electronic", F16, 12, NULL, false, false},
    {"Joy Division", "Unknown Pleasures", 1979, "Post-punk", F16, 10, NULL, false, false},
    {"Joy Division", "Closer", 1980, "Post-punk", F16, 9, NULL, false, false},
    {"The Cure", "Pornography", 1982, "Post-punk", F16, 8, NULL, false, false},
    {"The Cure", "Disintegration", 1989, "Post-punk", F24_96, 12, NULL, false, false},
    {"Boards of Canada", "Music Has the Right to Children", 1998, "Electronic", F16, 17, NULL, false, false},
    {"Boards of Canada", "Geogaddi", 2002, "Electronic", F16, 23, NULL, false, false},
    {"Aphex Twin", "Selected Ambient Works 85–92", 1992, "Electronic", F16, 13, NULL, false, false},
    {"Nirvana", "Nevermind", 1991, "Grunge", F16, 12, NULL, false, false},
    {"Nirvana", "In Utero", 1993, "Grunge", F16, 12, NULL, false, false},
    {"Arctic Monkeys", "Whatever People Say I Am, That's What I'm Not", 2006, "Indie", M320, 13, NULL, false, false},
    {"Arctic Monkeys", "AM", 2013, "Indie", F16, 12, NULL, false, false},
    {"Muse", "Origin of Symmetry", 2001, "Alternative", F16, 12, NULL, false, false},
    {"Muse", "Absolution", 2003, "Alternative", F16, 14, NULL, false, false},
    {"Depeche Mode", "Music for the Masses", 1987, "Synth-pop", F16, 10, NULL, false, false},
    {"Depeche Mode", "Violator", 1990, "Synth-pop", F24_96, 9, NULL, false, false},
    {"Queen", "A Night at the Opera", 1975, "Rock", F24_96, 12, NULL, false, false},
    {"Queen", "News of the World", 1977, "Rock", F16, 11, NULL, false, false},
    {"Miles Davis", "Kind of Blue", 1959, "Jazz", DSD, 0, NULL, false, false},
    {"Miles Davis", "Sketches of Spain", 1960, "Jazz", F24_192, 5, NULL, false, false},
    {"Miles Davis", "Bitches Brew", 1970, "Jazz", F24_96, 6, NULL, false, false},
    {"John Coltrane", "Blue Train", 1958, "Jazz", F24_192, 5, NULL, false, false},
    {"John Coltrane", "A Love Supreme", 1965, "Jazz", DSD, 4, NULL, false, false},
    {"Nina Simone", "I Put a Spell on You", 1965, "Jazz", F16, 12, NULL, false, false},
    {"Nina Simone", "Wild Is the Wind", 1966, "Jazz", F16, 11, NULL, true, false},
    {"Ludovico Einaudi", "Una mattina", 2004, "Classical", F16_48, 13, NULL, false, false},
    {"Ludovico Einaudi", "Elements", 2015, "Classical", F24_96, 12, NULL, false, false},
    {"Max Richter", "The Blue Notebooks", 2004, "Classical", F24_96, 11, NULL, false, false},
    {"Max Richter", "Sleep", 2015, "Classical", F24_48, 16, NULL, false, false},
    {"Hans Zimmer", "Interstellar", 2014, "Soundtrack", F24_48, 16, NULL, false, false},
    {"Hans Zimmer", "Dune", 2021, "Soundtrack", F24_48, 22, NULL, false, false},
    {"Sigur Rós", "Ágætis byrjun", 1999, "Post-rock", F16, 10, NULL, false, false},
    {"Sigur Rós", "Takk…", 2005, "Post-rock", F16, 11, NULL, false, false},
    {"Mỹ Tâm", "Tâm 9", 2017, "V-Pop", M320, 10, NULL, false, false},
    {"Motorama", "Alps", 2010, "Post-punk", OGG, 10, NULL, false, false},
    {"Motorama", "Calendar", 2012, "Post-punk", OGG, 10, NULL, false, false},
    {"Motorama", "Poverty", 2015, "Post-punk", OGG, 10, NULL, false, false},
    {"Nick Cave & The Bad Seeds", "The Boatman's Call", 1997, "Alternative", F16, 12, NULL, false, false},
    {"Nick Cave & The Bad Seeds", "Push the Sky Away", 2013, "Alternative", F24_96, 9, NULL, false, false},
    {"Tame Impala", "Currents", 2015, "Psychedelic", F24_48, 13, NULL, false, false},
    {"Tame Impala", "Lonerism", 2012, "Psychedelic", F16, 12, NULL, false, false},
    {"Aurora", "All My Demons Greeting Me as a Friend", 2016, "Pop", F16, 12, NULL, false, false},
    {"Dvořák", "Symphony No. 9 \"From the New World\"", 1893, "Classical", F24_96, 4, NULL, false, false},
    {"Сергей Рахманинов", "Концерт для фортепиано с оркестром № 2", 1901, "Classical", F24_96, 3, NULL, false,
     false},
    {"Пётр Чайковский", "Времена года", 1876, "Classical", F24_48, 12, NULL, false, false},
    {"Кипелов", "Реки времён", 2005, "Метал", M320, 11, NULL, false, false},
    {"Ария", "Герой асфальта", 1987, "Метал", M320, 8, NULL, true, false},
    {"Сектор Газа", "Колхозный панк", 1991, "Панк", M256, 14, NULL, true, false},
    {"Григорий Лепс", "Лабиринт", 2006, "Поп", M320, 12, NULL, false, false},
    {"Tesla Boy", "Moscow Calling", 2010, "Synth-pop", M320, 10, NULL, false, false},
    {"Pompeya", "Tropical", 2011, "Indie", M320, 10, NULL, false, false},
    {"ЛСП", "Magic City", 2015, "Хип-хоп", M320, 13, NULL, false, false},
    {"Noize MC", "Неразбериха", 2012, "Хип-хоп", M320, 17, NULL, false, false},
    {"Shortparis", "Так закалялась сталь", 2019, "Пост-панк", F24_48, 10, NULL, false, false},
    {"IC3PEAK", "До свидания", 2020, "Electronic", F16, 10, NULL, false, false},
    {"Buena Vista Social Club", "Buena Vista Social Club", 1997, "Latin", F16, 14, NULL, false, false},
    {"Radiohead", "Hail to the Thief", 2003, "Alternative", F16, 14, NULL, false, false},
    {"Земфира", "Спасибо", 2007, "Рок", F16, 11, NULL, false, false},
    {"Кино", "Последний герой", 1989, "Рок", F16, 13, NULL, false, false},
    {"Сплин", "Раздвоение личности", 2007, "Рок", F16, 20, NULL, false, false},
    {"Pink Floyd", "Animals", 1977, "Rock", F24_96, 5, NULL, false, false},
    {"Massive Attack", "Heligoland", 2010, "Trip-hop", F16, 10, NULL, false, false},
    {"Daft Punk", "Human After All", 2005, "Electronic", M320, 10, NULL, false, false},
    {"Михаил Булгаков", "Мастер и Маргарита", 1967, "Аудиокнига", M256, 0, NULL, false, true},
    {"Arthur Conan Doyle", "A Study in Scarlet", 1887, "Audiobook", M256, 0, NULL, false, true},
};

static const char *const k_ru_words[] = {
    "Северный ветер", "Город", "Последний трамвай", "Звёзды над крышей", "Ночь", "Дождь", "Свет в окне", "Сны",
    "Дорога домой", "Зима", "Весна", "Небо", "Море", "Тишина", "Огни", "Полёт", "Время", "Утро", "Пыль",
    "Вода", "Письмо", "Остров", "Метро", "Колыбельная", "Январь", "Мосты", "Туман", "Тени", "Трамвай", "Сигнал",
    "Прощание", "Кино", "Бумажный самолёт", "Маяк", "Лето", "Ключи", "Выход", "Песня о ветре", "Горизонт",
    "Остановка", "Рассвет", "Невесомость", "Провода", "Ноябрь", "Дом", "Параллели",
};
static const char *const k_en_words[] = {
    "Midnight", "Glass", "Echoes", "Afterglow", "Northern Lights", "Satellite", "Paper Planes", "Undertow",
    "Silver", "Low Tide", "Runaway", "Static", "Neon", "Golden Hour", "Signals", "Home", "Harbor", "Drift",
    "Weightless", "Blue Hour", "Parallel Lines", "Slow Motion", "Wildfire", "Lanterns", "Open Water", "Ghosts",
    "Telescope", "Orbit", "Tidal", "Wanderer", "Chrome", "Firefly", "Horizon", "Nightswimming", "Daylight",
    "Hollow", "Magnetic", "Monochrome", "Arrival", "Distant Shore", "Heavy Rain", "Ashes", "Canvas", "Mirrors",
};

#define MAX_TRACKS 2000
#define MAX_ALBUMS 160
#define MAX_NAMES 96

static fake_track_t s_tracks[MAX_TRACKS];
static uint32_t s_ntracks;
static fake_album_t s_albums[MAX_ALBUMS];
static uint32_t s_nalbums;
static fake_named_t s_artists[MAX_NAMES];
static uint32_t s_nartists;
static fake_named_t s_genres[MAX_NAMES];
static uint32_t s_ngenres;
static char s_title_pool[MAX_TRACKS][96];

// ---------------------------------------------------------------------------
// Collation
// ---------------------------------------------------------------------------
static size_t next_cp(const char *s, uint32_t *cp) {
    const unsigned char *p = (const unsigned char *)s;
    if (!p[0]) {
        *cp = 0;
        return 0;
    }
    if (p[0] < 0x80) {
        *cp = p[0];
        return 1;
    }
    if ((p[0] & 0xE0) == 0xC0 && p[1]) {
        *cp = ((uint32_t)(p[0] & 0x1F) << 6) | (p[1] & 0x3F);
        return 2;
    }
    if ((p[0] & 0xF0) == 0xE0 && p[1] && p[2]) {
        *cp = ((uint32_t)(p[0] & 0x0F) << 12) | ((uint32_t)(p[1] & 0x3F) << 6) | (p[2] & 0x3F);
        return 3;
    }
    *cp = 0xFFFD;
    return 1;
}

static uint32_t fold(uint32_t cp) {
    if (cp >= 'a' && cp <= 'z') return cp - 32;
    if (cp >= 0x430 && cp <= 0x44F) return cp - 0x20;
    if (cp == 0x451 || cp == 0x401) return 0x415;
    // Latin letters with diacritics used in the demo data.
    switch (cp) {
    case 0xC1: case 0xE1: case 0xC2: case 0xE2: case 0xC6: case 0xE6: return 'A';
    case 0xD6: case 0xF6: case 0xD3: case 0xF3: return 'O';
    case 0xDC: case 0xFC: return 'U';
    case 0x158: case 0x159: return 'R';
    default: break;
    }
    if (cp >= 0x1EA0 && cp <= 0x1EB7) return 'A';
    if (cp >= 0x1EB8 && cp <= 0x1EC7) return 'E';
    if (cp >= 0x1EC8 && cp <= 0x1ECB) return 'I';
    if (cp >= 0x1ECC && cp <= 0x1EE3) return 'O';
    if (cp >= 0x1EE4 && cp <= 0x1EF1) return 'U';
    if (cp >= 0x1EF2 && cp <= 0x1EF9) return 'Y';
    return cp;
}

static uint32_t weight(uint32_t cp) {
    cp = fold(cp);
    if (cp >= '0' && cp <= '9') return 0x100 + cp;          // digits first
    if (cp >= 'A' && cp <= 'Z') return 0x1000 + cp;         // then Latin
    if (cp >= 0x410 && cp <= 0x42F) return 0x2000 + cp;     // then Cyrillic
    if (cp == ' ') return 0x10;
    return 0x80 + (cp & 0x7F);                               // punctuation before letters
}

int fake_collate(const char *a, const char *b) {
    uint32_t ca, cb;
    for (;;) {
        size_t na = next_cp(a, &ca), nb = next_cp(b, &cb);
        if (!na && !nb) return 0;
        if (!na) return -1;
        if (!nb) return 1;
        uint32_t wa = weight(ca), wb = weight(cb);
        if (wa != wb) return wa < wb ? -1 : 1;
        a += na;
        b += nb;
    }
}

uint32_t fake_index_letter(const char *s) {
    uint32_t cp;
    size_t n;
    while ((n = next_cp(s, &cp)) != 0) {
        if (cp == ' ' || cp == '(' || cp == '"' || cp == '\'') {
            s += n;
            continue;
        }
        uint32_t f = fold(cp);
        if ((f >= 'A' && f <= 'Z') || (f >= 0x410 && f <= 0x42F)) return f;
        return '#';
    }
    return '#';
}

// ---------------------------------------------------------------------------
// Build
// ---------------------------------------------------------------------------
static uint32_t hash32(const char *s, uint32_t seed) {
    uint32_t h = 2166136261u ^ seed;
    for (; *s; s++) h = (h ^ (uint8_t)*s) * 16777619u;
    return h;
}

static bool is_cyrillic(const char *s) {
    uint32_t cp;
    next_cp(s, &cp);
    return cp >= 0x400 && cp <= 0x4FF;
}

static uint32_t name_id(fake_named_t *tab, uint32_t *n, const char *name) {
    for (uint32_t i = 0; i < *n; i++)
        if (strcmp(tab[i].name, name) == 0) return i;
    if (*n >= MAX_NAMES) return 0;
    tab[*n].name = name;
    tab[*n].album_count = 0;
    return (*n)++;
}

static void sanitize(char *dst, size_t n, const char *src) {
    size_t o = 0;
    for (; *src && o + 1 < n; src++) {
        char c = *src;
        if (c == '/' || c == '\\' || c == ':' || c == '?' || c == '*' || c == '"' || c == '<' || c == '>' || c == '|')
            c = '_';
        dst[o++] = c;
    }
    dst[o] = '\0';
}

static void set_format(fake_album_t *a, uint8_t fmt) {
    a->fmt.channels = 2;
    a->fmt.dop = false;
    switch (fmt) {
    case F24_48: a->codec = CODEC_FLAC; a->fmt.sample_rate = 48000; a->fmt.bits = 24; a->kbps = 1850; break;
    case F24_96: a->codec = CODEC_FLAC; a->fmt.sample_rate = 96000; a->fmt.bits = 24; a->kbps = 3400; break;
    case F24_192: a->codec = CODEC_FLAC; a->fmt.sample_rate = 192000; a->fmt.bits = 24; a->kbps = 6500; break;
    case M320: a->codec = CODEC_MP3; a->fmt.sample_rate = 44100; a->fmt.bits = 16; a->kbps = 320; break;
    case M256: a->codec = CODEC_MP3; a->fmt.sample_rate = 44100; a->fmt.bits = 16; a->kbps = 256; break;
    case OGG: a->codec = CODEC_VORBIS; a->fmt.sample_rate = 44100; a->fmt.bits = 16; a->kbps = 256; break;
    case DSD:  // DSD64 as DoP
        a->codec = CODEC_DSF; a->fmt.sample_rate = 176400; a->fmt.bits = 24; a->fmt.dop = true; a->kbps = 5645;
        break;
    case W16: a->codec = CODEC_WAV; a->fmt.sample_rate = 44100; a->fmt.bits = 16; a->kbps = 1411; break;
    case F16_48: a->codec = CODEC_FLAC; a->fmt.sample_rate = 48000; a->fmt.bits = 16; a->kbps = 900; break;
    case F16:
    default: a->codec = CODEC_FLAC; a->fmt.sample_rate = 44100; a->fmt.bits = 16; a->kbps = 880; break;
    }
}

static const char *ext_of(codec_id_t c) {
    switch (c) {
    case CODEC_MP3: return "mp3";
    case CODEC_VORBIS: return "ogg";
    case CODEC_DSF: return "dsf";
    case CODEC_WAV: return "wav";
    default: return "flac";
    }
}

static uint32_t split_list(const char *list, const char **out, uint32_t max) {
    // Titles are copied into s_title_pool so they stay valid.
    static uint32_t pool_used;
    uint32_t n = 0;
    const char *p = list;
    while (*p && n < max && pool_used < MAX_TRACKS) {
        const char *bar = strchr(p, '|');
        size_t len = bar ? (size_t)(bar - p) : strlen(p);
        if (len >= sizeof s_title_pool[0]) len = sizeof s_title_pool[0] - 1;
        memcpy(s_title_pool[pool_used], p, len);
        s_title_pool[pool_used][len] = '\0';
        out[n++] = s_title_pool[pool_used++];
        p = bar ? bar + 1 : p + len;
    }
    return n;
}

void fake_data_build(void) {
    if (s_nalbums) return;
    const char *titles[64];
    for (size_t ai = 0; ai < sizeof k_albums / sizeof k_albums[0] && s_nalbums < MAX_ALBUMS; ai++) {
        const demo_album_t *d = &k_albums[ai];
        fake_album_t *a = &s_albums[s_nalbums];
        memset(a, 0, sizeof *a);
        a->title = d->album;
        a->artist = d->artist;
        a->year = d->year;
        a->genre = d->genre;
        a->book = d->book;
        a->has_cover = !d->no_cover && !d->book;
        a->artist_id = name_id(s_artists, &s_nartists, d->artist);
        s_artists[a->artist_id].album_count++;
        a->genre_id = name_id(s_genres, &s_ngenres, d->genre);
        s_genres[a->genre_id].album_count++;
        set_format(a, d->fmt);
        char sa[96], sb[128];
        sanitize(sa, sizeof sa, d->artist);
        sanitize(sb, sizeof sb, d->album);
        if (d->book)
            snprintf(a->dir, sizeof a->dir, "/sdcard/Audiobooks/%s - %s", sa, sb);
        else
            snprintf(a->dir, sizeof a->dir, "/sdcard/Music/%s/%u - %s", sa, (unsigned)d->year, sb);

        // Track titles: a real list, or generated from the word pool of the artist's language.
        const char *list = d->list;
        if (strcmp(d->album, "OK Computer") == 0) list = k_ok_computer;
        if (strcmp(d->album, "The Dark Side of the Moon") == 0) list = k_dsotm;
        if (strcmp(d->album, "Discovery") == 0) list = k_discovery;
        if (strcmp(d->album, "Kind of Blue") == 0) list = k_kind_of_blue;
        if (strcmp(d->album, "Группа крови") == 0) list = k_gruppa_krovi;
        if (strcmp(d->album, "Мастер и Маргарита") == 0) list = k_master;
        if (strcmp(d->album, "A Study in Scarlet") == 0) list = k_scarlet;
        uint32_t n;
        if (list) {
            n = split_list(list, titles, 64);
        } else {
            n = d->ntracks;
            if (n > 64) n = 64;
            bool ru = is_cyrillic(d->artist) || is_cyrillic(d->album);
            const char *const *pool = ru ? k_ru_words : k_en_words;
            uint32_t pool_n = ru ? (uint32_t)(sizeof k_ru_words / sizeof k_ru_words[0])
                                 : (uint32_t)(sizeof k_en_words / sizeof k_en_words[0]);
            uint32_t h = hash32(d->album, 7);
            for (uint32_t i = 0; i < n; i++) titles[i] = pool[(h + i * 7u + i * i) % pool_n];
        }
        a->first_track = s_ntracks;
        for (uint32_t i = 0; i < n && s_ntracks < MAX_TRACKS; i++) {
            fake_track_t *t = &s_tracks[s_ntracks];
            t->title = titles[i];
            t->artist = d->artist;
            t->album = s_nalbums;
            t->track_no = (uint16_t)(i + 1);
            uint32_t h = hash32(titles[i], (uint32_t)(ai * 131 + i));
            t->duration_ms = d->book ? (14u * 60u + h % (26u * 60u)) * 1000u : (150u + h % 290u) * 1000u;
            char st[112];
            sanitize(st, sizeof st, titles[i]);
            snprintf(t->path, sizeof t->path, "%s/%02u - %s.%s", a->dir, (unsigned)(i + 1), st, ext_of(a->codec));
            t->mtime = 1600000000u + (uint32_t)(ai * 86400u * 9u) % 150000000u + i;
            a->duration_ms += t->duration_ms;
            s_ntracks++;
        }
        a->track_count = s_ntracks - a->first_track;
        s_nalbums++;
    }
}

uint32_t fake_track_count(void) { return s_ntracks; }
const fake_track_t *fake_track(uint32_t id) { return id < s_ntracks ? &s_tracks[id] : NULL; }
uint32_t fake_album_count(void) { return s_nalbums; }
const fake_album_t *fake_album(uint32_t id) { return id < s_nalbums ? &s_albums[id] : NULL; }
uint32_t fake_artist_count(void) { return s_nartists; }
const fake_named_t *fake_artist(uint32_t id) { return id < s_nartists ? &s_artists[id] : NULL; }
uint32_t fake_genre_count(void) { return s_ngenres; }
const fake_named_t *fake_genre(uint32_t id) { return id < s_ngenres ? &s_genres[id] : NULL; }

lib_id_t fake_track_by_path(const char *path) {
    if (!path || !*path) return LIB_ID_NONE;
    for (uint32_t i = 0; i < s_ntracks; i++)
        if (strcmp(s_tracks[i].path, path) == 0) return i;
    return LIB_ID_NONE;
}
