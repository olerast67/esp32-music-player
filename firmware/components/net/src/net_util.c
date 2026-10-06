// SPDX-License-Identifier: Apache-2.0
// Portable helpers of the web API (see net_util.h).
#include "net_util.h"

#include <stdio.h>
#include <string.h>

static char lower_ascii(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c; }

static bool eq_ci(const char *a, const char *b) {
    for (; *a && *b; a++, b++) {
        if (lower_ascii(*a) != lower_ascii(*b)) return false;
    }
    return *a == *b;
}

static bool eq_ci_n(const char *a, const char *b, size_t n) {
    for (size_t i = 0; i < n; i++) {
        if (lower_ascii(a[i]) != lower_ascii(b[i])) return false;
        if (!a[i]) return true;
    }
    return true;
}

static int hexval(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

// ============================================================ text / UTF-8 ====

bool net_utf8_valid(const char *str, size_t n) {
    const unsigned char *s = (const unsigned char *)str;
    size_t i = 0;
    while (i < n) {
        const unsigned char c = s[i];
        if (c < 0x80) {
            i++;
            continue;
        }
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
            return false;
        }
        if (n - i < len) return false;
        for (size_t k = 1; k < len; k++) {
            if ((s[i + k] & 0xC0) != 0x80) return false;
            cp = (cp << 6) | (s[i + k] & 0x3F);
        }
        if ((len == 3 && cp < 0x800) || (len == 4 && (cp < 0x10000 || cp > 0x10FFFF))) return false;
        if (cp >= 0xD800 && cp <= 0xDFFF) return false;
        i += len;
    }
    return true;
}

int net_url_decode(const char *src, size_t n, char *out, size_t out_size) {
    if (!out || out_size == 0) return CORE_EINVAL;
    out[0] = 0;
    if (!src) return n ? CORE_EINVAL : CORE_OK;
    size_t o = 0;
    for (size_t i = 0; i < n; i++) {
        char c = src[i];
        if (c == '%') {
            if (i + 2 >= n) return CORE_EINVAL;  // needs two hex digits
            const int hi = hexval(src[i + 1]);
            const int lo = hexval(src[i + 2]);
            if (hi < 0 || lo < 0) return CORE_EINVAL;
            c = (char)((hi << 4) | lo);
            if (c == 0) return CORE_EINVAL;
            i += 2;
        } else if (c == '+') {
            c = ' ';
        } else if (c == 0) {
            return CORE_EINVAL;
        }
        if (o + 1 >= out_size) {
            out[0] = 0;
            return NET_ETOOLONG;
        }
        out[o++] = c;
    }
    out[o] = 0;
    if (!net_utf8_valid(out, o)) {
        out[0] = 0;
        return CORE_EINVAL;
    }
    return CORE_OK;
}

int net_query_get(const char *query, const char *key, char *out, size_t out_size) {
    if (!key || !out || out_size == 0) return CORE_EINVAL;
    out[0] = 0;
    if (!query) return CORE_ENOTFOUND;
    const char *p = query;
    while (*p) {
        const char *end = strchr(p, '&');
        if (!end) end = p + strlen(p);
        const char *eq = memchr(p, '=', (size_t)(end - p));
        const char *kend = eq ? eq : end;
        char kbuf[64];
        if (net_url_decode(p, (size_t)(kend - p), kbuf, sizeof kbuf) == CORE_OK && strcmp(kbuf, key) == 0) {
            if (!eq) return CORE_OK;  // "flag" without a value
            return net_url_decode(eq + 1, (size_t)(end - eq - 1), out, out_size);
        }
        p = *end ? end + 1 : end;
    }
    return CORE_ENOTFOUND;
}

bool net_query_flag(const char *query, const char *key) {
    char v[8];
    if (net_query_get(query, key, v, sizeof v) != CORE_OK) return false;
    return eq_ci(v, "1") || eq_ci(v, "true") || eq_ci(v, "yes") || eq_ci(v, "on");
}

