// SPDX-License-Identifier: Apache-2.0
// JSON writer and flat-object parser for the web API (see net_json.h).
#include "net_json.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// =================================================================== writer ====

void jw_init(jw_t *w, char *buf, size_t cap, jw_flush_fn flush, void *user) {
    memset(w, 0, sizeof *w);
    w->buf = buf;
    w->cap = cap;
    w->flush = flush;
    w->user = user;
    if (!buf || cap < 8) w->err = CORE_EINVAL;
}

static void jw_flush_now(jw_t *w) {
    if (w->err || w->len == 0) return;
    if (!w->flush) {
        w->err = CORE_ENOMEM;
        return;
    }
    const int r = w->flush(w->user, w->buf, w->len);
    w->flushed++;
    w->len = 0;
    if (r != 0) w->err = r < 0 ? r : CORE_EIO;
}

static void jw_raw(jw_t *w, const char *s, size_t n) {
    while (n && !w->err) {
        if (w->len == w->cap) {
            jw_flush_now(w);
            if (w->err) return;
        }
        size_t k = w->cap - w->len;
        if (k > n) k = n;
        memcpy(w->buf + w->len, s, k);
        w->len += k;
        s += k;
        n -= k;
    }
}

static void jw_char(jw_t *w, char c) { jw_raw(w, &c, 1); }

// Separator before a value or a key.
static void jw_prefix(jw_t *w) {
    if (w->err) return;
    if (w->after_key) {
        w->after_key = false;
        return;
    }
    if (w->need_comma[w->depth]) jw_char(w, ',');
    w->need_comma[w->depth] = true;
}

static void jw_open(jw_t *w, char c) {
    jw_prefix(w);
    if (w->err) return;
    if (w->depth >= JW_MAX_DEPTH) {
        w->err = CORE_EINVAL;
        return;
    }
    jw_char(w, c);
    w->depth++;
    w->need_comma[w->depth] = false;
}

static void jw_close(jw_t *w, char c) {
    if (w->err) return;
    if (w->depth == 0 || w->after_key) {
        w->err = CORE_EINVAL;
        return;
    }
    w->depth--;
    jw_char(w, c);
}

void jw_obj_begin(jw_t *w) { jw_open(w, '{'); }
void jw_obj_end(jw_t *w) { jw_close(w, '}'); }
void jw_arr_begin(jw_t *w) { jw_open(w, '['); }
void jw_arr_end(jw_t *w) { jw_close(w, ']'); }

// Length of a valid UTF-8 sequence starting at s (n bytes available), 0 if invalid.
static size_t utf8_seq_len(const unsigned char *s, size_t n) {
    const unsigned char c = s[0];
    if (c < 0x80) return 1;
    size_t len;
    uint32_t cp;
    if (c >= 0xC2 && c <= 0xDF) {
        len = 2;
        cp = c & 0x1F;
    } else if (c >= 0xE0 && c <= 0xEF) {
        len = 3;
        cp = c & 0x0F;
    } else if (c >= 0xF0 && c <= 0xF4) {
        len = 4;
        cp = c & 0x07;
    } else {
        return 0;
    }
    if (n < len) return 0;
    for (size_t i = 1; i < len; i++) {
        if ((s[i] & 0xC0) != 0x80) return 0;
        cp = (cp << 6) | (s[i] & 0x3F);
    }
    if ((len == 3 && cp < 0x800) || (len == 4 && (cp < 0x10000 || cp > 0x10FFFF))) return 0;  // overlong / range
    if (cp >= 0xD800 && cp <= 0xDFFF) return 0;                                                // surrogates
    return len;
}

