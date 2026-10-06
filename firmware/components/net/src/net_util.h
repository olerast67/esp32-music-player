// SPDX-License-Identifier: Apache-2.0
// Portable helpers of the web API: query strings, path sandboxing, HTTP header values
// and small validators. No ESP-IDF here, everything is unit-tested on the PC
// (test_host/).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/base.h"

#ifdef __cplusplus
extern "C" {
#endif

// Extra error codes used inside the net component only (below the core_err_t range).
enum {
    NET_EEXIST = -100,     // target already exists
    NET_ENOTEMPTY = -101,  // folder is not empty
    NET_ENOSPC = -102,     // card full
    NET_EISDIR = -103,     // a folder where a file was expected
    NET_ENOTDIR = -104,    // a file where a folder was expected
    NET_ETOOLONG = -105,   // path or value too long
    NET_ECLIENT = -106,    // the client stopped sending (connection closed / timeout)
    NET_ETOODEEP = -107,   // folder nesting beyond the limit
};

// ------------------------------------------------------------ text / UTF-8 ----
bool net_utf8_valid(const char *s, size_t n);

// Percent-decode src[0..n) into out ('+' becomes a space). Rejects malformed escapes,
// %00 and invalid UTF-8 (CORE_EINVAL); NET_ETOOLONG when out is too small.
int net_url_decode(const char *src, size_t n, char *out, size_t out_size);

// Value of key in a raw query string "a=1&b=%D0%B0" (no leading '?', may be NULL).
// Returns CORE_OK, CORE_ENOTFOUND, CORE_EINVAL (bad encoding) or NET_ETOOLONG.
int net_query_get(const char *query, const char *key, char *out, size_t out_size);
// "1", "true", "yes", "on" (case-insensitive) -> true; missing or anything else -> false.
bool net_query_flag(const char *query, const char *key);

// ------------------------------------------------------------------ paths ----
// Map an API path ("/Music/a.flac", "Music/a.flac", "/" or "") to a file-system path
// below root. Empty and "." segments are dropped; "..", segments made only of dots and
// spaces, backslashes and control characters are rejected (CORE_EINVAL). abs_out gets
// root + "/" + segments (root itself for the root); api_out (optional) gets the
// normalized API path, always starting with "/". NET_ETOOLONG when abs_out would reach
// CORE_PATH_MAX (the player cannot open longer paths) or a buffer is too small.
int net_path_resolve(const char *root, const char *api_path, char *abs_out, size_t abs_size, char *api_out,
                     size_t api_size);
// Reverse mapping: "/sdcard/Music/x" with root "/sdcard" -> "/Music/x". CORE_EINVAL if
// abs is not below root.
int net_path_to_api(const char *root, const char *abs, char *out, size_t out_size);
// True if path equals dir or lies inside it ("/a/b" is inside "/a", "/ab" is not).
bool net_path_within(const char *path, const char *dir);

// A file or folder name the API may create: 1..255 bytes of valid UTF-8, no '/', '\',
// control characters or FAT-reserved characters (" * : < > ? |), not "." / "..",
// no trailing dot or space.
bool net_name_valid(const char *name);
// Every segment of a normalized API path passes net_name_valid (for paths the API creates).
bool net_api_path_creatable(const char *api_path);
// EQ preset name: net_name_valid, at most max_len bytes and not starting with '.'.
bool net_preset_name_valid(const char *name, size_t max_len);

// ------------------------------------------------------------ HTTP headers ----
// Content-Disposition with an ASCII fallback and the RFC 5987 UTF-8 form:
//   attachment; filename="Kino - _.flac"; filename*=UTF-8''Kino%20-%20%D0%93.flac
// Returns NET_ETOOLONG if out is too small.
int net_content_disposition(const char *filename, bool attachment, char *out, size_t out_size);
// MIME type by file extension (application/octet-stream when unknown).
const char *net_mime_type(const char *path);
// Cross-site request check for state-changing requests: an Origin header, when present,
// must name the same host (and port) as the Host header. "null" is refused.
bool net_origin_allowed(const char *origin, const char *host);
// DNS-rebinding guard for the Host header: an IP literal, a single-label name ("player"),
// or a name in a local-only zone (.local, .lan, .home, .home.arpa, .internal,
// .localdomain, .intranet, .fritz.box). A missing Host (HTTP/1.0) is allowed.
bool net_host_allowed(const char *host);

// --------------------------------------------------------------- Wi-Fi bits ----
// WPA2-PSK passphrase: 8..63 printable ASCII characters, or 64 hex digits.
bool net_wpa_pass_valid(const char *pass);
// Access point name "<device_name>-XXXX" (last two MAC bytes, upper-case hex), with
// the device name shortened so the SSID fits 32 bytes. Empty name -> "player".
void net_ap_ssid(const char *device_name, const uint8_t mac[6], char *out, size_t out_size);
// n random characters of alphabet (each equally likely, rejection sampling) + terminator;
// out needs n + 1. An empty alphabet gives "".
void net_random_chars(char *out, size_t n, const char *alphabet, uint32_t (*rng)(void *user), void *user);
// n random decimal digits (net_random_chars with "0123456789").
void net_random_digits(char *out, size_t n, uint32_t (*rng)(void *user), void *user);
// Access point passphrases: lower-case letters without i, l and o, and the digits (33
// symbols, nothing to confuse when typed from the screen). 12 of them are 60 bits: a captured
// WPA2 handshake cannot be cracked offline, unlike 8 digits (10^8 tries, minutes on a GPU).
#define NET_AP_PASS_ALPHABET "abcdefghjkmnpqrstuvwxyz0123456789"
#define NET_AP_PASS_LEN 12

// ------------------------------------------------------------------ clock ----
// POST /api/time: the browser tells the player the time, so scrobble timestamps are real
// even without internet (the ESP32 has no battery-backed clock and boots at 1970).
#define NET_TIME_VALID_MIN 1704067200LL  // 2024-01-01T00:00:00Z: an earlier device clock is "not set"
#define NET_TIME_VALID_MAX 4102444800LL  // 2100-01-01T00:00:00Z: later client values are refused
#define NET_TIME_TOLERANCE_S 5           // a valid clock is only corrected when it is further off

// Parse the text of a JSON number or numeric string holding Unix time in seconds
// ("1727712000", "1727712000.25", surrounding blanks allowed): *sec gets the whole
// seconds, *usec (optional) the fraction in microseconds (extra digits are dropped).
// Signs, exponents and anything outside [NET_TIME_VALID_MIN, NET_TIME_VALID_MAX) give
// CORE_EINVAL.
int net_parse_unix_time(const char *text, int64_t *sec, int32_t *usec);
// Should the device clock (device_s, Unix seconds) be set to client_s? Yes when the
// device clock is not set (before NET_TIME_VALID_MIN) or differs by more than
// NET_TIME_TOLERANCE_S. client_s must already be valid.
bool net_time_should_set(int64_t device_s, int64_t client_s);

// ------------------------------------------------------------------- text ----
// ASCII lower-case copy of s (other bytes unchanged), cut to size - 1 bytes.
void net_lower_ascii(const char *s, char *out, size_t size);

#ifdef __cplusplus
}
#endif