// ================================================================== paths ====

// One path segment: rejected when it could escape the root or means something other
// than it says on FAT (trailing dots and spaces are silently dropped by FatFs, so
// "db." would reach "db"; ".." is the parent).
static bool segment_ok(const char *s, size_t n) {
    if (n == 0) return false;
    for (size_t i = 0; i < n; i++) {
        const unsigned char c = (unsigned char)s[i];
        if (c < 0x20 || c == 0x7F || c == '\\') return false;
    }
    return s[n - 1] != '.' && s[n - 1] != ' ';
}

int net_path_resolve(const char *root, const char *api_path, char *abs_out, size_t abs_size, char *api_out,
                     size_t api_size) {
    if (!root || !abs_out || abs_size == 0) return CORE_EINVAL;
    abs_out[0] = 0;
    if (api_out && api_size) api_out[0] = 0;
    if (!api_path) api_path = "";
    const size_t in_len = strlen(api_path);
    if (!net_utf8_valid(api_path, in_len)) return CORE_EINVAL;

    size_t root_len = strlen(root);
    while (root_len > 1 && root[root_len - 1] == '/') root_len--;
    const size_t limit = abs_size < CORE_PATH_MAX ? abs_size : CORE_PATH_MAX;
    if (root_len + 1 > limit) return NET_ETOOLONG;
    memcpy(abs_out, root, root_len);
    size_t a = root_len;
    size_t o = 0;

    const char *p = api_path;
    while (*p) {
        while (*p == '/') p++;
        if (!*p) break;
        const char *seg = p;
        while (*p && *p != '/') p++;
        const size_t n = (size_t)(p - seg);
        if (n == 1 && seg[0] == '.') continue;
        if (!segment_ok(seg, n)) {
            abs_out[0] = 0;
            if (api_out && api_size) api_out[0] = 0;
            return CORE_EINVAL;
        }
        if (a + 1 + n + 1 > limit) {
            abs_out[0] = 0;
            if (api_out && api_size) api_out[0] = 0;
            return NET_ETOOLONG;
        }
        abs_out[a++] = '/';
        memcpy(abs_out + a, seg, n);
        a += n;
        if (api_out) {
            if (o + 1 + n + 1 > api_size) {
                abs_out[0] = 0;
                api_out[0] = 0;
                return NET_ETOOLONG;
            }
            api_out[o++] = '/';
            memcpy(api_out + o, seg, n);
            o += n;
        }
    }
    abs_out[a] = 0;
    if (api_out) {
        if (o == 0) {
            if (api_size < 2) return NET_ETOOLONG;
            api_out[o++] = '/';
        }
        api_out[o] = 0;
    }
    return CORE_OK;
}

int net_path_to_api(const char *root, const char *abs, char *out, size_t out_size) {
    if (!root || !abs || !out || out_size < 2) return CORE_EINVAL;
    size_t r = strlen(root);
    while (r > 1 && root[r - 1] == '/') r--;
    if (!eq_ci_n(abs, root, r) || (abs[r] != 0 && abs[r] != '/')) {
        out[0] = 0;
        return CORE_EINVAL;
    }
    const char *rest = abs + r;
    if (!*rest) rest = "/";
    if (strlen(rest) + 1 > out_size) {
        out[0] = 0;
        return NET_ETOOLONG;
    }
    strcpy(out, rest);
    return CORE_OK;
}

bool net_path_within(const char *path, const char *dir) {
    if (!path || !dir) return false;
    size_t n = strlen(dir);
    while (n > 1 && dir[n - 1] == '/') n--;
    if (!eq_ci_n(path, dir, n)) return false;  // FAT names are case-insensitive
    return path[n] == 0 || path[n] == '/';
}