static void jw_escaped(jw_t *w, const char *str, size_t n) {
    static const char hex[] = "0123456789abcdef";
    const unsigned char *s = (const unsigned char *)str;
    jw_char(w, '"');
    size_t run = 0;  // bytes copied verbatim, flushed in one go
    for (size_t i = 0; i < n && !w->err;) {
        const unsigned char c = s[i];
        if (c >= 0x20 && c != '"' && c != '\\' && c < 0x80) {
            run++;
            i++;
            continue;
        }
        if (c >= 0x80) {
            const size_t len = utf8_seq_len(s + i, n - i);
            if (len) {
                run += len;
                i += len;
                continue;
            }
        }
        jw_raw(w, (const char *)s + i - run, run);
        run = 0;
        char esc[8];
        size_t el = 2;
        esc[0] = '\\';
        switch (c) {
        case '"': esc[1] = '"'; break;
        case '\\': esc[1] = '\\'; break;
        case '\n': esc[1] = 'n'; break;
        case '\r': esc[1] = 'r'; break;
        case '\t': esc[1] = 't'; break;
        case '\b': esc[1] = 'b'; break;
        case '\f': esc[1] = 'f'; break;
        default:
            if (c < 0x20) {
                memcpy(esc, "\\u00", 4);
                esc[4] = hex[c >> 4];
                esc[5] = hex[c & 15];
                el = 6;
            } else {
                memcpy(esc, "\xEF\xBF\xBD", 3);  // invalid UTF-8 byte -> U+FFFD
                el = 3;
            }
            break;
        }
        jw_raw(w, esc, el);
        i++;
    }
    jw_raw(w, (const char *)s + n - run, run);
    jw_char(w, '"');
}

void jw_key(jw_t *w, const char *key) {
    if (w->err) return;
    if (w->after_key) {
        w->err = CORE_EINVAL;
        return;
    }
    jw_prefix(w);
    jw_escaped(w, key ? key : "", key ? strlen(key) : 0);
    jw_char(w, ':');
    w->after_key = true;
}

void jw_strn(jw_t *w, const char *s, size_t n) {
    jw_prefix(w);
    if (!s) {
        jw_raw(w, "null", 4);
        return;
    }
    jw_escaped(w, s, n);
}

void jw_str(jw_t *w, const char *s) { jw_strn(w, s, s ? strlen(s) : 0); }

void jw_int(jw_t *w, int64_t v) {
    char t[24];
    const int n = snprintf(t, sizeof t, "%lld", (long long)v);
    jw_prefix(w);
    jw_raw(w, t, (size_t)n);
}

void jw_uint(jw_t *w, uint64_t v) {
    char t[24];
    const int n = snprintf(t, sizeof t, "%llu", (unsigned long long)v);
    jw_prefix(w);
    jw_raw(w, t, (size_t)n);
}

void jw_float(jw_t *w, float v, int decimals) {
    if (!isfinite(v)) {
        jw_null(w);
        return;
    }
    if (decimals < 0) decimals = 0;
    if (decimals > 6) decimals = 6;
    char t[48];
    int n = snprintf(t, sizeof t, "%.*f", decimals, (double)v);
    if (n <= 0 || (size_t)n >= sizeof t) {
        jw_null(w);
        return;
    }
    if (decimals > 0) {  // trim "1.50" -> "1.5", "2.00" -> "2"
        while (n > 0 && t[n - 1] == '0') n--;
        if (n > 0 && t[n - 1] == '.') n--;
    }
    if (n == 2 && t[0] == '-' && t[1] == '0') {  // "-0" -> "0"
        t[0] = '0';
        n = 1;
    }
    jw_prefix(w);
    jw_raw(w, t, (size_t)n);
}

void jw_bool(jw_t *w, bool v) {
    jw_prefix(w);
    jw_raw(w, v ? "true" : "false", v ? 4 : 5);
}

void jw_null(jw_t *w) {
    jw_prefix(w);
    jw_raw(w, "null", 4);
}

void jw_kv_str(jw_t *w, const char *key, const char *s) {
    jw_key(w, key);
    jw_str(w, s);
}
void jw_kv_int(jw_t *w, const char *key, int64_t v) {
    jw_key(w, key);
    jw_int(w, v);
}
void jw_kv_uint(jw_t *w, const char *key, uint64_t v) {
    jw_key(w, key);
    jw_uint(w, v);
}
void jw_kv_float(jw_t *w, const char *key, float v, int decimals) {
    jw_key(w, key);
    jw_float(w, v, decimals);
}
void jw_kv_bool(jw_t *w, const char *key, bool v) {
    jw_key(w, key);
    jw_bool(w, v);
}

