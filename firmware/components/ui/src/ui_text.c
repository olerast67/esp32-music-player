// SPDX-License-Identifier: Apache-2.0
// Text measuring, ellipsis, word wrap, index letters and number formatting.
#include <math.h>

#include "ui_priv.h"

size_t ui_utf8_next(const char *s, uint32_t *cp) {
    const uint8_t *p = (const uint8_t *)s;
    if (!p || p[0] == 0) {
        if (cp) *cp = 0;
        return 0;
    }
    uint32_t c = p[0];
    size_t len;
    uint32_t min;
    if (c < 0x80) {
        if (cp) *cp = c;
        return 1;
    } else if ((c & 0xE0) == 0xC0) {
        len = 2, c &= 0x1F, min = 0x80;
    } else if ((c & 0xF0) == 0xE0) {
        len = 3, c &= 0x0F, min = 0x800;
    } else if ((c & 0xF8) == 0xF0) {
        len = 4, c &= 0x07, min = 0x10000;
    } else {
        if (cp) *cp = 0xFFFD;
        return 1;
    }
    for (size_t i = 1; i < len; i++) {
        if ((p[i] & 0xC0) != 0x80) {  // truncated sequence (also stops at the terminator)
            if (cp) *cp = 0xFFFD;
            return i;
        }
        c = (c << 6) | (p[i] & 0x3F);
    }
    if (c < min || c > 0x10FFFF || (c >= 0xD800 && c <= 0xDFFF)) c = 0xFFFD;
    if (cp) *cp = c;
    return len;
}

static uint32_t sanitize_cp(uint32_t cp) { return (cp == '\n' || cp == '\r' || cp == '\t') ? ' ' : cp; }

// Width of one code point followed by next (kerning), as lv_text_get_size() counts it.
static int32_t glyph_w(const lv_font_t *font, uint32_t cp, uint32_t next) {
    return (int32_t)lv_font_get_glyph_width(font, sanitize_cp(cp), sanitize_cp(next));
}

int32_t ui_text_width(const lv_font_t *font, const char *s) {
    if (!s || !*s) return 0;
    int32_t w = 0;
    uint32_t cp, next;
    size_t n = ui_utf8_next(s, &cp);
    while (n) {
        s += n;
        size_t m = ui_utf8_next(s, &next);
        w += glyph_w(font, cp, next);
        cp = next;
        n = m;
    }
    return w;
}

static bool is_literal_replacement(const char *p, size_t n) {
    return n == 3 && (uint8_t)p[0] == 0xEF && (uint8_t)p[1] == 0xBF && (uint8_t)p[2] == 0xBD;
}

void ui_text_sanitize(char *s) {
    if (!s) return;
    while (*s) {
        uint32_t cp;
        size_t n = ui_utf8_next(s, &cp);
        if (cp == 0xFFFD && !is_literal_replacement(s, n)) {
            for (size_t i = 0; i < n; i++) s[i] = '?';
        }
        s += n;
    }
}

// Copy [src, src+len) into dst replacing control characters by spaces, never
// splitting a code point. Returns bytes written.
static size_t copy_clean(char *dst, size_t dst_size, const char *src, size_t len) {
    size_t o = 0;
    size_t i = 0;
    while (i < len) {
        uint32_t cp;
        size_t n = ui_utf8_next(src + i, &cp);
        if (n == 0) break;
        if (i + n > len) break;
        if (o + n + 1 > dst_size) break;
        if (cp == '\n' || cp == '\r' || cp == '\t') {
            dst[o++] = ' ';
        } else if (cp == 0xFFFD && !is_literal_replacement(src + i, n)) {
            dst[o++] = '?';  // broken UTF-8 from tags or file names never reaches LVGL
        } else {
            memcpy(dst + o, src + i, n);
            o += n;
        }
        i += n;
    }
    if (dst_size) dst[o] = '\0';
    return o;
}

// Length in bytes of the longest prefix of s that fits max_w (whole code points).
static size_t prefix_fitting(const lv_font_t *font, const char *s, int32_t max_w, int32_t *width_out) {
    int32_t w = 0;
    size_t pos = 0;
    uint32_t cp, next;
    size_t n = ui_utf8_next(s, &cp);
    while (n) {
        size_t m = ui_utf8_next(s + pos + n, &next);
        int32_t gw = glyph_w(font, cp, next);
        if (w + gw > max_w) break;
        w += gw;
        pos += n;
        cp = next;
        n = m;
    }
    if (width_out) *width_out = w;
    return pos;
}

