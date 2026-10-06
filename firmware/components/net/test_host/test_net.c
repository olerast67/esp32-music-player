// SPDX-License-Identifier: Apache-2.0
// Host tests for the portable parts of the net component: JSON writer and parser, query
// strings, path sandboxing, header values, Wi-Fi helpers and the file operations behind
// the web file manager.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/base.h"
#include "net_fs.h"
#include "net_json.h"
#include "net_settings.h"
#include "net_util.h"
#include "test.h"

// ============================================================ JSON writer ====

typedef struct {
    char data[4096];
    size_t len;
    int calls;
    int fail_at;  // flush call number that fails (0 = never)
} sink_t;

static int sink_flush(void *user, const char *d, size_t n) {
    sink_t *s = user;
    s->calls++;
    if (s->fail_at && s->calls == s->fail_at) return CORE_EIO;
    if (s->len + n >= sizeof s->data) return CORE_ENOMEM;
    memcpy(s->data + s->len, d, n);
    s->len += n;
    s->data[s->len] = 0;
    return 0;
}

static void write_sample(jw_t *w) {
    jw_obj_begin(w);
    jw_kv_str(w, "name", "Кино \"Группа крови\"\n\t\\");
    jw_kv_int(w, "neg", -42);
    jw_kv_uint(w, "big", 31457280ull * 1000ull);
    jw_kv_float(w, "vol", -20.0f, 1);
    jw_kv_float(w, "half", 1.5f, 2);
    jw_kv_float(w, "negzero", -0.0001f, 2);
    jw_kv_bool(w, "ok", true);
    jw_key(w, "none");
    jw_null(w);
    jw_key(w, "list");
    jw_arr_begin(w);
    jw_str(w, "a");
    jw_int(w, 1);
    jw_obj_begin(w);
    jw_obj_end(w);
    jw_arr_begin(w);
    jw_arr_end(w);
    jw_arr_end(w);
    jw_kv_str(w, "ctl", "\x01\x1f");
    jw_kv_str(w, "bad", "a\xff" "b\xc3");
    jw_obj_end(w);
}

static const char *k_sample_json =
    "{\"name\":\"Кино \\\"Группа крови\\\"\\n\\t\\\\\",\"neg\":-42,\"big\":31457280000,\"vol\":-20,\"half\":1.5,"
    "\"negzero\":0,\"ok\":true,\"none\":null,\"list\":[\"a\",1,{},[]],\"ctl\":\"\\u0001\\u001f\","
    "\"bad\":\"a\xEF\xBF\xBD" "b\xEF\xBF\xBD\"}";

TEST(json_writer_buffer) {
    char buf[1024];
    jw_t w;
    jw_init(&w, buf, sizeof buf, NULL, NULL);
    write_sample(&w);
    CHECK_EQ_INT(jw_finish(&w), CORE_OK);
    buf[jw_len(&w)] = 0;
    CHECK_STR(buf, k_sample_json);
}

TEST(json_writer_streaming) {
    // An 8-byte buffer forces a flush every few characters; the output must be identical.
    char buf[8];
    sink_t s;
    memset(&s, 0, sizeof s);
    jw_t w;
    jw_init(&w, buf, sizeof buf, sink_flush, &s);
    write_sample(&w);
    CHECK_EQ_INT(jw_finish(&w), CORE_OK);
    CHECK_STR(s.data, k_sample_json);
    CHECK(s.calls > 10);
}

TEST(json_writer_errors) {
    char buf[16];
    jw_t w;
    jw_init(&w, buf, sizeof buf, NULL, NULL);
    jw_obj_begin(&w);
    jw_kv_str(&w, "k", "a long value that does not fit");
    CHECK_EQ_INT(jw_finish(&w), CORE_ENOMEM);

    char big[64];
    jw_init(&w, big, sizeof big, NULL, NULL);
    jw_obj_end(&w);  // close without open
    CHECK_EQ_INT(jw_finish(&w), CORE_EINVAL);

    jw_init(&w, big, sizeof big, NULL, NULL);
    jw_obj_begin(&w);
    jw_key(&w, "dangling");
    CHECK_EQ_INT(jw_finish(&w), CORE_EINVAL);

    jw_init(&w, big, sizeof big, NULL, NULL);
    jw_obj_begin(&w);  // unclosed
    CHECK_EQ_INT(jw_finish(&w), CORE_EINVAL);

    jw_init(&w, big, sizeof big, NULL, NULL);
    for (int i = 0; i < JW_MAX_DEPTH + 1; i++) jw_arr_begin(&w);
    CHECK_EQ_INT(jw_finish(&w), CORE_EINVAL);

    // A failing flush is sticky and reported.
    char small[8];
    sink_t s;
    memset(&s, 0, sizeof s);
    s.fail_at = 2;
    jw_init(&w, small, sizeof small, sink_flush, &s);
    write_sample(&w);
    CHECK_EQ_INT(jw_finish(&w), CORE_EIO);
    CHECK_EQ_INT(s.calls, 2);

    jw_init(&w, big, sizeof big, NULL, NULL);
    jw_arr_begin(&w);
    jw_float(&w, NAN, 2);
    jw_float(&w, INFINITY, 2);
    jw_arr_end(&w);
    CHECK_EQ_INT(jw_finish(&w), CORE_OK);
    big[jw_len(&w)] = 0;
    CHECK_STR(big, "[null,null]");
}

// ============================================================ JSON parser ====

typedef struct {
    int n;
    char keys[16][32];
    char vals[16][64];
    nj_type_t types[16];
    int stop_after;
} collect_t;

static int collect_cb(const nj_member_t *m, void *user) {
    collect_t *c = user;
    if (c->n < 16) {
        core_strlcpy(c->keys[c->n], m->key, sizeof c->keys[0]);
        core_strlcpy(c->vals[c->n], m->str ? m->str : "", sizeof c->vals[0]);
        c->types[c->n] = m->type;
    }
    c->n++;
    if (c->stop_after && c->n == c->stop_after) return 77;
    return 0;
}

static int parse_str(const char *text, collect_t *c) {
    static char buf[1024];
    memset(c, 0, sizeof *c);
    const size_t n = strlen(text);
    memcpy(buf, text, n + 1);
    return nj_parse_flat(buf, n, collect_cb, c);
}

TEST(json_parse_types) {
    collect_t c;
    CHECK_EQ_INT(parse_str(" { \"cmd\" : \"volume\", \"value\": -12.5e0, \"on\": true, \"off\":false, \"x\": null,"
                           " \"obj\": {\"a\": [1, {\"b\": \"c\"}]}, \"arr\": [], \"n\": 0 } \r\n",
                           &c),
                 CORE_OK);
    CHECK_EQ_INT(c.n, 8);
    CHECK_STR(c.keys[0], "cmd");
    CHECK_STR(c.vals[0], "volume");
    CHECK_EQ_INT(c.types[0], NJ_STRING);
    CHECK_STR(c.vals[1], "-12.5e0");
    CHECK_EQ_INT(c.types[1], NJ_NUMBER);
    CHECK_EQ_INT(c.types[2], NJ_BOOL);
    CHECK_STR(c.vals[2], "true");
    CHECK_STR(c.vals[3], "false");
    CHECK_EQ_INT(c.types[4], NJ_NULL);
    CHECK_EQ_INT(c.types[5], NJ_OBJECT);
    CHECK_EQ_INT(c.types[6], NJ_ARRAY);
    CHECK_STR(c.keys[7], "n");
    CHECK_STR(c.vals[7], "0");
}

