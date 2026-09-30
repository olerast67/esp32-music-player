// SPDX-License-Identifier: Apache-2.0
// Tiny JSON support for the web API (ESP-IDF v6.1 no longer bundles cJSON).
//
// Writer: streams into a fixed buffer and hands full buffers to a flush callback, so a
// listing of thousands of files needs no big allocation. Strings are escaped, invalid
// UTF-8 becomes U+FFFD, NaN/Inf become null. Errors are sticky: after the first failure
// every call is a no-op and jw_finish() reports it.
//
// Parser: one flat object {"key": value, ...}. Keys and string values are decoded in
// place (escapes, \uXXXX with surrogate pairs); numbers are validated against the JSON
// grammar and handed over as text. Nested objects/arrays are validated, skipped and
// reported with their type so the caller can reject them. Portable C, no ESP-IDF.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/base.h"

#ifdef __cplusplus
extern "C" {
#endif

// ------------------------------------------------------------------ writer ----
#define JW_MAX_DEPTH 16

// Receives a chunk of output. Returns 0 on success, a negative code to abort.
typedef int (*jw_flush_fn)(void *user, const char *data, size_t len);

typedef struct {
    char *buf;
    size_t cap;
    size_t len;
    jw_flush_fn flush;   // NULL: output must fit into buf (overflow -> CORE_ENOMEM)
    void *user;
    int err;
    uint32_t flushed;    // number of flush calls so far
    uint8_t depth;
    bool need_comma[JW_MAX_DEPTH + 1];
    bool after_key;
} jw_t;

void jw_init(jw_t *w, char *buf, size_t cap, jw_flush_fn flush, void *user);
void jw_obj_begin(jw_t *w);
void jw_obj_end(jw_t *w);
void jw_arr_begin(jw_t *w);
void jw_arr_end(jw_t *w);
void jw_key(jw_t *w, const char *key);
void jw_str(jw_t *w, const char *s);            // NULL writes null
void jw_strn(jw_t *w, const char *s, size_t n);
void jw_int(jw_t *w, int64_t v);
void jw_uint(jw_t *w, uint64_t v);
void jw_float(jw_t *w, float v, int decimals);  // trailing zeros trimmed: -20.0 -> -20
void jw_bool(jw_t *w, bool v);
void jw_null(jw_t *w);
// Shorthands for "key": value inside an object.
void jw_kv_str(jw_t *w, const char *key, const char *s);
void jw_kv_int(jw_t *w, const char *key, int64_t v);
void jw_kv_uint(jw_t *w, const char *key, uint64_t v);
void jw_kv_float(jw_t *w, const char *key, float v, int decimals);
void jw_kv_bool(jw_t *w, const char *key, bool v);
// Flush what is left (only when a flush callback exists). Returns CORE_OK or the first error.
int jw_finish(jw_t *w);
// Bytes currently held in the buffer (the whole document if nothing was flushed).
static inline size_t jw_len(const jw_t *w) { return w->len; }

// ------------------------------------------------------------------ parser ----
typedef enum { NJ_STRING = 0, NJ_NUMBER, NJ_BOOL, NJ_NULL, NJ_OBJECT, NJ_ARRAY } nj_type_t;

#define NJ_NUMBER_MAX 40

typedef struct {
    const char *key;            // decoded UTF-8, NUL-terminated
    nj_type_t type;
    const char *str;            // NJ_STRING: decoded value; NJ_NUMBER: number text; NJ_BOOL: "true"/"false"
    size_t str_len;             // bytes in str (a decoded string may contain "\u0000" -> rejected, see below)
    bool b;                     // NJ_BOOL
    char num[NJ_NUMBER_MAX];    // storage for NJ_NUMBER text
} nj_member_t;

// Return 0 to continue, anything else stops parsing and is returned by nj_parse_flat.
typedef int (*nj_member_cb)(const nj_member_t *m, void *user);

// Parse json[0..len) (modified in place: strings are decoded where they stand).
// Whitespace-only or empty input is an empty object. Strings containing U+0000 or
// invalid UTF-8 are rejected. Returns CORE_OK, CORE_ECORRUPT or the callback's value.
int nj_parse_flat(char *json, size_t len, nj_member_cb cb, void *user);

// Value helpers: numbers and numeric strings ("-20", " 1.5 ") are accepted.
bool nj_get_float(const nj_member_t *m, float *out);
bool nj_get_int(const nj_member_t *m, int64_t *out);
// true/false, 1/0 and the strings "true", "false", "1", "0", "on", "off", "yes", "no".
bool nj_get_bool(const nj_member_t *m, bool *out);

#ifdef __cplusplus
}
#endif