bool ui_text_fit(const lv_font_t *font, const char *src, int32_t max_w, char *dst, size_t dst_size) {
    if (!dst || dst_size == 0) return false;
    if (!src) src = "";
    if (ui_text_width(font, src) <= max_w) {
        copy_clean(dst, dst_size, src, strlen(src));
        return false;
    }
    int32_t ell = (int32_t)lv_font_get_glyph_width(font, 0x2026, 0);
    int32_t budget = max_w - ell;
    if (budget <= 0) {
        dst[0] = '\0';
        return true;
    }
    size_t keep = prefix_fitting(font, src, budget, NULL);
    // Do not end on a space or a dangling punctuation mark before the ellipsis.
    while (keep > 0 && (src[keep - 1] == ' ' || src[keep - 1] == ',' || src[keep - 1] == '-')) keep--;
    size_t o = copy_clean(dst, dst_size, src, keep);
    if (o + sizeof(UI_ELLIPSIS) <= dst_size) memcpy(dst + o, UI_ELLIPSIS, sizeof(UI_ELLIPSIS));
    return true;
}

int ui_text_wrap(const lv_font_t *font, const char *src, int32_t max_w, int max_lines, char *dst, size_t dst_size) {
    if (!dst || dst_size == 0) return 0;
    dst[0] = '\0';
    if (!src || max_lines <= 0) return 0;
    size_t o = 0;
    int lines = 0;
    const char *p = src;
    while (*p && lines < max_lines) {
        while (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t') p++;
        if (!*p) break;
        if (lines > 0 && o + 2 < dst_size) dst[o++] = '\n';
        bool last = (lines == max_lines - 1);
        // Find the break: last space before overflow, or the overflow point itself.
        int32_t w = 0;
        size_t pos = 0, last_space = 0;
        bool overflow = false;
        uint32_t cp, next;
        size_t n = ui_utf8_next(p, &cp);
        while (n) {
            if (cp == '\n') break;  // explicit line break
            size_t m = ui_utf8_next(p + pos + n, &next);
            int32_t gw = glyph_w(font, cp, next);
            if (w + gw > max_w) {
                overflow = true;
                if (cp == ' ' && pos > 0) last_space = pos;  // break exactly at this space
                break;
            }
            if (cp == ' ') last_space = pos;
            w += gw;
            pos += n;
            cp = next;
            n = m;
        }
        size_t line_len;
        const char *rest;
        if (!overflow) {
            line_len = pos;
            rest = p + pos;
        } else if (last) {
            char tmp[256];
            ui_text_fit(font, p, max_w, tmp, sizeof tmp);
            o += copy_clean(dst + o, dst_size - o, tmp, strlen(tmp));
            lines++;
            break;
        } else if (last_space > 0) {
            line_len = last_space;
            rest = p + last_space + 1;
        } else {
            line_len = pos ? pos : ui_utf8_next(p, NULL);  // at least one code point
            rest = p + line_len;
        }
        o += copy_clean(dst + o, dst_size - o, p, line_len);
        lines++;
        p = rest;
    }
    // Drop trailing spaces.
    while (o > 0 && dst[o - 1] == ' ') dst[--o] = '\0';
    return lines;
}

// Latin Extended-A (U+0100..U+017F) folded to a base Latin letter.
static const char s_latin_ext_a[] =
    "AaAaAaCcCcCcCcDdDdEeEeEeEeEeGgGgGgGgHhHhIiIiIiIiIiIiJjKkkLlLlLlLlLlNnNnNnnNnOoOoOoOoRrRrRrSsSsSsSsTtTtTt"
    "UuUuUuUuUuUuWwYyYZzZzZzs";
// Latin-1 letters U+00C0..U+00FF ('#' for the multiplication and division signs).
static const char s_latin1[] = "AAAAAAACEEEEIIIIDNOOOOO#OUUUUYTSaaaaaaaceeeeiiiidnooooo#ouuuuyty";

uint32_t ui_letter_normalize(uint32_t cp) {
    if (cp >= 'a' && cp <= 'z') return cp - 32;
    if (cp >= 'A' && cp <= 'Z') return cp;
    if (cp >= 0x410 && cp <= 0x42F) return cp;             // А..Я
    if (cp >= 0x430 && cp <= 0x44F) return cp - 0x20;      // а..я
    if (cp == 0x401 || cp == 0x451) return 0x415;          // Ё -> Е
    if (cp >= 0xC0 && cp <= 0xFF) {
        char c = s_latin1[cp - 0xC0];
        return c == '#' ? '#' : ui_letter_normalize((uint32_t)(unsigned char)c);
    }
    if (cp >= 0x100 && cp <= 0x17F && (cp - 0x100) < sizeof(s_latin_ext_a) - 1) {
        return ui_letter_normalize((uint32_t)(unsigned char)s_latin_ext_a[cp - 0x100]);
    }
    if (cp == 0x1A0 || cp == 0x1A1) return 'O';
    if (cp == 0x1AF || cp == 0x1B0) return 'U';
    if (cp >= 0x1EA0 && cp <= 0x1EF9) {
        if (cp <= 0x1EB7) return 'A';
        if (cp <= 0x1EC7) return 'E';
        if (cp <= 0x1ECB) return 'I';
        if (cp <= 0x1EE3) return 'O';
        if (cp <= 0x1EF1) return 'U';
        return 'Y';
    }
    // Other Cyrillic letters to the closest Russian index letter.
    if ((cp >= 0x400 && cp <= 0x40F) || (cp >= 0x450 && cp <= 0x45F)) {
        static const uint16_t map[16] = {0x415, 0x415, 0x414, 0x413, 0x415, '#',   0x418, 0x418,
                                         '#',   0x41B, 0x41D, '#',   0x41A, 0x418, 0x423, 0x426};
        return map[(cp & 0x0F)];
    }
    if (cp == 0x490 || cp == 0x491) return 0x413;  // Ґ -> Г
    return '#';
}

uint32_t ui_text_letter(const char *s) {
    if (!s) return '#';
    uint32_t cp;
    size_t n;
    while ((n = ui_utf8_next(s, &cp)) != 0) {
        // Skip leading punctuation and spaces: "(What's...)" sorts under W.
        if (cp == ' ' || cp == '(' || cp == '[' || cp == '"' || cp == '\'' || cp == '.' || cp == '_' ||
            cp == 0xAB || cp == 0x201C || cp == 0x201E || cp == 0x2018) {
            s += n;
            continue;
        }
        return ui_letter_normalize(cp);
    }
    return '#';
}

void ui_letter_utf8(uint32_t letter, char out[5]) {
    uint32_t cp = ui_letter_normalize(letter);
    if (cp < 0x80) {
        out[0] = (char)cp;
        out[1] = '\0';
    } else {  // Cyrillic, always two bytes
        out[0] = (char)(0xC0 | (cp >> 6));
        out[1] = (char)(0x80 | (cp & 0x3F));
        out[2] = '\0';
    }
}

uint32_t ui_hash(const char *s) {
    uint32_t h = 2166136261u;
    if (!s) return h;
    for (; *s; s++) h = (h ^ (uint8_t)*s) * 16777619u;
    return h;
}

void ui_set_text(lv_obj_t *label, const char *text) {
    if (!label) return;
    if (!text) text = "";
    const char *cur = lv_label_get_text(label);
    if (cur && strcmp(cur, text) == 0) return;
    lv_label_set_text(label, text);
}

// ---------------------------------------------------------------------------
// Numbers. Integer arithmetic only (no double on the device).
// ---------------------------------------------------------------------------
static char dec_sep(void) { return i18n_get_lang() == LANG_EN ? '.' : ','; }

void ui_fmt_float1(float v, char *out, size_t n) {
    long t = lroundf(v * 10.0f);
    bool neg = t < 0;
    unsigned long a = (unsigned long)(neg ? -t : t);
    if (a % 10u == 0)
        snprintf(out, n, "%s%lu", neg ? UI_MINUS : "", a / 10u);
    else
        snprintf(out, n, "%s%lu%c%lu", neg ? UI_MINUS : "", a / 10u, dec_sep(), a % 10u);
}

void ui_fmt_db(float db, char *out, size_t n) {
    char num[24];
    if (db <= -120.0f) {
        snprintf(out, n, UI_MINUS "\xE2\x88\x9E %s", tr(TR_UNIT_DB));  // −∞ дБ
        return;
    }
    if (db > -0.05f && db < 0.05f) db = 0.0f;
    ui_fmt_float1(db, num, sizeof num);
    snprintf(out, n, "%s" UI_NBSP "%s", num, tr(TR_UNIT_DB));
}

void ui_fmt_db_gain(float db, char *out, size_t n) {
    char num[24];
    if (db > -0.05f && db < 0.05f) {
        snprintf(out, n, "0" UI_NBSP "%s", tr(TR_UNIT_DB));
        return;
    }
    ui_fmt_float1(db, num, sizeof num);
    snprintf(out, n, "%s%s" UI_NBSP "%s", db > 0.0f ? "+" : "", num, tr(TR_UNIT_DB));
}

void ui_fmt_rate_num(uint32_t hz, char *out, size_t n) {
    uint32_t khz10 = (hz + 50u) / 100u;  // tenths of kHz
    if (khz10 % 10u == 0)
        snprintf(out, n, "%u", (unsigned)(khz10 / 10u));
    else
        snprintf(out, n, "%u%c%u", (unsigned)(khz10 / 10u), dec_sep(), (unsigned)(khz10 % 10u));
}

void ui_fmt_rate(uint32_t hz, char *out, size_t n) {
    char num[16];
    ui_fmt_rate_num(hz, num, sizeof num);
    snprintf(out, n, "%s" UI_NBSP "%s", num, tr(TR_UNIT_KHZ));
}

const char *ui_codec_name(codec_id_t c) {
    switch (c) {
    case CODEC_WAV: return "WAV";
    case CODEC_AIFF: return "AIFF";
    case CODEC_FLAC: return "FLAC";
    case CODEC_MP3: return "MP3";
    case CODEC_VORBIS: return "OGG";
    case CODEC_OPUS: return "Opus";
    case CODEC_AAC: return "AAC";
    case CODEC_ALAC: return "ALAC";
    case CODEC_WAVPACK: return "WV";
    case CODEC_APE: return "APE";
    case CODEC_DSF: return "DSF";
    case CODEC_DFF: return "DFF";
    default: return "";
    }
}

static bool codec_lossless(codec_id_t c) {
    return c == CODEC_WAV || c == CODEC_AIFF || c == CODEC_FLAC || c == CODEC_ALAC || c == CODEC_WAVPACK ||
           c == CODEC_APE;
}

void ui_fmt_format_short(codec_id_t codec, const audio_format_t *fmt, uint32_t kbps, char *out, size_t n) {
    if (!out || n == 0) return;
    out[0] = '\0';
    if (codec == CODEC_UNKNOWN || !fmt || fmt->sample_rate == 0) return;
    if (fmt->dop || codec == CODEC_DSF || codec == CODEC_DFF) {
        // DoP at 176.4 kHz carries DSD64, 352.8 kHz DSD128.
        unsigned mult = fmt->dop ? (unsigned)(fmt->sample_rate / 2756u) : 64u;
        if (mult < 64) mult = 64;
        snprintf(out, n, "DSD%u", mult);
        return;
    }
    char rate[16];
    ui_fmt_rate_num(fmt->sample_rate, rate, sizeof rate);
    if (codec_lossless(codec))
        snprintf(out, n, "%s %u/%s", ui_codec_name(codec), (unsigned)fmt->bits, rate);
    else if (kbps > 0)
        snprintf(out, n, "%s %u", ui_codec_name(codec), (unsigned)kbps);
    else
        snprintf(out, n, "%s %s", ui_codec_name(codec), rate);
}

void ui_fmt_bytes(uint64_t bytes, char *out, size_t n) {
    static const tr_id_t units[] = {TR_UNIT_KB, TR_UNIT_MB, TR_UNIT_GB};
    uint64_t kb = bytes / 1024u;
    if (kb < 1024u) {
        snprintf(out, n, "%u" UI_NBSP "%s", (unsigned)kb, tr(units[0]));
        return;
    }
    unsigned u = 1;
    uint64_t base = 1024u * 1024u;
    if (bytes >= base * 1024u) {
        u = 2;
        base *= 1024u;
    }
    uint64_t tenths = (bytes * 10u + base / 2u) / base;
    if (tenths >= 1000u || tenths % 10u == 0)
        snprintf(out, n, "%u" UI_NBSP "%s", (unsigned)((tenths + 5u) / 10u), tr(units[u]));
    else
        snprintf(out, n, "%u%c%u" UI_NBSP "%s", (unsigned)(tenths / 10u), dec_sep(), (unsigned)(tenths % 10u),
                 tr(units[u]));
}

void ui_fmt_percent(unsigned p, char *out, size_t n) { snprintf(out, n, "%u%s", p, tr(TR_UNIT_PERCENT)); }

size_t ui_text_line_break(const lv_font_t *font, const char *s, int32_t max_w, size_t *next) {
    size_t pos = 0, last_space = 0;
    bool have_space = false;
    int32_t w = 0;
    uint32_t cp, nx;
    size_t n = ui_utf8_next(s, &cp);
    while (n) {
        if (cp == '\n') {
            if (next) *next = pos + 1;
            return pos;
        }
        size_t m = ui_utf8_next(s + pos + n, &nx);
        int32_t gw = glyph_w(font, cp, nx);
        if (w + gw > max_w && pos > 0) {
            if (cp == ' ') {  // the text up to this space fits exactly
                if (next) *next = pos + 1;
                return pos;
            }
            if (have_space) {
                if (next) *next = last_space + 1;
                return last_space;
            }
            if (next) *next = pos;
            return pos;
        }
        if (cp == ' ') {
            last_space = pos;
            have_space = true;
        }
        w += gw;
        pos += n;
        cp = nx;
        n = m;
    }
    if (next) *next = pos;
    return pos;
}