TEST(json_parse_escapes) {
    collect_t c;
    CHECK_EQ_INT(parse_str("{\"k\\u0065y\": \"a\\\"b\\\\c\\/d\\n\\u0416\\ud83c\\udfb5\", \"raw\": \"Жук ♪\"}", &c),
                 CORE_OK);
    CHECK_EQ_INT(c.n, 2);
    CHECK_STR(c.keys[0], "key");
    CHECK_STR(c.vals[0], "a\"b\\c/d\nЖ\xF0\x9F\x8E\xB5");
    CHECK_STR(c.vals[1], "Жук ♪");
    // Byte order mark and empty inputs.
    CHECK_EQ_INT(parse_str("\xEF\xBB\xBF{\"a\":1}", &c), CORE_OK);
    CHECK_EQ_INT(c.n, 1);
    CHECK_EQ_INT(parse_str("", &c), CORE_OK);
    CHECK_EQ_INT(c.n, 0);
    CHECK_EQ_INT(parse_str("  \n ", &c), CORE_OK);
    CHECK_EQ_INT(parse_str("{}", &c), CORE_OK);
    CHECK_EQ_INT(parse_str(" { } ", &c), CORE_OK);
    CHECK_EQ_INT(c.n, 0);
}

TEST(json_parse_rejects) {
    static const char *const bad[] = {
        "[1,2]",
        "{\"a\":1} x",
        "{\"a\" 1}",
        "{\"a\":1,}",
        "{\"a\":1",
        "{\"a\":\"unterminated}",
        "{\"a\":\"bad \\x escape\"}",
        "{\"a\":\"\\ud800 lone high\"}",
        "{\"a\":\"\\udc00 lone low\"}",
        "{\"a\":\"nul \\u0000 inside\"}",
        "{\"a\":\"raw \x01 control\"}",
        "{\"a\":\"bad utf8 \xC0\x80\"}",
        "{\"a\":\"bad utf8 \xED\xA0\x80\"}",
        "{\"a\":01}",
        "{\"a\":-}",
        "{\"a\":1.}",
        "{\"a\":1e}",
        "{\"a\":.5}",
        "{\"a\":tru}",
        "{\"a\":nul}",
        "{a:1}",
        "{\"a\":[1,2}",
        "{\"a\":{\"b\" 1}}",
        "{\"a\":[[[[[[[[[[[[[[[[[[[[1]]]]]]]]]]]]]]]]]]]}",
        "{\"a\":1}}",
        "\"just a string\"",
    };
    for (size_t i = 0; i < CORE_ARRAY_SIZE(bad); i++) {
        collect_t c;
        const int r = parse_str(bad[i], &c);
        if (r != CORE_ECORRUPT) printf("  accepted: %s (%d)\n", bad[i], r);
        CHECK_EQ_INT(r, CORE_ECORRUPT);
    }
    // Callback stop value is returned as is.
    collect_t c;
    memset(&c, 0, sizeof c);
    char buf[] = "{\"a\":1,\"b\":2,\"c\":3}";
    c.stop_after = 2;
    CHECK_EQ_INT(nj_parse_flat(buf, strlen(buf), collect_cb, &c), 77);
    CHECK_EQ_INT(c.n, 2);
    // Length is honoured (no NUL needed, bytes after len ignored).
    char buf2[] = "{\"a\":1}GARBAGE";
    CHECK_EQ_INT(nj_parse_flat(buf2, 7, NULL, NULL), CORE_OK);
}

TEST(json_value_helpers) {
    nj_member_t m;
    memset(&m, 0, sizeof m);
    float f = 0.0f;
    int64_t i = 0;
    bool b = false;
    m.type = NJ_NUMBER;
    m.str = "-20.5";
    CHECK(nj_get_float(&m, &f));
    CHECK_NEAR(f, -20.5, 1e-6);
    CHECK(!nj_get_int(&m, &i));
    m.str = "1e3";
    CHECK(nj_get_int(&m, &i));
    CHECK_EQ_INT(i, 1000);
    m.str = "123456";
    CHECK(nj_get_int(&m, &i));
    CHECK_EQ_INT(i, 123456);
    m.type = NJ_STRING;
    m.str = " -6 ";
    CHECK(nj_get_float(&m, &f));
    CHECK_NEAR(f, -6.0, 1e-6);
    m.str = "12abc";
    CHECK(!nj_get_float(&m, &f));
    CHECK(!nj_get_int(&m, &i));
    m.str = "";
    CHECK(!nj_get_float(&m, &f));
    m.str = "On";
    CHECK(nj_get_bool(&m, &b));
    CHECK(b);
    m.str = "no";
    CHECK(nj_get_bool(&m, &b));
    CHECK(!b);
    m.str = "maybe";
    CHECK(!nj_get_bool(&m, &b));
    m.type = NJ_BOOL;
    m.b = true;
    m.str = "true";
    CHECK(nj_get_bool(&m, &b));
    CHECK(b);
    CHECK(!nj_get_float(&m, &f));
    m.type = NJ_NULL;
    CHECK(!nj_get_bool(&m, &b));
}

// ============================================================ query / URL ====

TEST(url_decode) {
    char out[64];
    CHECK_EQ_INT(net_url_decode("%D0%9F%D1%80%D0%B8+%2B%20x", 26, out, sizeof out), CORE_OK);
    CHECK_STR(out, "При + x");
    CHECK_EQ_INT(net_url_decode("%d0%9f", 6, out, sizeof out), CORE_OK);
    CHECK_STR(out, "П");
    CHECK_EQ_INT(net_url_decode("%G0", 3, out, sizeof out), CORE_EINVAL);
    CHECK_EQ_INT(net_url_decode("%4", 2, out, sizeof out), CORE_EINVAL);
    CHECK_EQ_INT(net_url_decode("%", 1, out, sizeof out), CORE_EINVAL);
    CHECK_EQ_INT(net_url_decode("a%00b", 5, out, sizeof out), CORE_EINVAL);
    CHECK_EQ_INT(net_url_decode("%C0%80", 6, out, sizeof out), CORE_EINVAL);  // overlong NUL
    CHECK_EQ_INT(net_url_decode("%D0", 3, out, sizeof out), CORE_EINVAL);     // truncated sequence
    CHECK_EQ_INT(net_url_decode("abcdef", 6, out, 4), NET_ETOOLONG);
    CHECK_EQ_INT(net_url_decode("abc", 3, out, 4), CORE_OK);
    CHECK_STR(out, "abc");
    CHECK_EQ_INT(net_url_decode("", 0, out, sizeof out), CORE_OK);
    CHECK_STR(out, "");
}

