// SPDX-License-Identifier: Apache-2.0
// UI text helpers: strings, plurals, numbers, durations, UTF-8, index letters,
// ellipsis and word wrap with the real fonts, contrast of the theme colours.
#include <math.h>
#include <stdlib.h>

#include "lvgl.h"
#include "test.h"
#include "ui_priv.h"

static bool valid_utf8(const char *s) {
    while (*s) {
        uint32_t cp;
        size_t n = ui_utf8_next(s, &cp);
        if (n == 0 || cp == 0xFFFD) return false;
        s += n;
    }
    return true;
}

// Sequence of printf conversions in a format string ("%s%u").
static void conversions(const char *fmt, char *out, size_t n) {
    size_t o = 0;
    for (const char *p = fmt; *p && o + 2 < n; p++) {
        if (*p != '%') continue;
        p++;
        if (*p == '\0') break;  // trailing '%'
        if (*p == '%') continue;
        while (*p && strchr("0123456789.-+ l", *p)) p++;
        if (*p == '\0') break;
        out[o++] = *p;
    }
    out[o] = '\0';
}

TEST(all_strings_present) {
    for (int lang = 0; lang < 2; lang++) {
        i18n_set_lang((ui_lang_t)lang);
        for (int id = 0; id < TR_COUNT; id++) {
            const char *s = tr((tr_id_t)id);
            CHECK(s != NULL);
            if (!s || !*s || strcmp(s, "?") == 0) printf("  missing string %d (lang %d)\n", id, lang);
            CHECK(s && *s && strcmp(s, "?") != 0);
            CHECK(valid_utf8(s));
        }
    }
    CHECK_STR(tr(TR_COUNT), "?");
    CHECK_STR(tr((tr_id_t)-1), "?");
}

TEST(format_strings_match) {
    // Both languages must use the same printf conversions in the same order.
    for (int id = 0; id < TR_COUNT; id++) {
        char ru[16], en[16];
        i18n_set_lang(LANG_RU);
        conversions(tr((tr_id_t)id), ru, sizeof ru);
        i18n_set_lang(LANG_EN);
        conversions(tr((tr_id_t)id), en, sizeof en);
        if (strcmp(ru, en) != 0) printf("  format mismatch in string %d: %s vs %s\n", id, ru, en);
        CHECK_STR(ru, en);
    }
}

TEST(russian_plurals) {
    i18n_set_lang(LANG_RU);
    char b[64];
    struct {
        uint32_t n;
        const char *want;
    } cases[] = {{0, "0 треков"},   {1, "1 трек"},     {2, "2 трека"},     {4, "4 трека"},   {5, "5 треков"},
                 {11, "11 треков"}, {12, "12 треков"}, {14, "14 треков"},  {21, "21 трек"},  {22, "22 трека"},
                 {25, "25 треков"}, {101, "101 трек"}, {111, "111 треков"}, {1004, "1004 трека"}};
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        tr_count(TR_TRACKS_FMT, cases[i].n, b, sizeof b);
        CHECK_STR(b, cases[i].want);
    }
    tr_count(TR_ALBUMS_FMT, 3, b, sizeof b);
    CHECK_STR(b, "3 альбома");
    tr_count(TR_CHAPTERS_FMT, 1, b, sizeof b);
    CHECK_STR(b, "1 глава");
    tr_count(TR_DEVICES_FMT, 5, b, sizeof b);
    CHECK_STR(b, "5 устройств");
    tr_count(TR_TRACKS_FMT, 12345, b, sizeof b);
    CHECK_STR(b, "12\xC2\xA0" "345 треков");
}

TEST(english_plurals_and_numbers) {
    i18n_set_lang(LANG_EN);
    char b[64];
    tr_count(TR_TRACKS_FMT, 1, b, sizeof b);
    CHECK_STR(b, "1 track");
    tr_count(TR_TRACKS_FMT, 0, b, sizeof b);
    CHECK_STR(b, "0 tracks");
    tr_count(TR_ALBUMS_FMT, 1356, b, sizeof b);
    CHECK_STR(b, "1,356 albums");
    tr_number(1234567, b, sizeof b);
    CHECK_STR(b, "1,234,567");
    i18n_set_lang(LANG_RU);
    tr_number(1356, b, sizeof b);
    CHECK_STR(b, "1356");  // Russian groups from five digits
    tr_number(0, b, sizeof b);
    CHECK_STR(b, "0");
    // Small buffers are truncated, never overflowed.
    char small[4];
    tr_count(TR_TRACKS_FMT, 25, small, sizeof small);
    CHECK(strlen(small) < sizeof small);
}