bool net_name_valid(const char *name) {
    if (!name) return false;
    const size_t n = strlen(name);
    if (n == 0 || n > 255 || !net_utf8_valid(name, n)) return false;
    if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0) return false;
    for (size_t i = 0; i < n; i++) {
        const unsigned char c = (unsigned char)name[i];
        if (c < 0x20 || c == 0x7F || strchr("/\\\"*:<>?|", c)) return false;
    }
    return name[n - 1] != '.' && name[n - 1] != ' ';
}

bool net_api_path_creatable(const char *api_path) {
    if (!api_path) return false;
    char seg[256];
    bool any = false;
    const char *p = api_path;
    while (*p) {
        while (*p == '/') p++;
        if (!*p) break;
        const char *s = p;
        while (*p && *p != '/') p++;
        const size_t n = (size_t)(p - s);
        if (n >= sizeof seg) return false;
        memcpy(seg, s, n);
        seg[n] = 0;
        if (!net_name_valid(seg)) return false;
        any = true;
    }
    return any;
}

bool net_preset_name_valid(const char *name, size_t max_len) {
    return net_name_valid(name) && strlen(name) <= max_len && name[0] != '.';
}

// ============================================================ HTTP headers ====

int net_content_disposition(const char *filename, bool attachment, char *out, size_t out_size) {
    if (!out || out_size == 0) return CORE_EINVAL;
    out[0] = 0;
    if (!filename || !*filename) filename = "file";
    static const char hex[] = "0123456789ABCDEF";
    size_t o = 0;
#define PUT(ch)                                                                                                      \
    do {                                                                                                             \
        if (o + 1 >= out_size) {                                                                                     \
            out[0] = 0;                                                                                              \
            return NET_ETOOLONG;                                                                                     \
        }                                                                                                            \
        out[o++] = (ch);                                                                                             \
    } while (0)
    const char *head = attachment ? "attachment; filename=\"" : "inline; filename=\"";
    for (const char *h = head; *h; h++) PUT(*h);
    // ASCII fallback for old clients: every non-ASCII sequence, quote or backslash -> '_'.
    bool in_seq = false;
    for (const unsigned char *s = (const unsigned char *)filename; *s; s++) {
        const unsigned char c = *s;
        if (c >= 0x80) {
            if (!in_seq) PUT('_');
            in_seq = (c & 0xC0) == 0xC0 || (in_seq && (c & 0xC0) == 0x80);
            continue;
        }
        in_seq = false;
        PUT((c < 0x20 || c == 0x7F || c == '"' || c == '\\') ? '_' : (char)c);
    }
    const char *mid = "\"; filename*=UTF-8''";
    for (const char *h = mid; *h; h++) PUT(*h);
    for (const unsigned char *s = (const unsigned char *)filename; *s; s++) {
        const unsigned char c = *s;
        const bool attr = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                          (c && strchr("!#$&+-.^_`|~", c));
        if (attr) {
            PUT((char)c);
        } else {
            PUT('%');
            PUT(hex[c >> 4]);
            PUT(hex[c & 15]);
        }
    }
#undef PUT
    out[o] = 0;
    return CORE_OK;
}

const char *net_mime_type(const char *path) {
    static const struct {
        const char *ext;
        const char *type;
    } k_types[] = {
        {"flac", "audio/flac"},
        {"mp3", "audio/mpeg"},
        {"wav", "audio/wav"},
        {"ogg", "audio/ogg"},
        {"oga", "audio/ogg"},
        {"opus", "audio/ogg"},
        {"m4a", "audio/mp4"},
        {"m4b", "audio/mp4"},
        {"aac", "audio/aac"},
        {"aif", "audio/aiff"},
        {"aiff", "audio/aiff"},
        {"txt", "text/plain; charset=utf-8"},
        {"log", "text/plain; charset=utf-8"},
        {"cue", "text/plain; charset=utf-8"},
        {"ini", "text/plain; charset=utf-8"},
        {"m3u", "audio/x-mpegurl"},
        {"m3u8", "audio/x-mpegurl"},
        {"jpg", "image/jpeg"},
        {"jpeg", "image/jpeg"},
        {"png", "image/png"},
        {"json", "application/json"},
        {"pdf", "application/pdf"},
    };
    const char *dot = path ? strrchr(path, '.') : NULL;
    const char *slash = path ? strrchr(path, '/') : NULL;
    if (dot && (!slash || dot > slash) && dot[1]) {
        for (size_t i = 0; i < CORE_ARRAY_SIZE(k_types); i++) {
            if (eq_ci(dot + 1, k_types[i].ext)) return k_types[i].type;
        }
    }
    return "application/octet-stream";
}