TEST(query_get) {
    const char *q = "path=%2FMusic%2F%D0%90&recursive=1&empty=&flag&path=second&x%79=z";
    char out[64];
    CHECK_EQ_INT(net_query_get(q, "path", out, sizeof out), CORE_OK);
    CHECK_STR(out, "/Music/А");
    CHECK_EQ_INT(net_query_get(q, "recursive", out, sizeof out), CORE_OK);
    CHECK_STR(out, "1");
    CHECK_EQ_INT(net_query_get(q, "empty", out, sizeof out), CORE_OK);
    CHECK_STR(out, "");
    CHECK_EQ_INT(net_query_get(q, "flag", out, sizeof out), CORE_OK);
    CHECK_STR(out, "");
    CHECK_EQ_INT(net_query_get(q, "xy", out, sizeof out), CORE_OK);
    CHECK_STR(out, "z");
    CHECK_EQ_INT(net_query_get(q, "missing", out, sizeof out), CORE_ENOTFOUND);
    CHECK_EQ_INT(net_query_get(q, "pat", out, sizeof out), CORE_ENOTFOUND);
    CHECK_EQ_INT(net_query_get(NULL, "path", out, sizeof out), CORE_ENOTFOUND);
    CHECK_EQ_INT(net_query_get("", "path", out, sizeof out), CORE_ENOTFOUND);
    CHECK_EQ_INT(net_query_get("path=%ZZ", "path", out, sizeof out), CORE_EINVAL);
    CHECK_EQ_INT(net_query_get("path=abcdefgh", "path", out, 4), NET_ETOOLONG);
    CHECK(net_query_flag(q, "recursive"));
    CHECK(!net_query_flag(q, "empty"));
    CHECK(!net_query_flag(q, "missing"));
    CHECK(net_query_flag("r=TRUE", "r"));
    CHECK(net_query_flag("r=on", "r"));
    CHECK(!net_query_flag("r=0", "r"));
}

// ================================================================== paths ====

TEST(path_resolve) {
    char abs[CORE_PATH_MAX], api[CORE_PATH_MAX];
    CHECK_EQ_INT(net_path_resolve("/sdcard", "/Music/a.flac", abs, sizeof abs, api, sizeof api), CORE_OK);
    CHECK_STR(abs, "/sdcard/Music/a.flac");
    CHECK_STR(api, "/Music/a.flac");
    CHECK_EQ_INT(net_path_resolve("/sdcard", "", abs, sizeof abs, api, sizeof api), CORE_OK);
    CHECK_STR(abs, "/sdcard");
    CHECK_STR(api, "/");
    CHECK_EQ_INT(net_path_resolve("/sdcard/", "/", abs, sizeof abs, api, sizeof api), CORE_OK);
    CHECK_STR(abs, "/sdcard");
    CHECK_EQ_INT(net_path_resolve("/sdcard", NULL, abs, sizeof abs, NULL, 0), CORE_OK);
    CHECK_STR(abs, "/sdcard");
    CHECK_EQ_INT(net_path_resolve("/sdcard", "//Music///Кино/./Альбом/", abs, sizeof abs, api, sizeof api), CORE_OK);
    CHECK_STR(abs, "/sdcard/Music/Кино/Альбом");
    CHECK_STR(api, "/Music/Кино/Альбом");
    CHECK_EQ_INT(net_path_resolve("/sdcard", "Music", abs, sizeof abs, api, sizeof api), CORE_OK);
    CHECK_STR(api, "/Music");
    CHECK_EQ_INT(net_path_resolve("/sdcard", "/.player/eq/x.txt", abs, sizeof abs, api, sizeof api), CORE_OK);
    CHECK_STR(abs, "/sdcard/.player/eq/x.txt");
    CHECK_EQ_INT(net_path_resolve("/sdcard", "/a..b/c...d", abs, sizeof abs, NULL, 0), CORE_OK);

    static const char *const bad[] = {"..", "/..", "/a/../b", "/a/..", "../etc", "/...", "/a./b", "/a /b", "/a.",
                                      "/a\\b", "/a\\..\\..", "/a\x01", "/a\x7f", "/bad\xff", "/ ", "/. /x"};
    for (size_t i = 0; i < CORE_ARRAY_SIZE(bad); i++) {
        const int r = net_path_resolve("/sdcard", bad[i], abs, sizeof abs, api, sizeof api);
        if (r != CORE_EINVAL) printf("  accepted path: %s\n", bad[i]);
        CHECK_EQ_INT(r, CORE_EINVAL);
        CHECK_STR(abs, "");
    }
    // Length: the file-system path must stay below CORE_PATH_MAX.
    char longp[CORE_PATH_MAX + 8];
    memset(longp, 'a', sizeof longp - 1);
    longp[0] = '/';
    longp[sizeof longp - 1] = 0;
    CHECK_EQ_INT(net_path_resolve("/sdcard", longp, abs, sizeof abs, api, sizeof api), NET_ETOOLONG);
    longp[CORE_PATH_MAX - 8 - 1] = 0;  // "/sdcard" + 247 bytes = 254 < 256
    CHECK_EQ_INT(net_path_resolve("/sdcard", longp, abs, sizeof abs, api, sizeof api), CORE_OK);
    char tiny[12];
    CHECK_EQ_INT(net_path_resolve("/sdcard", "/Music/a.flac", tiny, sizeof tiny, NULL, 0), NET_ETOOLONG);
    CHECK_EQ_INT(net_path_resolve("/sdcard", "/Music/a.flac", abs, sizeof abs, tiny, 6), NET_ETOOLONG);
}

TEST(path_helpers) {
    char out[64];
    CHECK_EQ_INT(net_path_to_api("/sdcard", "/sdcard/.player/eq/HD 600.txt", out, sizeof out), CORE_OK);
    CHECK_STR(out, "/.player/eq/HD 600.txt");
    CHECK_EQ_INT(net_path_to_api("/sdcard/", "/sdcard", out, sizeof out), CORE_OK);
    CHECK_STR(out, "/");
    CHECK_EQ_INT(net_path_to_api("/sdcard", "/sdcardx/a", out, sizeof out), CORE_EINVAL);
    CHECK_EQ_INT(net_path_to_api("/sdcard", "/other", out, sizeof out), CORE_EINVAL);

    CHECK(net_path_within("/sdcard/.player/db", "/sdcard/.player/db"));
    CHECK(net_path_within("/sdcard/.player/db/tracks.bin", "/sdcard/.player/db"));
    CHECK(net_path_within("/sdcard/.PLAYER/DB/x", "/sdcard/.player/db"));  // FAT is case-insensitive
    CHECK(net_path_within("/sdcard/.player/db", "/sdcard/.player/db/"));
    CHECK(!net_path_within("/sdcard/.player/dbx", "/sdcard/.player/db"));
    CHECK(!net_path_within("/sdcard/.player", "/sdcard/.player/db"));

    CHECK(net_name_valid("01 - Группа крови.flac"));
    CHECK(net_name_valid(".hidden"));
    CHECK(!net_name_valid(""));
    CHECK(!net_name_valid("."));
    CHECK(!net_name_valid(".."));
    CHECK(!net_name_valid("a/b"));
    CHECK(!net_name_valid("a\\b"));
    CHECK(!net_name_valid("a:b"));
    CHECK(!net_name_valid("what?"));
    CHECK(!net_name_valid("a*"));
    CHECK(!net_name_valid("x|y"));
    CHECK(!net_name_valid("q\"q"));
    CHECK(!net_name_valid("<>"));
    CHECK(!net_name_valid("trail."));
    CHECK(!net_name_valid("trail "));
    CHECK(!net_name_valid("tab\t"));
    CHECK(!net_name_valid("bad\xc3"));
    CHECK(net_api_path_creatable("/Music/New Album/01.flac"));
    CHECK(!net_api_path_creatable("/Music/Bad:Name/01.flac"));
    CHECK(!net_api_path_creatable("/"));
    CHECK(net_preset_name_valid("Sennheiser HD 600", 47));
    CHECK(!net_preset_name_valid(".hidden", 47));
    CHECK(!net_preset_name_valid("x/y", 47));
    CHECK(!net_preset_name_valid("123456789", 8));
}