TEST(durations) {
    char b[32];
    tr_duration(0, b, sizeof b);
    CHECK_STR(b, "0:00");
    tr_duration(61000, b, sizeof b);
    CHECK_STR(b, "1:01");
    tr_duration(3725000, b, sizeof b);
    CHECK_STR(b, "1:02:05");
    tr_duration(599999, b, sizeof b);
    CHECK_STR(b, "9:59");
    i18n_set_lang(LANG_RU);
    tr_duration_words(30, b, sizeof b);
    CHECK_STR(b, "30 с");
    tr_duration_words(1800, b, sizeof b);
    CHECK_STR(b, "30 мин");
    tr_duration_words(5400, b, sizeof b);
    CHECK_STR(b, "1 ч 30 мин");
    tr_duration_words(7200, b, sizeof b);
    CHECK_STR(b, "2 ч");
    i18n_set_lang(LANG_EN);
    tr_duration_words(5400, b, sizeof b);
    CHECK_STR(b, "1 h 30 min");
    i18n_set_lang(LANG_RU);
}

TEST(utf8_decoder) {
    uint32_t cp;
    CHECK_EQ_INT(ui_utf8_next("A", &cp), 1);
    CHECK_EQ_INT(cp, 'A');
    CHECK_EQ_INT(ui_utf8_next("\xD0\xAF", &cp), 2);  // Я
    CHECK_EQ_INT(cp, 0x42F);
    CHECK_EQ_INT(ui_utf8_next("\xE2\x80\xA6", &cp), 3);  // …
    CHECK_EQ_INT(cp, 0x2026);
    CHECK_EQ_INT(ui_utf8_next("\xF0\x9F\x8E\xB5", &cp), 4);  // 🎵
    CHECK_EQ_INT(cp, 0x1F3B5);
    CHECK_EQ_INT(ui_utf8_next("", &cp), 0);
    CHECK_EQ_INT(ui_utf8_next("\x80zz", &cp), 1);  // stray continuation byte
    CHECK_EQ_INT(cp, 0xFFFD);
    CHECK_EQ_INT(ui_utf8_next("\xD0", &cp), 1);  // truncated at the terminator
    CHECK_EQ_INT(cp, 0xFFFD);
    CHECK_EQ_INT(ui_utf8_next("\xC0\xAF", &cp), 2);  // overlong '/'
    CHECK_EQ_INT(cp, 0xFFFD);
    CHECK_EQ_INT(ui_utf8_next("\xED\xA0\x80", &cp), 3);  // surrogate
    CHECK_EQ_INT(cp, 0xFFFD);
}

TEST(broken_utf8) {
    char s[] = "ab\xD0" "c\xFF\xE2\x80";
    ui_text_sanitize(s);
    CHECK_STR(s, "ab?c???");
    char ok[] = "Звезда \xEF\xBF\xBD";  // a real U+FFFD stays
    ui_text_sanitize(ok);
    CHECK_STR(ok, "Звезда \xEF\xBF\xBD");
    char out[64];
    ui_text_fit(UI_FONT_BODY, "x\xFFy", 500, out, sizeof out);
    CHECK_STR(out, "x?y");
    ui_text_wrap(UI_FONT_BODY, "\xC3\x28 broken", 500, 2, out, sizeof out);
    CHECK(valid_utf8(out));
    ui_text_sanitize(NULL);
}

TEST(index_letters) {
    CHECK_EQ_INT(ui_letter_normalize('a'), 'A');
    CHECK_EQ_INT(ui_letter_normalize(0x451), 0x415);  // ё -> Е
    CHECK_EQ_INT(ui_letter_normalize(0x44F), 0x42F);  // я -> Я
    CHECK_EQ_INT(ui_letter_normalize(0xC1), 'A');     // Á
    CHECK_EQ_INT(ui_letter_normalize(0x1EED), 'U');   // ử
    CHECK_EQ_INT(ui_letter_normalize(0x159), 'R');    // ř
    CHECK_EQ_INT(ui_letter_normalize('5'), '#');
    CHECK_EQ_INT(ui_letter_normalize(0x3A9), '#');    // Ω
    CHECK_EQ_INT(ui_letter_normalize(0x456), 0x418);  // і -> И
    CHECK_EQ_INT(ui_text_letter("The Beatles"), 'T');
    CHECK_EQ_INT(ui_text_letter("(What's the Story)"), 'W');
    CHECK_EQ_INT(ui_text_letter("  ёлка"), 0x415);
    CHECK_EQ_INT(ui_text_letter(""), '#');
    CHECK_EQ_INT(ui_text_letter(NULL), '#');
    CHECK_EQ_INT(ui_text_letter("1984"), '#');
    char b[5];
    ui_letter_utf8(0x416, b);
    CHECK_STR(b, "Ж");
    ui_letter_utf8('q', b);
    CHECK_STR(b, "Q");
}