// "host:80" -> "host" for http (and ":443" for https) so both header forms compare equal.
static size_t hostport_len(const char *hp, size_t n, bool https) {
    const char *def = https ? ":443" : ":80";
    const size_t dl = strlen(def);
    if (n > dl && strncmp(hp + n - dl, def, dl) == 0) return n - dl;
    return n;
}

bool net_origin_allowed(const char *origin, const char *host) {
    if (!origin || !*origin) return true;  // not a browser cross-site request (curl, scripts)
    if (!host || !*host) return false;
    const char *sep = strstr(origin, "://");
    if (!sep) return false;  // includes "null"
    const size_t scheme_len = (size_t)(sep - origin);
    const bool https = scheme_len == 5 && eq_ci_n(origin, "https", 5);
    if (!https && !(scheme_len == 4 && eq_ci_n(origin, "http", 4))) return false;
    const char *hp = sep + 3;
    size_t on = strcspn(hp, "/");
    if (on == 0) return false;
    on = hostport_len(hp, on, https);
    size_t hn = strlen(host);
    while (hn && (host[hn - 1] == ' ' || host[hn - 1] == '\t')) hn--;
    hn = hostport_len(host, hn, https);
    return on == hn && eq_ci_n(hp, host, on);
}

static bool is_ipv4(const char *s, size_t n) {
    int parts = 0, digits = 0;
    for (size_t i = 0; i <= n; i++) {
        if (i == n || s[i] == '.') {
            if (digits == 0 || digits > 3) return false;
            parts++;
            digits = 0;
        } else if (s[i] >= '0' && s[i] <= '9') {
            digits++;
        } else {
            return false;
        }
    }
    return parts == 4;
}

bool net_host_allowed(const char *host) {
    if (!host) return true;
    while (*host == ' ' || *host == '\t') host++;
    size_t n = strlen(host);
    while (n && (host[n - 1] == ' ' || host[n - 1] == '\t')) n--;
    if (n == 0) return true;
    if (host[0] == '[') return true;  // IPv6 literal
    // Strip ":port".
    for (size_t i = n; i-- > 0;) {
        if (host[i] == ':') {
            for (size_t k = i + 1; k < n; k++) {
                if (host[k] < '0' || host[k] > '9') return false;
            }
            n = i;
            break;
        }
        if (host[i] < '0' || host[i] > '9') break;
    }
    if (n && host[n - 1] == '.') n--;  // "player.local."
    if (n == 0) return false;
    if (is_ipv4(host, n)) return true;
    if (!memchr(host, '.', n)) return true;  // single label: typed by the user, resolved locally
    static const char *const k_local[] = {".local",  ".lan",         ".home",     ".home.arpa",
                                          ".internal", ".localdomain", ".intranet", ".fritz.box"};
    for (size_t i = 0; i < CORE_ARRAY_SIZE(k_local); i++) {
        const size_t sl = strlen(k_local[i]);
        if (n > sl && eq_ci_n(host + n - sl, k_local[i], sl)) return true;
    }
    return false;
}

// ============================================================== Wi-Fi bits ====

bool net_wpa_pass_valid(const char *pass) {
    if (!pass) return false;
    const size_t n = strlen(pass);
    if (n == 64) {
        for (size_t i = 0; i < n; i++) {
            if (hexval(pass[i]) < 0) return false;
        }
        return true;
    }
    if (n < 8 || n > 63) return false;
    for (size_t i = 0; i < n; i++) {
        const unsigned char c = (unsigned char)pass[i];
        if (c < 0x20 || c > 0x7E) return false;
    }
    return true;
}