// =================================================================== HTTP ====

TEST(content_disposition) {
    char out[256];
    CHECK_EQ_INT(net_content_disposition("01 track.flac", true, out, sizeof out), CORE_OK);
    CHECK_STR(out, "attachment; filename=\"01 track.flac\"; filename*=UTF-8''01%20track.flac");
    CHECK_EQ_INT(net_content_disposition("Кино \"1\".mp3", true, out, sizeof out), CORE_OK);
    CHECK_STR(out, "attachment; filename=\"_ _1_.mp3\"; "
                   "filename*=UTF-8''%D0%9A%D0%B8%D0%BD%D0%BE%20%221%22.mp3");
    CHECK_EQ_INT(net_content_disposition("a;b,c'd", false, out, sizeof out), CORE_OK);
    CHECK_STR(out, "inline; filename=\"a;b,c'd\"; filename*=UTF-8''a%3Bb%2Cc%27d");
    CHECK_EQ_INT(net_content_disposition("", true, out, sizeof out), CORE_OK);
    CHECK_STR(out, "attachment; filename=\"file\"; filename*=UTF-8''file");
    CHECK_EQ_INT(net_content_disposition("long name.flac", true, out, 30), NET_ETOOLONG);
    CHECK_STR(out, "");
}

TEST(mime_types) {
    CHECK_STR(net_mime_type("/Music/a.FLAC"), "audio/flac");
    CHECK_STR(net_mime_type("x.mp3"), "audio/mpeg");
    CHECK_STR(net_mime_type(".scrobbler.log"), "text/plain; charset=utf-8");
    CHECK_STR(net_mime_type("cover.jpg"), "image/jpeg");
    CHECK_STR(net_mime_type("noext"), "application/octet-stream");
    CHECK_STR(net_mime_type("dir.flac/file"), "application/octet-stream");
    CHECK_STR(net_mime_type("trailing."), "application/octet-stream");
    CHECK_STR(net_mime_type(NULL), "application/octet-stream");
}

TEST(origin_check) {
    CHECK(net_origin_allowed(NULL, "192.168.4.1"));
    CHECK(net_origin_allowed("", "192.168.4.1"));
    CHECK(net_origin_allowed("http://192.168.4.1", "192.168.4.1"));
    CHECK(net_origin_allowed("http://192.168.4.1:80", "192.168.4.1"));
    CHECK(net_origin_allowed("http://Player.local", "player.local"));
    CHECK(net_origin_allowed("http://player.local:8080", "player.local:8080"));
    CHECK(!net_origin_allowed("http://player.local:8080", "player.local"));
    CHECK(!net_origin_allowed("http://evil.example", "192.168.4.1"));
    CHECK(!net_origin_allowed("http://192.168.4.10", "192.168.4.1"));
    CHECK(!net_origin_allowed("null", "192.168.4.1"));
    CHECK(!net_origin_allowed("ftp://192.168.4.1", "192.168.4.1"));
    CHECK(!net_origin_allowed("http://192.168.4.1", NULL));
    CHECK(!net_origin_allowed("http://", "192.168.4.1"));
}

TEST(host_check) {
    CHECK(net_host_allowed(NULL));
    CHECK(net_host_allowed(""));
    CHECK(net_host_allowed("192.168.4.1"));
    CHECK(net_host_allowed("192.168.4.1:80"));
    CHECK(net_host_allowed(" 10.0.0.7 "));
    CHECK(net_host_allowed("[fe80::1]:80"));
    CHECK(net_host_allowed("player"));
    CHECK(net_host_allowed("player:8080"));
    CHECK(net_host_allowed("player.local"));
    CHECK(net_host_allowed("Player.LOCAL."));
    CHECK(net_host_allowed("player.lan"));
    CHECK(net_host_allowed("player.home.arpa"));
    CHECK(net_host_allowed("player.fritz.box"));
    CHECK(!net_host_allowed("player.example.com"));
    CHECK(!net_host_allowed("evil.com"));
    CHECK(!net_host_allowed("192.168.4.1.evil.com"));
    CHECK(net_host_allowed("local"));  // a single label resolves only locally
    CHECK(!net_host_allowed("x.notlocal"));
    CHECK(!net_host_allowed("player.local:abc"));
    CHECK(!net_host_allowed("1.2.3"));  // not an IPv4 literal and has dots
    CHECK(!net_host_allowed(".local"));
}

// ============================================================ Wi-Fi bits ====

static uint32_t script_rng(void *user) {
    // Values at or above 4294967290 must be skipped, the others give their last digit.
    static const uint32_t seq[] = {4294967295u, 7u, 4294967290u, 12u, 4294967289u, 100u, 3u, 5u, 6u, 18u, 29u};
    uint32_t *i = user;
    return seq[(*i)++ % CORE_ARRAY_SIZE(seq)];
}

TEST(wifi_helpers) {
    CHECK(net_wpa_pass_valid("12345678"));
    CHECK(net_wpa_pass_valid("pass word with spaces"));
    CHECK(!net_wpa_pass_valid("1234567"));
    CHECK(!net_wpa_pass_valid(""));
    CHECK(!net_wpa_pass_valid(NULL));
    CHECK(!net_wpa_pass_valid("пароль12"));  // non-ASCII
    char p63[64], p64[65];
    memset(p63, 'x', 63);
    p63[63] = 0;
    CHECK(net_wpa_pass_valid(p63));
    memset(p64, 'a', 64);
    p64[64] = 0;
    CHECK(net_wpa_pass_valid(p64));  // 64 hex digits = raw PSK
    p64[10] = 'g';
    CHECK(!net_wpa_pass_valid(p64));

    const uint8_t mac[6] = {0x24, 0x6f, 0x28, 0x01, 0x3f, 0x0a};
    char ssid[33];
    net_ap_ssid("player", mac, ssid, sizeof ssid);
    CHECK_STR(ssid, "player-3F0A");
    net_ap_ssid("", mac, ssid, sizeof ssid);
    CHECK_STR(ssid, "player-3F0A");
    net_ap_ssid("a-very-long-device-name-that-is-31", mac, ssid, sizeof ssid);
    CHECK_EQ_INT(strlen(ssid), 32);
    CHECK_STR(ssid, "a-very-long-device-name-tha-3F0A");

    char d[9];
    uint32_t idx = 0;
    net_random_digits(d, 8, script_rng, &idx);
    CHECK_STR(d, "72903568");
    CHECK_EQ_INT(strlen(d), 8);
}

static uint32_t lcg_rng(void *user) {
    uint64_t *s = user;
    *s = *s * 6364136223846793005ull + 1442695040888963407ull;
    return (uint32_t)(*s >> 32);
}

static uint32_t top_rng(void *user) {
    // 2^32 - 1 is above the acceptance limit for 33 symbols (2^32 % 33 = 4): skipped.
    uint32_t *i = user;
    return (*i)++ % 2 == 0 ? UINT32_MAX : 34u;
}