TEST(ellipsis) {
    char out[256];
    const char *s = "Symphony No. 9 \"From the New World\" — Allegro con fuoco";
    CHECK(!ui_text_fit(UI_FONT_BODY, "Кино", 200, out, sizeof out));
    CHECK_STR(out, "Кино");
    for (int32_t w = 10; w < 300; w += 17) {
        bool cut = ui_text_fit(UI_FONT_BODY, s, w, out, sizeof out);
        CHECK(ui_text_width(UI_FONT_BODY, out) <= w);
        CHECK(valid_utf8(out));
        if (cut && out[0]) CHECK(strstr(out, UI_ELLIPSIS) != NULL);
    }
    // Cyrillic is cut on code point boundaries.
    ui_text_fit(UI_FONT_BODY, "Звезда по имени Солнце", 60, out, sizeof out);
    CHECK(valid_utf8(out));
    CHECK(strlen(out) > 0);
    // Control characters become spaces; nothing fits in 1 px.
    ui_text_fit(UI_FONT_BODY, "a\nb", 200, out, sizeof out);
    CHECK_STR(out, "a b");
    ui_text_fit(UI_FONT_BODY, "Long text", 1, out, sizeof out);
    CHECK_STR(out, "");
    // Destination smaller than the text.
    char tiny[6];
    ui_text_fit(UI_FONT_BODY, "Мастер и Маргарита", 500, tiny, sizeof tiny);
    CHECK(valid_utf8(tiny));
}

TEST(word_wrap) {
    char out[512];
    const char *s = "Exit Music (For a Film) and a very long subtitle that keeps going";
    int lines = ui_text_wrap(UI_FONT_TITLE, s, 148, 2, out, sizeof out);
    CHECK_EQ_INT(lines, 2);
    char *nl = strchr(out, '\n');
    CHECK(nl != NULL);
    if (nl) {
        *nl = '\0';
        CHECK(ui_text_width(UI_FONT_TITLE, out) <= 148);
        CHECK(ui_text_width(UI_FONT_TITLE, nl + 1) <= 148);
        CHECK(strstr(nl + 1, UI_ELLIPSIS) != NULL);
    }
    lines = ui_text_wrap(UI_FONT_TITLE, "Time", 148, 2, out, sizeof out);
    CHECK_EQ_INT(lines, 1);
    CHECK_STR(out, "Time");
    // A single word longer than the line is broken inside the word.
    lines = ui_text_wrap(UI_FONT_BODY, "Ааааааааааааааааааааааааааааааааааааааа", 80, 3, out, sizeof out);
    CHECK(lines >= 2);
    CHECK(valid_utf8(out));
    CHECK_EQ_INT(ui_text_wrap(UI_FONT_BODY, "", 80, 2, out, sizeof out), 0);
    CHECK_EQ_INT(ui_text_wrap(UI_FONT_BODY, NULL, 80, 2, out, sizeof out), 0);
}

TEST(line_break) {
    size_t next;
    const char *s = "one two three\nfour";
    size_t len = ui_text_line_break(UI_FONT_SMALL, s, 1000, &next);
    CHECK_EQ_INT(len, 13);
    CHECK_EQ_INT(next, 14);
    len = ui_text_line_break(UI_FONT_SMALL, s, ui_text_width(UI_FONT_SMALL, "one two"), &next);
    CHECK_EQ_INT(len, 7);
    CHECK_EQ_INT(next, 8);
    len = ui_text_line_break(UI_FONT_SMALL, "abc", 1, &next);  // always progresses
    CHECK_EQ_INT(len, 1);
    CHECK_EQ_INT(next, 1);
}

TEST(number_formats) {
    char b[48];
    i18n_set_lang(LANG_RU);
    ui_fmt_db(-18.0f, b, sizeof b);
    CHECK_STR(b, UI_MINUS "18" UI_NBSP "дБ");
    ui_fmt_db(-6.5f, b, sizeof b);
    CHECK_STR(b, UI_MINUS "6,5" UI_NBSP "дБ");
    ui_fmt_db(0.02f, b, sizeof b);
    CHECK_STR(b, "0" UI_NBSP "дБ");
    ui_fmt_db_gain(2.5f, b, sizeof b);
    CHECK_STR(b, "+2,5" UI_NBSP "дБ");
    ui_fmt_rate(44100, b, sizeof b);
    CHECK_STR(b, "44,1" UI_NBSP "кГц");
    ui_fmt_percent(87, b, sizeof b);
    CHECK_STR(b, "87" UI_NBSP "%");
    ui_fmt_bytes(86u * 1024u, b, sizeof b);
    CHECK_STR(b, "86" UI_NBSP "КБ");
    ui_fmt_bytes(2410u * 1024u, b, sizeof b);
    CHECK_STR(b, "2,4" UI_NBSP "МБ");
    ui_fmt_bytes(22871838720ull, b, sizeof b);
    CHECK_STR(b, "21,3" UI_NBSP "ГБ");
    i18n_set_lang(LANG_EN);
    ui_fmt_db(-6.5f, b, sizeof b);
    CHECK_STR(b, UI_MINUS "6.5" UI_NBSP "dB");
    ui_fmt_percent(87, b, sizeof b);
    CHECK_STR(b, "87%");
    i18n_set_lang(LANG_RU);
}