void net_ap_ssid(const char *device_name, const uint8_t mac[6], char *out, size_t out_size) {
    if (!out || out_size == 0) return;
    out[0] = 0;
    const char *name = (device_name && *device_name) ? device_name : "player";
    char suffix[8];
    snprintf(suffix, sizeof suffix, "-%02X%02X", mac ? mac[4] : 0, mac ? mac[5] : 0);
    const size_t sl = strlen(suffix);
    size_t max_total = out_size - 1;
    if (max_total > 32) max_total = 32;
    if (max_total <= sl) {
        core_strlcpy(out, suffix + 1, out_size);
        return;
    }
    size_t n = strlen(name);
    if (n > max_total - sl) {
        n = max_total - sl;
        while (n > 0 && ((unsigned char)name[n] & 0xC0) == 0x80) n--;  // do not cut a UTF-8 sequence
    }
    memcpy(out, name, n);
    memcpy(out + n, suffix, sl + 1);
}

void net_random_chars(char *out, size_t n, const char *alphabet, uint32_t (*rng)(void *user), void *user) {
    if (!out) return;
    const size_t k = alphabet ? strlen(alphabet) : 0;
    if (!k || !rng) {
        out[0] = 0;
        return;
    }
    // Largest accepted value: the count of accepted values (lim + 1) is a multiple of k, so
    // every character is equally likely (rejection sampling).
    const uint32_t lim = UINT32_MAX - (uint32_t)((((uint64_t)UINT32_MAX) + 1u) % k);
    for (size_t i = 0; i < n; i++) {
        uint32_t r;
        do {
            r = rng(user);
        } while (r > lim);
        out[i] = alphabet[r % k];
    }
    out[n] = 0;
}

void net_random_digits(char *out, size_t n, uint32_t (*rng)(void *user), void *user) {
    net_random_chars(out, n, "0123456789", rng, user);
}

// =================================================================== clock ====

int net_parse_unix_time(const char *text, int64_t *sec, int32_t *usec) {
    if (!text || !sec) return CORE_EINVAL;
    const char *p = text;
    while (*p == ' ' || *p == '\t') p++;
    if (*p < '0' || *p > '9') return CORE_EINVAL;  // no sign, no leading dot
    int64_t s = 0;
    while (*p >= '0' && *p <= '9') {
        if (s > NET_TIME_VALID_MAX) return CORE_EINVAL;  // stops the overflow long before int64 does
        s = s * 10 + (*p - '0');
        p++;
    }
    int32_t us = 0;
    if (*p == '.') {
        p++;
        if (*p < '0' || *p > '9') return CORE_EINVAL;
        int32_t scale = 100000;
        while (*p >= '0' && *p <= '9') {
            us += (int32_t)(*p - '0') * scale;
            scale /= 10;
            p++;
        }
    }
    while (*p == ' ' || *p == '\t') p++;
    if (*p) return CORE_EINVAL;  // exponent, unit or garbage
    if (s < NET_TIME_VALID_MIN || s >= NET_TIME_VALID_MAX) return CORE_EINVAL;
    *sec = s;
    if (usec) *usec = us;
    return CORE_OK;
}

bool net_time_should_set(int64_t device_s, int64_t client_s) {
    if (device_s < NET_TIME_VALID_MIN) return true;
    const int64_t d = device_s > client_s ? device_s - client_s : client_s - device_s;
    return d > NET_TIME_TOLERANCE_S;
}

// ==================================================================== text ====

void net_lower_ascii(const char *s, char *out, size_t size) {
    if (!out || size == 0) return;
    size_t n = 0;
    if (s) {
        for (; s[n] && n + 1 < size; n++) out[n] = lower_ascii(s[n]);
    }
    out[n] = 0;
}