TEST(ap_passphrase) {
    const size_t k = strlen(NET_AP_PASS_ALPHABET);
    CHECK_EQ_INT(k, 33);
    // No look-alikes, no duplicates.
    CHECK(!strpbrk(NET_AP_PASS_ALPHABET, "ilo"));
    const char *alpha = NET_AP_PASS_ALPHABET;
    for (size_t i = 0; i < k; i++) CHECK(!strchr(&alpha[i + 1], alpha[i]));
    char pass[NET_AP_PASS_LEN + 1];
    uint64_t seed = 42;
    net_random_chars(pass, NET_AP_PASS_LEN, NET_AP_PASS_ALPHABET, lcg_rng, &seed);
    CHECK_EQ_INT(strlen(pass), NET_AP_PASS_LEN);
    CHECK(net_wpa_pass_valid(pass));
    for (size_t i = 0; i < NET_AP_PASS_LEN; i++) CHECK(strchr(NET_AP_PASS_ALPHABET, pass[i]) != NULL);
    // Rejection sampling: the value above the limit is skipped, 34 % 33 = 1 -> 'b'.
    uint32_t idx = 0;
    char two[3];
    net_random_chars(two, 2, NET_AP_PASS_ALPHABET, top_rng, &idx);
    CHECK_STR(two, "bb");
    CHECK_EQ_INT(idx, 4);
    // Every symbol shows up, roughly evenly.
    uint32_t count[64] = {0};
    char big[3301];
    net_random_chars(big, 3300, NET_AP_PASS_ALPHABET, lcg_rng, &seed);
    for (size_t i = 0; i < 3300; i++) count[strchr(alpha, big[i]) - alpha]++;
    for (size_t i = 0; i < k; i++) CHECK(count[i] > 50 && count[i] < 150);
    // Degenerate input.
    char e[4] = "xyz";
    net_random_chars(e, 3, "", lcg_rng, &seed);
    CHECK_STR(e, "");
    net_random_chars(NULL, 3, NET_AP_PASS_ALPHABET, lcg_rng, &seed);  // no crash
}

// ================================================================ file ops ====

static char g_root[CORE_PATH_MAX];

// Windows narrow file APIs use the ANSI code page, not UTF-8: keep file names ASCII there
// (on the device FATFS_API_ENCODING_UTF_8 makes UTF-8 names work).
#if defined(_WIN32)
#define NAME_CYR_DIR "Zebra"
#define NAME_CYR_FILE "zz.wav"
#else
#define NAME_CYR_DIR "Яблоко"
#define NAME_CYR_FILE "ёж.wav"
#endif

static void tpath(char *out, const char *rel) { snprintf(out, CORE_PATH_MAX, "%s/%s", g_root, rel); }

static void put_file(const char *rel, const char *content) {
    char p[CORE_PATH_MAX];
    tpath(p, rel);
    FILE *f = fopen(p, "wb");
    CHECK(f != NULL);
    if (!f) return;
    fwrite(content, 1, strlen(content), f);
    fclose(f);
}

static bool exists(const char *rel) {
    char p[CORE_PATH_MAX];
    tpath(p, rel);
    return net_fs_stat(p, NULL, NULL) == CORE_OK;
}

static void setup_root(void) {
    snprintf(g_root, sizeof g_root, "%s/net_fs_test", TEST_TMP_DIR);
    net_fs_rmtree(g_root, 16);
    CHECK_EQ_INT(net_fs_mkdirs(g_root, strlen(TEST_TMP_DIR)), CORE_OK);
}

TEST(fs_list_sort) {
    setup_root();
    char p[CORE_PATH_MAX];
    tpath(p, "Music/" NAME_CYR_DIR);
    CHECK_EQ_INT(net_fs_mkdirs(p, strlen(g_root)), CORE_OK);
    tpath(p, "Music/Abba");
    CHECK_EQ_INT(net_fs_mkdirs(p, strlen(g_root)), CORE_OK);
    put_file("Music/b.flac", "12345");
    put_file("Music/A.mp3", "1");
    put_file("Music/" NAME_CYR_FILE, "123");

    net_dirlist_t l;
    tpath(p, "Music");
    CHECK_EQ_INT(net_fs_list(p, 100, true, &l), CORE_OK);
    CHECK_EQ_INT(l.count, 5);
    net_dirlist_sort(&l);
    CHECK_STR(net_dirlist_name(&l, 0), "Abba");
    CHECK(l.items[0].is_dir);
    CHECK_STR(net_dirlist_name(&l, 1), NAME_CYR_DIR);
    CHECK(l.items[1].is_dir);
    CHECK_STR(net_dirlist_name(&l, 2), "A.mp3");
    CHECK_EQ_INT(l.items[2].size, 1);
    CHECK_STR(net_dirlist_name(&l, 3), "b.flac");
    CHECK_EQ_INT(l.items[3].size, 5);
    CHECK_STR(net_dirlist_name(&l, 4), NAME_CYR_FILE);
    CHECK_EQ_INT(l.items[4].size, 3);
    CHECK(!l.truncated);
    net_dirlist_free(&l);

    CHECK_EQ_INT(net_fs_list(p, 2, false, &l), CORE_OK);
    CHECK_EQ_INT(l.count, 2);
    CHECK(l.truncated);
    net_dirlist_free(&l);

    tpath(p, "missing");
    CHECK_EQ_INT(net_fs_list(p, 10, false, &l), CORE_ENOTFOUND);
    net_dirlist_free(&l);
    tpath(p, "Music/b.flac");
    CHECK_EQ_INT(net_fs_list(p, 10, false, &l), NET_ENOTDIR);
    net_dirlist_free(&l);
}

TEST(fs_mkdirs_rmtree) {
    setup_root();
    char p[CORE_PATH_MAX];
    tpath(p, "a/b/c/d");
    CHECK_EQ_INT(net_fs_mkdirs(p, strlen(g_root)), CORE_OK);
    CHECK_EQ_INT(net_fs_mkdirs(p, strlen(g_root)), CORE_OK);  // idempotent
    put_file("a/file", "x");
    tpath(p, "a/file/sub");
    CHECK_EQ_INT(net_fs_mkdirs(p, strlen(g_root)), NET_ENOTDIR);

    // More entries than one delete batch, and nested folders.
    for (int i = 0; i < 300; i++) {
        char rel[64];
        snprintf(rel, sizeof rel, "a/b/f%03d.txt", i);
        put_file(rel, "data");
    }
    put_file("a/b/c/d/deep.txt", "deep");
    put_file("a/b/c/x.txt", "x");

    tpath(p, "a/b");
    CHECK_EQ_INT(net_fs_rmdir(p) != CORE_OK, 1);  // not empty
    tpath(p, "a");
    CHECK_EQ_INT(net_fs_rmtree(p, 2), NET_ETOODEEP);  // four levels do not fit into two
    CHECK(exists("a/b/c/d/deep.txt"));
    CHECK_EQ_INT(net_fs_rmtree(p, 16), CORE_OK);
    CHECK(!exists("a"));
    CHECK_EQ_INT(net_fs_rmtree(p, 16), CORE_ENOTFOUND);

    put_file("single.txt", "1");
    tpath(p, "single.txt");
    CHECK_EQ_INT(net_fs_rmtree(p, 16), CORE_OK);
    CHECK(!exists("single.txt"));
    CHECK_EQ_INT(net_fs_remove_file(p), CORE_ENOTFOUND);
}