int jw_finish(jw_t *w) {
    if (!w->err && (w->depth != 0 || w->after_key)) w->err = CORE_EINVAL;
    if (!w->err && w->flush) jw_flush_now(w);
    return w->err;
}

// =================================================================== parser ====

#define NJ_MAX_DEPTH 16

typedef struct {
    char *p;
    char *end;
} nj_t;

static void nj_ws(nj_t *s) {
    while (s->p < s->end && (*s->p == ' ' || *s->p == '\t' || *s->p == '\n' || *s->p == '\r')) s->p++;
}

static int hexval(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static bool read_hex4(const char *p, const char *end, uint32_t *out) {
    if (end - p < 4) return false;
    uint32_t v = 0;
    for (int i = 0; i < 4; i++) {
        const int h = hexval(p[i]);
        if (h < 0) return false;
        v = (v << 4) | (uint32_t)h;
    }
    *out = v;
    return true;
}

static size_t utf8_put(char *out, uint32_t cp) {
    if (cp < 0x80) {
        out[0] = (char)cp;
        return 1;
    }
    if (cp < 0x800) {
        out[0] = (char)(0xC0 | (cp >> 6));
        out[1] = (char)(0x80 | (cp & 0x3F));
        return 2;
    }
    if (cp < 0x10000) {
        out[0] = (char)(0xE0 | (cp >> 12));
        out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[2] = (char)(0x80 | (cp & 0x3F));
        return 3;
    }
    out[0] = (char)(0xF0 | (cp >> 18));
    out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
    out[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
    out[3] = (char)(0x80 | (cp & 0x3F));
    return 4;
}

// Decode a string token in place. On entry s->p is at the opening quote. The decoded
// text starts right after the quote and is NUL-terminated; it is never longer than the
// source, so writing the terminator can at most overwrite the closing quote.
static bool nj_string(nj_t *s, char **out, size_t *out_len) {
    if (s->p >= s->end || *s->p != '"') return false;
    char *src = ++s->p;
    char *dst = src;
    char *start = dst;
    while (src < s->end) {
        unsigned char c = (unsigned char)*src;
        if (c == '"') {
            s->p = src + 1;
            *dst = 0;
            *out = start;
            *out_len = (size_t)(dst - start);
            return true;
        }
        if (c < 0x20) return false;  // raw control characters are not allowed
        if (c == '\\') {
            if (src + 1 >= s->end) return false;
            const char e = src[1];
            src += 2;
            switch (e) {
            case '"': *dst++ = '"'; break;
            case '\\': *dst++ = '\\'; break;
            case '/': *dst++ = '/'; break;
            case 'b': *dst++ = '\b'; break;
            case 'f': *dst++ = '\f'; break;
            case 'n': *dst++ = '\n'; break;
            case 'r': *dst++ = '\r'; break;
            case 't': *dst++ = '\t'; break;
            case 'u': {
                uint32_t cp;
                if (!read_hex4(src, s->end, &cp)) return false;
                src += 4;
                if (cp >= 0xD800 && cp <= 0xDBFF) {  // high surrogate: a low one must follow
                    uint32_t lo;
                    if (s->end - src < 6 || src[0] != '\\' || src[1] != 'u' || !read_hex4(src + 2, s->end, &lo) ||
                        lo < 0xDC00 || lo > 0xDFFF)
                        return false;
                    src += 6;
                    cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                    return false;  // lone low surrogate
                }
                if (cp == 0) return false;  // embedded NUL would truncate C strings
                dst += utf8_put(dst, cp);
                break;
            }
            default: return false;
            }
            continue;
        }
        if (c >= 0x80) {
            const size_t len = utf8_seq_len((const unsigned char *)src, (size_t)(s->end - src));
            if (!len) return false;
            memmove(dst, src, len);
            dst += len;
            src += len;
            continue;
        }
        *dst++ = (char)c;
        src++;
    }
    return false;  // unterminated
}

static bool nj_number(nj_t *s, char *out, size_t out_size) {
    const char *b = s->p;
    char *p = s->p;
    if (p < s->end && *p == '-') p++;
    if (p >= s->end) return false;
    if (*p == '0') {
        p++;
    } else if (*p >= '1' && *p <= '9') {
        while (p < s->end && *p >= '0' && *p <= '9') p++;
    } else {
        return false;
    }
    if (p < s->end && *p == '.') {
        p++;
        if (p >= s->end || !(*p >= '0' && *p <= '9')) return false;
        while (p < s->end && *p >= '0' && *p <= '9') p++;
    }
    if (p < s->end && (*p == 'e' || *p == 'E')) {
        p++;
        if (p < s->end && (*p == '+' || *p == '-')) p++;
        if (p >= s->end || !(*p >= '0' && *p <= '9')) return false;
        while (p < s->end && *p >= '0' && *p <= '9') p++;
    }
    const size_t n = (size_t)(p - b);
    if (n >= out_size) return false;
    memcpy(out, b, n);
    out[n] = 0;
    s->p = p;
    return true;
}

static bool nj_literal(nj_t *s, const char *lit) {
    const size_t n = strlen(lit);
    if ((size_t)(s->end - s->p) < n || memcmp(s->p, lit, n) != 0) return false;
    s->p += n;
    return true;
}

static bool nj_skip_value(nj_t *s, int depth);

static bool nj_skip_container(nj_t *s, int depth, char close) {
    if (depth > NJ_MAX_DEPTH) return false;
    s->p++;  // '{' or '['
    nj_ws(s);
    if (s->p < s->end && *s->p == close) {
        s->p++;
        return true;
    }
    for (;;) {
        nj_ws(s);
        if (close == '}') {
            char *k;
            size_t kl;
            if (!nj_string(s, &k, &kl)) return false;
            nj_ws(s);
            if (s->p >= s->end || *s->p != ':') return false;
            s->p++;
            nj_ws(s);
        }
        if (!nj_skip_value(s, depth)) return false;
        nj_ws(s);
        if (s->p >= s->end) return false;
        if (*s->p == ',') {
            s->p++;
            continue;
        }
        if (*s->p == close) {
            s->p++;
            return true;
        }
        return false;
    }
}

static bool nj_skip_value(nj_t *s, int depth) {
    if (s->p >= s->end) return false;
    char num[NJ_NUMBER_MAX];
    switch (*s->p) {
    case '{': return nj_skip_container(s, depth + 1, '}');
    case '[': return nj_skip_container(s, depth + 1, ']');
    case '"': {
        char *v;
        size_t vl;
        return nj_string(s, &v, &vl);
    }
    case 't': return nj_literal(s, "true");
    case 'f': return nj_literal(s, "false");
    case 'n': return nj_literal(s, "null");
    default: return nj_number(s, num, sizeof num);
    }
}

int nj_parse_flat(char *json, size_t len, nj_member_cb cb, void *user) {
    if (!json && len) return CORE_EINVAL;
    nj_t s = {json, json + len};
    // UTF-8 byte order mark from some editors / tools.
    if (len >= 3 && (unsigned char)json[0] == 0xEF && (unsigned char)json[1] == 0xBB && (unsigned char)json[2] == 0xBF)
        s.p += 3;
    nj_ws(&s);
    if (s.p == s.end) return CORE_OK;  // empty body = empty object
    if (*s.p != '{') return CORE_ECORRUPT;
    s.p++;
    nj_ws(&s);
    if (s.p < s.end && *s.p == '}') {
        s.p++;
        nj_ws(&s);
        return s.p == s.end ? CORE_OK : CORE_ECORRUPT;
    }
    for (;;) {
        nj_member_t m;
        memset(&m, 0, sizeof m);
        nj_ws(&s);
        char *key;
        size_t key_len;
        if (!nj_string(&s, &key, &key_len)) return CORE_ECORRUPT;
        m.key = key;
        nj_ws(&s);
        if (s.p >= s.end || *s.p != ':') return CORE_ECORRUPT;
        s.p++;
        nj_ws(&s);
        if (s.p >= s.end) return CORE_ECORRUPT;
        switch (*s.p) {
        case '"': {
            char *v;
            if (!nj_string(&s, &v, &m.str_len)) return CORE_ECORRUPT;
            m.type = NJ_STRING;
            m.str = v;
            break;
        }
        case 't':
        case 'f':
            if (nj_literal(&s, "true")) {
                m.b = true;
            } else if (nj_literal(&s, "false")) {
                m.b = false;
            } else {
                return CORE_ECORRUPT;
            }
            m.type = NJ_BOOL;
            m.str = m.b ? "true" : "false";
            m.str_len = strlen(m.str);
            break;
        case 'n':
            if (!nj_literal(&s, "null")) return CORE_ECORRUPT;
            m.type = NJ_NULL;
            break;
        case '{':
        case '[':
            m.type = *s.p == '{' ? NJ_OBJECT : NJ_ARRAY;
            if (!nj_skip_value(&s, 0)) return CORE_ECORRUPT;
            break;
        default:
            if (!nj_number(&s, m.num, sizeof m.num)) return CORE_ECORRUPT;
            m.type = NJ_NUMBER;
            m.str = m.num;
            m.str_len = strlen(m.num);
            break;
        }
        nj_ws(&s);
        if (s.p >= s.end) return CORE_ECORRUPT;
        const char sep = *s.p;
        if (sep != ',' && sep != '}') return CORE_ECORRUPT;
        s.p++;
        if (sep == '}') {
            nj_ws(&s);
            if (s.p != s.end) return CORE_ECORRUPT;  // trailing garbage
        }
        // Members are delivered as they are parsed; a later syntax error still fails the
        // whole call, so callers collect members and act only after CORE_OK.
        if (cb) {
            const int r = cb(&m, user);
            if (r != 0) return r;
        }
        if (sep == '}') return CORE_OK;
    }
}

// ------------------------------------------------------------------ helpers ----
static const char *skip_blanks(const char *p) {
    while (*p == ' ' || *p == '\t') p++;
    return p;
}

bool nj_get_float(const nj_member_t *m, float *out) {
    if (!m || !out || (m->type != NJ_NUMBER && m->type != NJ_STRING) || !m->str) return false;
    const char *p = skip_blanks(m->str);
    if (!*p) return false;
    char *end = NULL;
    const float v = strtof(p, &end);
    if (end == p || !isfinite(v)) return false;
    if (*skip_blanks(end) != 0) return false;
    *out = v;
    return true;
}

bool nj_get_int(const nj_member_t *m, int64_t *out) {
    float f;
    if (!m || !out) return false;
    if (m->type == NJ_NUMBER || m->type == NJ_STRING) {
        const char *p = m->str ? skip_blanks(m->str) : NULL;
        if (!p || !*p) return false;
        char *end = NULL;
        const long long v = strtoll(p, &end, 10);
        if (end != p && *skip_blanks(end) == 0) {
            *out = (int64_t)v;
            return true;
        }
        // "1.0e3" and friends: accept when integral.
        if (!nj_get_float(m, &f) || f != floorf(f) || fabsf(f) > 9.0e15f) return false;
        *out = (int64_t)f;
        return true;
    }
    return false;
}

bool nj_get_bool(const nj_member_t *m, bool *out) {
    if (!m || !out) return false;
    if (m->type == NJ_BOOL) {
        *out = m->b;
        return true;
    }
    if (m->type != NJ_STRING && m->type != NJ_NUMBER) return false;
    static const char *const yes[] = {"true", "1", "on", "yes"};
    static const char *const no[] = {"false", "0", "off", "no"};
    char t[8];
    const char *p = skip_blanks(m->str ? m->str : "");
    size_t n = 0;
    while (p[n] && p[n] != ' ' && p[n] != '\t' && n + 1 < sizeof t) {
        const char c = p[n];
        t[n] = (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
        n++;
    }
    t[n] = 0;
    if (*skip_blanks(p + n) != 0) return false;
    for (size_t i = 0; i < CORE_ARRAY_SIZE(yes); i++) {
        if (strcmp(t, yes[i]) == 0) {
            *out = true;
            return true;
        }
        if (strcmp(t, no[i]) == 0) {
            *out = false;
            return true;
        }
    }
    return false;
}