TEST(audio_format_labels) {
    char b[48];
    audio_format_t f = {96000, 2, 24, false};
    ui_fmt_format_short(CODEC_FLAC, &f, 3400, b, sizeof b);
    CHECK_STR(b, "FLAC 24/96");
    audio_format_t cd = {44100, 2, 16, false};
    i18n_set_lang(LANG_EN);
    ui_fmt_format_short(CODEC_FLAC, &cd, 900, b, sizeof b);
    CHECK_STR(b, "FLAC 16/44.1");
    i18n_set_lang(LANG_RU);
    ui_fmt_format_short(CODEC_FLAC, &cd, 900, b, sizeof b);
    CHECK_STR(b, "FLAC 16/44,1");
    ui_fmt_format_short(CODEC_MP3, &cd, 320, b, sizeof b);
    CHECK_STR(b, "MP3 320");
    audio_format_t dop = {176400, 2, 24, true};
    ui_fmt_format_short(CODEC_DSF, &dop, 0, b, sizeof b);
    CHECK_STR(b, "DSD64");
    dop.sample_rate = 352800;
    ui_fmt_format_short(CODEC_DSF, &dop, 0, b, sizeof b);
    CHECK_STR(b, "DSD128");
    ui_fmt_format_short(CODEC_UNKNOWN, &cd, 0, b, sizeof b);
    CHECK_STR(b, "");
}

TEST(themes) {
    for (int i = 0; i < 3; i++) {
        theme_set((ui_theme_t)i);
        const ui_theme_colors_t *t = theme();
        CHECK_EQ_INT(t->id, i);
        // The selection must stay readable: accent and its text differ clearly.
        int32_t da = (int32_t)lv_color_luminance(t->accent) - (int32_t)lv_color_luminance(t->on_accent);
        CHECK(da > 60 || da < -60);
        int32_t dt = (int32_t)lv_color_luminance(t->text) - (int32_t)lv_color_luminance(t->bg);
        CHECK(dt > 150 || dt < -150);
    }
    theme_set((ui_theme_t)99);  // unknown -> dark
    CHECK_EQ_INT(theme()->id, THEME_DARK);
}

// WCAG 2 relative luminance and contrast ratio (times 100).
static double srgb_lin(uint8_t c) {
    double v = c / 255.0;
    return v <= 0.04045 ? v / 12.92 : pow((v + 0.055) / 1.055, 2.4);
}

static double rel_lum(lv_color_t c) {
    return 0.2126 * srgb_lin(c.red) + 0.7152 * srgb_lin(c.green) + 0.0722 * srgb_lin(c.blue);
}

static int contrast100(lv_color_t a, lv_color_t b) {
    double la = rel_lum(a), lb = rel_lum(b);
    if (la < lb) {
        double t = la;
        la = lb;
        lb = t;
    }
    return (int)((la + 0.05) / (lb + 0.05) * 100.0);
}

TEST(theme_contrast) {
    // All text colours are used for 12-16 px text on bg and surface (status bar, sheets):
    // 4.5:1 at least in every theme, including the selected row (on_accent on accent).
    for (int i = 0; i < 3; i++) {
        theme_set((ui_theme_t)i);
        const ui_theme_colors_t *t = theme();
        const lv_color_t fg[] = {t->text, t->text_dim, t->accent, t->good, t->warn};
        for (size_t k = 0; k < CORE_ARRAY_SIZE(fg); k++) {
            int on_bg = contrast100(fg[k], t->bg), on_surface = contrast100(fg[k], t->surface);
            if (on_bg < 450 || on_surface < 450) printf("  theme %d colour %u: %d / %d\n", i, (unsigned)k, on_bg, on_surface);
            CHECK(on_bg >= 450);
            CHECK(on_surface >= 450);
        }
        CHECK(contrast100(t->on_accent, t->accent) >= 450);
    }
    theme_set(THEME_DARK);
}

TEST_MAIN({
    lv_init();
    RUN(all_strings_present);
    RUN(format_strings_match);
    RUN(russian_plurals);
    RUN(english_plurals_and_numbers);
    RUN(durations);
    RUN(utf8_decoder);
    RUN(broken_utf8);
    RUN(index_letters);
    RUN(ellipsis);
    RUN(word_wrap);
    RUN(line_break);
    RUN(number_formats);
    RUN(audio_format_labels);
    RUN(themes);
    RUN(theme_contrast);
})