TEST(fs_rename_replace_atomic) {
    setup_root();
    char a[CORE_PATH_MAX], b[CORE_PATH_MAX];
    put_file("one.txt", "one");
    put_file("two.txt", "two");
    tpath(a, "one.txt");
    tpath(b, "two.txt");
    CHECK(net_fs_rename(a, b) != CORE_OK);  // target exists
    CHECK_EQ_INT(net_fs_replace(a, b), CORE_OK);
    CHECK(!exists("one.txt"));
    size_t len = 0;
    int err = 0;
    char *t = net_fs_read_all(b, 100, &len, &err);
    CHECK(t != NULL);
    CHECK_STR(t, "one");
    CHECK_EQ_INT(len, 3);
    core_free(t);
    CHECK(net_fs_read_all(b, 2, &len, &err) == NULL);
    CHECK_EQ_INT(err, NET_ETOOLONG);
    tpath(a, "nothing.txt");
    CHECK(net_fs_read_all(a, 100, &len, &err) == NULL);
    CHECK_EQ_INT(err, CORE_ENOTFOUND);

    tpath(a, "atomic.txt");
    CHECK_EQ_INT(net_fs_write_atomic(a, "first", 5), CORE_OK);
    CHECK_EQ_INT(net_fs_write_atomic(a, "second", 6), CORE_OK);
    t = net_fs_read_all(a, 100, &len, &err);
    CHECK_STR(t, "second");
    core_free(t);
    CHECK(!exists("atomic.txt.tmp"));

    tpath(a, "dir");
    CHECK_EQ_INT(net_fs_mkdirs(a, strlen(g_root)), CORE_OK);
    tpath(b, "two.txt");
    CHECK_EQ_INT(net_fs_replace(b, a), NET_EISDIR);
    CHECK(net_fs_read_all(a, 100, &len, &err) == NULL);
}

typedef struct {
    const char *data;
    size_t len;
    size_t pos;
    size_t max_chunk;
    size_t fail_at;  // stop delivering at this offset (0 = never)
    bool overflow;   // return more than asked
} src_t;

static int src_read(void *user, char *buf, size_t len) {
    src_t *s = user;
    if (s->overflow) return (int)len + 1;
    if (s->fail_at && s->pos >= s->fail_at) return -1;
    size_t n = s->len - s->pos;
    if (n > len) n = len;
    if (n > s->max_chunk) n = s->max_chunk;
    if (s->fail_at && s->pos + n > s->fail_at) n = s->fail_at - s->pos;
    if (n == 0) return 0;
    memcpy(buf, s->data + s->pos, n);
    s->pos += n;
    return (int)n;
}

TEST(fs_receive) {
    setup_root();
    static char body[5000];
    for (size_t i = 0; i < sizeof body; i++) body[i] = (char)('a' + i % 26);
    char dest[CORE_PATH_MAX];
    tpath(dest, "up.bin");
    char staging[1024];
    uint64_t written = 0;

    src_t s = {body, sizeof body, 0, 700, 0, false};
    CHECK_EQ_INT(net_fs_receive(dest, sizeof body, src_read, &s, staging, sizeof staging, &written), CORE_OK);
    CHECK_EQ_INT(written, sizeof body);
    CHECK(!exists("up.bin.part"));
    size_t len = 0;
    int err = 0;
    char *t = net_fs_read_all(dest, 10000, &len, &err);
    CHECK_EQ_INT(len, sizeof body);
    CHECK(t && memcmp(t, body, sizeof body) == 0);
    core_free(t);

    // Replacing an existing file works; a broken upload keeps the old one intact.
    src_t s2 = {"new content", 11, 0, 3, 0, false};
    CHECK_EQ_INT(net_fs_receive(dest, 11, src_read, &s2, staging, sizeof staging, &written), CORE_OK);
    src_t s3 = {body, sizeof body, 0, 512, 2000, false};
    CHECK_EQ_INT(net_fs_receive(dest, sizeof body, src_read, &s3, staging, sizeof staging, &written), NET_ECLIENT);
    CHECK_EQ_INT(written, 0);
    CHECK(!exists("up.bin.part"));
    t = net_fs_read_all(dest, 10000, &len, &err);
    CHECK_STR(t, "new content");
    core_free(t);

    // Body shorter than announced.
    src_t s4 = {"short", 5, 0, 5, 0, false};
    CHECK_EQ_INT(net_fs_receive(dest, 100, src_read, &s4, staging, sizeof staging, &written), NET_ECLIENT);
    CHECK(!exists("up.bin.part"));
    // A misbehaving source that returns more than asked is refused.
    src_t s5 = {body, sizeof body, 0, 512, 0, true};
    CHECK_EQ_INT(net_fs_receive(dest, 100, src_read, &s5, staging, sizeof staging, &written), NET_ECLIENT);

    // Empty upload creates an empty file.
    char empty[CORE_PATH_MAX];
    tpath(empty, "empty.bin");
    src_t s6 = {"", 0, 0, 1, 0, false};
    CHECK_EQ_INT(net_fs_receive(empty, 0, src_read, &s6, staging, sizeof staging, &written), CORE_OK);
    uint64_t size = 99;
    bool is_dir = true;
    CHECK_EQ_INT(net_fs_stat(empty, &is_dir, &size), CORE_OK);
    CHECK_EQ_INT(size, 0);
    CHECK(!is_dir);

    // Missing parent folder.
    char orphan[CORE_PATH_MAX];
    tpath(orphan, "no/such/dir/file.bin");
    src_t s7 = {"x", 1, 0, 1, 0, false};
    CHECK_EQ_INT(net_fs_receive(orphan, 1, src_read, &s7, staging, sizeof staging, &written), CORE_ENOTFOUND);

    net_fs_rmtree(g_root, 16);
}

// ============================================================ settings ====

static const char *k_autoeq =
    "Preamp: -6.3 dB\r\n"
    "Filter 1: ON PK Fc 105 Hz Gain -2.9 dB Q 0.70\r\n"
    "Filter 2: ON LSC Fc 105 Hz Gain 5.5 dB Q 0.70\r\n"
    "Filter 3: ON HSC Fc 10000 Hz Gain -1.3 dB Q 0.70\r\n";

// Music root with /.player/eq/HD 600.txt (valid) and /.player/eq/bad.txt (no filters).
static void setup_eq_root(char *root, size_t size) {
    snprintf(root, size, "%s/net_settings", TEST_TMP_DIR);
    net_fs_rmtree(root, 16);
    char p[CORE_PATH_MAX];
    snprintf(p, sizeof p, "%s/.player/eq", root);
    CHECK_EQ_INT(net_fs_mkdirs(p, strlen(TEST_TMP_DIR)), CORE_OK);
    snprintf(p, sizeof p, "%s/.player/eq/HD 600.txt", root);
    CHECK_EQ_INT(net_fs_write_atomic(p, k_autoeq, strlen(k_autoeq)), CORE_OK);
    snprintf(p, sizeof p, "%s/.player/eq/bad.txt", root);
    CHECK_EQ_INT(net_fs_write_atomic(p, "hello\n", 6), CORE_OK);
}

static int apply(settings_t *s, const char *json, const char *root, net_settings_result_t *res) {
    static char buf[4096];
    const size_t n = strlen(json);
    memcpy(buf, json, n + 1);
    return net_settings_apply_json(s, buf, n, root, res);
}

static bool rejected_has(const net_settings_result_t *r, const char *key) {
    for (size_t off = 0; off < r->rejected_len; off += strlen(r->rejected + off) + 1) {
        if (strcmp(r->rejected + off, key) == 0) return true;
    }
    return false;
}

TEST(settings_apply) {
    settings_t s;
    settings_defaults(&s);
    net_settings_result_t *res = malloc(sizeof *res);
    CHECK_EQ_INT(apply(&s,
                       "{\"brightness\": \"80\", \"theme\": \"light\", \"gapless\": false, \"volume_max_db\": -10,"
                       " \"unknown.key\": \"x\", \"version\": \"5\", \"wifi_pass\": \"\", \"wifi_ssid\": \"Home\","
                       " \"dsp.eq_enabled\": \"on\", \"screen_timeout_s\": null, \"device_name\": \"bad name!\","
                       " \"lang\": [1]}",
                       "/sdcard", res),
                 CORE_OK);
    CHECK_EQ_INT(res->applied, 6);
    CHECK_EQ_INT(res->rejected_count, 5);
    CHECK(rejected_has(res, "unknown.key"));
    CHECK(rejected_has(res, "version"));
    CHECK(rejected_has(res, "screen_timeout_s"));
    CHECK(rejected_has(res, "device_name"));
    CHECK(rejected_has(res, "lang"));
    CHECK(!rejected_has(res, "wifi_pass"));  // empty = unchanged, not an error
    CHECK_EQ_INT(s.brightness, 80);
    CHECK_EQ_INT(s.theme, THEME_LIGHT);
    CHECK(!s.gapless);
    CHECK_NEAR(s.volume_max_db, -10.0, 1e-6);
    CHECK_STR(s.wifi_ssid, "Home");
    CHECK(s.dsp.eq_enabled);
    CHECK_STR(s.device_name, "player");
    CHECK_EQ_INT(s.lang, LANG_RU);

    // Wi-Fi password: write-only, WPA2 rules.
    settings_t before = s;
    CHECK_EQ_INT(apply(&s, "{\"wifi_pass\": \"short\"}", "/sdcard", res), CORE_OK);
    CHECK_EQ_INT(res->applied, 0);
    CHECK(rejected_has(res, "wifi_pass"));
    CHECK(!net_settings_wifi_changed(&before, &s));
    CHECK_EQ_INT(apply(&s, "{\"wifi_pass\": \"long enough pass\"}", "/sdcard", res), CORE_OK);
    CHECK_EQ_INT(res->applied, 1);
    CHECK_STR(s.wifi_pass, "long enough pass");
    CHECK(net_settings_wifi_changed(&before, &s));
    char v[400];
    CHECK_EQ_INT(net_settings_get_value(&s, "wifi_pass", "/sdcard", v, sizeof v), CORE_OK);
    CHECK_STR(v, "");
    CHECK_EQ_INT(net_settings_get_value(&s, "brightness", "/sdcard", v, sizeof v), CORE_OK);
    CHECK_STR(v, "80");
    CHECK_EQ_INT(net_settings_get_value(&s, "no.such.key", "/sdcard", v, sizeof v), CORE_ENOTFOUND);
    CHECK_EQ_INT(apply(&s, "{\"wifi_ssid\": \"123456789012345678901234567890123\"}", "/sdcard", res), CORE_OK);
    CHECK(rejected_has(res, "wifi_ssid"));  // 33 bytes
    before = s;
    CHECK_EQ_INT(apply(&s, "{\"wifi_ap_mode\": false}", "/sdcard", res), CORE_OK);
    CHECK(net_settings_wifi_changed(&before, &s));

    // Syntax errors are reported (the caller then drops its copy).
    CHECK_EQ_INT(apply(&s, "{\"brightness\": 5", "/sdcard", res), CORE_ECORRUPT);
    CHECK_EQ_INT(apply(&s, "[]", "/sdcard", res), CORE_ECORRUPT);
    CHECK_EQ_INT(apply(&s, "", "/sdcard", res), CORE_OK);
    CHECK_EQ_INT(res->applied, 0);

    // Too many rejected keys: the list is cut, the flag says so.
    static char big[4096];
    size_t o = (size_t)snprintf(big, sizeof big, "{");
    for (int i = 0; i < 150; i++) o += (size_t)snprintf(big + o, sizeof big - o, "%s\"unknown_%03d\":1", i ? "," : "", i);
    snprintf(big + o, sizeof big - o, "}");
    CHECK_EQ_INT(apply(&s, big, "/sdcard", res), CORE_OK);
    CHECK(res->rejected_overflow);
    CHECK(res->rejected_count > 50);
    CHECK(res->rejected_len <= sizeof res->rejected);
    free(res);
}

TEST(settings_eq_file) {
    char root[CORE_PATH_MAX];
    setup_eq_root(root, sizeof root);
    settings_t s;
    settings_defaults(&s);
    net_settings_result_t *res = malloc(sizeof *res);

    CHECK_EQ_INT(apply(&s, "{\"eq_preset_file\": \"/.player/eq/HD 600.txt\", \"dsp.eq_enabled\": true}", root, res),
                 CORE_OK);
    CHECK_EQ_INT(res->applied, 2);
    char expect[CORE_PATH_MAX];
    snprintf(expect, sizeof expect, "%s/.player/eq/HD 600.txt", root);
    CHECK_STR(s.eq_preset_file, expect);
    CHECK_EQ_INT(s.dsp.eq.band_count, 3);
    CHECK_NEAR(s.dsp.eq.preamp_db, -6.3, 1e-4);
    CHECK_STR(s.dsp.eq.name, "HD 600");
    char v[400];
    CHECK_EQ_INT(net_settings_get_value(&s, "eq_preset_file", root, v, sizeof v), CORE_OK);
    CHECK_STR(v, "/.player/eq/HD 600.txt");
    char act[64];
    net_eq_active_name(&s, act, sizeof act);
    CHECK_STR(act, "HD 600");

    // The file-system form (as the player's EQ screen stores it) is accepted too.
    char json[600];
    snprintf(json, sizeof json, "{\"eq_preset_file\": \"%s\"}", expect);
    CHECK_EQ_INT(apply(&s, json, root, res), CORE_OK);
    CHECK_EQ_INT(res->applied, 1);
    CHECK_STR(s.eq_preset_file, expect);

    // Missing, not AutoEQ, outside the root: rejected and the old link stays.
    CHECK_EQ_INT(apply(&s, "{\"eq_preset_file\": \"/.player/eq/missing.txt\"}", root, res), CORE_OK);
    CHECK(rejected_has(res, "eq_preset_file"));
    CHECK_EQ_INT(apply(&s, "{\"eq_preset_file\": \"/.player/eq/bad.txt\"}", root, res), CORE_OK);
    CHECK(rejected_has(res, "eq_preset_file"));
    CHECK_EQ_INT(apply(&s, "{\"eq_preset_file\": \"/../net_settings/.player/eq/HD 600.txt\"}", root, res), CORE_OK);
    CHECK(rejected_has(res, "eq_preset_file"));
    CHECK_STR(s.eq_preset_file, expect);

    // "" unlinks the file, the bands stay; the active name falls back to the preset name.
    CHECK_EQ_INT(apply(&s, "{\"eq_preset_file\": \"\"}", root, res), CORE_OK);
    CHECK_EQ_INT(res->applied, 1);
    CHECK_STR(s.eq_preset_file, "");
    CHECK_EQ_INT(s.dsp.eq.band_count, 3);
    net_eq_active_name(&s, act, sizeof act);
    CHECK_STR(act, "HD 600");
    settings_defaults(&s);
    net_eq_active_name(&s, act, sizeof act);
    CHECK_STR(act, s.dsp.eq.name);

    eq_preset_t p;
    snprintf(expect, sizeof expect, "%s/.player/eq/bad.txt", root);
    CHECK_EQ_INT(net_eq_load_file(expect, &p), CORE_ECORRUPT);
    snprintf(expect, sizeof expect, "%s/.player/eq/none.txt", root);
    CHECK_EQ_INT(net_eq_load_file(expect, &p), CORE_ENOTFOUND);
    free(res);
    net_fs_rmtree(root, 16);
}

// PUT /api/eq: select a preset file or a built-in preset.
TEST(eq_select) {
    char root[CORE_PATH_MAX], dir[CORE_PATH_MAX], expect[CORE_PATH_MAX];
    setup_eq_root(root, sizeof root);
    snprintf(dir, sizeof dir, "%s/.player/eq", root);
    snprintf(expect, sizeof expect, "%s/HD 600.txt", dir);
    settings_t s;
    settings_defaults(&s);
    CHECK_STR(net_eq_source(&s), "builtin");  // Flat
    CHECK_STR(net_eq_source(NULL), "custom");

    // A file preset: bands loaded, file linked, the enable flag untouched.
    CHECK_EQ_INT(net_eq_select(&s, dir, "HD 600", NET_EQ_FROM_ANY), CORE_OK);
    CHECK_STR(s.eq_preset_file, expect);
    CHECK_EQ_INT(s.dsp.eq.band_count, 3);
    CHECK(!s.dsp.eq_enabled);
    CHECK_STR(net_eq_source(&s), "file");
    char act[64];
    net_eq_active_name(&s, act, sizeof act);
    CHECK_STR(act, "HD 600");

    // A built-in preset clears the file link.
    CHECK_EQ_INT(net_eq_select(&s, dir, "Bass", NET_EQ_FROM_ANY), CORE_OK);
    CHECK_STR(s.eq_preset_file, "");
    CHECK_STR(s.dsp.eq.name, "Bass");
    CHECK_EQ_INT(s.dsp.eq.band_count, 1);
    CHECK_STR(net_eq_source(&s), "builtin");
    net_eq_active_name(&s, act, sizeof act);
    CHECK_STR(act, "Bass");

    // Failures leave the settings as they are.
    settings_t before = s;
    CHECK_EQ_INT(net_eq_select(&s, dir, "Bass", NET_EQ_FROM_FILE), CORE_ENOTFOUND);
    CHECK_EQ_INT(net_eq_select(&s, dir, "HD 600", NET_EQ_FROM_BUILTIN), CORE_ENOTFOUND);
    CHECK_EQ_INT(net_eq_select(&s, dir, "missing", NET_EQ_FROM_ANY), CORE_ENOTFOUND);
    CHECK_EQ_INT(net_eq_select(&s, dir, "bad", NET_EQ_FROM_ANY), CORE_ECORRUPT);  // no filters
    CHECK_EQ_INT(net_eq_select(&s, dir, "../eq/HD 600", NET_EQ_FROM_ANY), CORE_EINVAL);
    CHECK_EQ_INT(net_eq_select(&s, dir, "", NET_EQ_FROM_ANY), CORE_EINVAL);
    CHECK_EQ_INT(net_eq_select(&s, dir, ".hidden", NET_EQ_FROM_ANY), CORE_EINVAL);
    char longname[80];
    memset(longname, 'a', 60);
    longname[60] = 0;
    CHECK_EQ_INT(net_eq_select(&s, dir, longname, NET_EQ_FROM_ANY), CORE_EINVAL);
    CHECK(memcmp(&before, &s, sizeof s) == 0);

    // A folder path so long that the file path cannot be stored.
    static char deep[CORE_PATH_MAX];
    memset(deep, 'd', sizeof deep - 4);
    deep[0] = '/';
    deep[sizeof deep - 4] = 0;
    CHECK_EQ_INT(net_eq_select(&s, deep, "HD 600", NET_EQ_FROM_FILE), NET_ETOOLONG);

    // The linked file deleted (bands stay): reported as custom under the old name.
    CHECK_EQ_INT(net_eq_select(&s, dir, "HD 600", NET_EQ_FROM_FILE), CORE_OK);
    s.eq_preset_file[0] = 0;
    CHECK_STR(net_eq_source(&s), "custom");
    net_eq_active_name(&s, act, sizeof act);
    CHECK_STR(act, "HD 600");
    net_fs_rmtree(root, 16);
}

TEST(clock_helpers) {
    int64_t sec = 0;
    int32_t us = -1;
    CHECK_EQ_INT(net_parse_unix_time("1727712000", &sec, &us), CORE_OK);
    CHECK_EQ_INT(sec, 1727712000);
    CHECK_EQ_INT(us, 0);
    CHECK_EQ_INT(net_parse_unix_time(" 1727712000.25 ", &sec, &us), CORE_OK);
    CHECK_EQ_INT(sec, 1727712000);
    CHECK_EQ_INT(us, 250000);
    CHECK_EQ_INT(net_parse_unix_time("1727712000.1234567", &sec, &us), CORE_OK);
    CHECK_EQ_INT(us, 123456);
    CHECK_EQ_INT(net_parse_unix_time("1727712000", &sec, NULL), CORE_OK);
    CHECK_EQ_INT(net_parse_unix_time("1704067200", &sec, NULL), CORE_OK);  // the lower limit itself
    const char *bad[] = {"", " ", "-1727712000", "+1727712000", "1.7e9", "1727712000.", ".5", "1727712000x",
                         "1727712000 s", "0", "1703999999", "4102444800", "99999999999999999999999", "abc"};
    for (size_t i = 0; i < CORE_ARRAY_SIZE(bad); i++) {
        sec = 42;
        CHECK_EQ_INT(net_parse_unix_time(bad[i], &sec, &us), CORE_EINVAL);
        CHECK_EQ_INT(sec, 42);
    }
    CHECK_EQ_INT(net_parse_unix_time(NULL, &sec, &us), CORE_EINVAL);

    const int64_t t = 1727712000;
    CHECK(net_time_should_set(0, t));         // never set since boot (1970)
    CHECK(net_time_should_set(86400 * 3, t));
    CHECK(net_time_should_set(NET_TIME_VALID_MIN - 1, t));
    CHECK(!net_time_should_set(t, t));
    CHECK(!net_time_should_set(t + 5, t));
    CHECK(!net_time_should_set(t - 5, t));
    CHECK(net_time_should_set(t + 6, t));
    CHECK(net_time_should_set(t - 6, t));
    CHECK(net_time_should_set(t + 86400, t));

    char out[8];
    net_lower_ascii("FLAC", out, sizeof out);
    CHECK_STR(out, "flac");
    net_lower_ascii("WavPack-Extra", out, sizeof out);
    CHECK_STR(out, "wavpack");
    net_lower_ascii(NULL, out, sizeof out);
    CHECK_STR(out, "");
    net_lower_ascii("\xD0\x90Z", out, sizeof out);  // non-ASCII bytes stay
    CHECK_STR(out, "\xD0\x90z");
}

TEST_MAIN(RUN(json_writer_buffer) RUN(json_writer_streaming) RUN(json_writer_errors) RUN(json_parse_types)
              RUN(json_parse_escapes) RUN(json_parse_rejects) RUN(json_value_helpers) RUN(url_decode) RUN(query_get)
                  RUN(path_resolve) RUN(path_helpers) RUN(content_disposition) RUN(mime_types) RUN(origin_check) RUN(host_check)
                      RUN(wifi_helpers) RUN(ap_passphrase) RUN(fs_list_sort) RUN(fs_mkdirs_rmtree) RUN(fs_rename_replace_atomic)
                          RUN(fs_receive) RUN(settings_apply) RUN(settings_eq_file) RUN(eq_select)
                              RUN(clock_helpers))
