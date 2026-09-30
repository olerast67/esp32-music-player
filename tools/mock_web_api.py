#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Mock of the player's web API (docs/WEB_API.md) for working on the web UI without hardware.

Serves index.html, app.js and style.css from firmware/components/web/www (read from disk on every request, so
edits show up on reload) and answers every /api/ endpoint with in-memory data: a music card, a playing queue,
library scans, EQ presets stored as files on the card, a scrobbler log, the clock, OTA and reboot.

It follows the firmware (firmware/components/net) where it matters for the UI:
  * settings have the keys, text formats, ranges (clamped) and validation of core/src/settings/settings.c;
  * GET /api/status always carries every documented field, the codec is a lower-case string;
  * static files are sent gzip-compressed with an ETag, /favicon.ico is 404, /api/ answers carry no-store;
  * the Host and Origin checks refuse DNS rebinding and cross-site requests (403);
  * uploads and OTA images are throttled (default 300 KB/s) and written to "<name>.part" first;
  * the server handles one request at a time, like esp_http_server (use --parallel to lift that);
  * after OTA or reboot the API answers 503 for a few seconds and the clock starts at 1970 again.

Usage:
    python tools/mock_web_api.py [--port 8080] [--speed 300] [--parallel] [--verbose]
    python tools/mock_web_api.py --selftest        # exercise every endpoint and exit (0 = all passed)

--selftest also checks that the www files stay under 80 KB and the EQ preview math of app.js (the code between the
eq-math markers) against an independent RBJ cookbook implementation when Node.js is on PATH.

Standard library only, Python 3.8+.
"""

import argparse
import cmath
import gzip
import hashlib
import http.client
import ipaddress
import json
import math
import os
import posixpath
import re
import shutil
import subprocess
import sys
import tempfile
import threading
import time
import urllib.parse
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
WWW_DEFAULT = os.path.join(ROOT, 'firmware', 'components', 'web', 'www')
STATIC = {'/': 'index.html', '/index.html': 'index.html', '/app.js': 'app.js', '/style.css': 'style.css'}
MIME = {'.html': 'text/html; charset=utf-8', '.js': 'text/javascript; charset=utf-8',
        '.css': 'text/css; charset=utf-8'}
WWW_RAW_LIMIT = 80 * 1024            # the firmware embeds these files; keep the page small

CARD_BYTES = 63_864_569_856          # a "64 GB" microSD card
OTHER_USED_BYTES = 21_474_836_480    # music that is on the card but not modelled file by file
OTHER_TRACKS = 1840                  # tracks of that music, for the library counters
STORE_LIMIT = 256 * 1024 * 1024      # uploaded bytes kept in memory; beyond that only sizes are kept
OTA_SLOT_BYTES = 3 * 1024 * 1024     # Lite board: 3 MB OTA slots
MUSIC_ROOT = '/sdcard'               # file-system prefix of API paths (eq_preset_file accepts both forms)
STATE_DIR = '/.player'
EQ_DIR = STATE_DIR + '/eq'
DB_DIR = STATE_DIR + '/db'
DSP_MAX_BANDS = 10
PRESET_NAME_MAX = 47
JSON_BODY_MAX = 1024                 # /api/player, /api/library/rescan, /api/eq, /api/time
SETTINGS_BODY_MAX = 8192
EQ_FILE_MAX = 65536
TIME_MIN, TIME_MAX, TIME_TOLERANCE = 1_704_067_200, 4_102_444_800, 5   # 2024-01-01 .. 2100-01-01, 5 s
AUDIO_EXT = re.compile(r'\.(flac|mp3|wav|aiff?|ogg|oga|opus|m4a|m4b|aac|dsf|dff|wv|ape)$', re.I)
LOCAL_ZONES = ('.local', '.lan', '.home', '.home.arpa', '.internal', '.localdomain', '.intranet', '.fritz.box')


class ApiError(Exception):
    def __init__(self, status, message, headers=None):
        super().__init__(message)
        self.status = status
        self.message = message
        self.headers = headers or {}


class JsonNum(str):
    """A JSON number kept as its source text, like the firmware's flat parser hands it over."""


def _no_constant(name):
    raise ValueError('NaN and Infinity are not JSON: ' + name)


# --------------------------------------------------------------------------- text helpers (firmware ports)

NUM_RE = r'[-+]?(?:\d+(?:[.,]\d+)?|[.,]\d+|\d+\.)(?:[eE][-+]?\d+)?'


def fmt_float(v, min_dec, max_dec):
    """dsp_text_format_float: round to max_dec decimals, trim zeros down to min_dec, never "-0"."""
    v = v if math.isfinite(v) else 0.0
    scaled = int(abs(v) * 10 ** max_dec + 0.5)
    ip, fp = divmod(scaled, 10 ** max_dec)
    dec = max_dec
    while dec > min_dec and fp % 10 == 0:
        fp //= 10
        dec -= 1
    text = ('-' if v < 0 and scaled else '') + str(ip)
    return text + ('.' + str(fp).zfill(dec) if dec else '')


def parse_float(text):
    """settings.c parse_float: a number, optional unit word ("-6 dB"), ',' as decimal point. None when invalid."""
    m = re.fullmatch(r'[ \t]*(' + NUM_RE + r')[ \t]*[A-Za-z%]*[ \t]*', text)
    if not m:
        return None
    try:
        v = float(m.group(1).replace(',', '.'))
    except ValueError:
        return None
    return v if math.isfinite(v) else None


def parse_int(text):
    m = re.fullmatch(r'[ \t]*([-+]?\d+)[ \t]*[A-Za-z%]*[ \t]*', text)
    return int(m.group(1)) if m else None


def parse_bool(text):
    t = text.strip(' \t').lower()
    if t in ('on', 'true', 'yes', '1'):
        return True
    if t in ('off', 'false', 'no', '0'):
        return False
    return None


BAND_TYPES = {'PK': 'PK', 'PEQ': 'PK', 'PEAK': 'PK', 'LSC': 'LSC', 'LS': 'LSC', 'LSQ': 'LSC', 'HSC': 'HSC',
              'HS': 'HSC', 'HSQ': 'HSC', 'LP': 'LP', 'LPQ': 'LP', 'HP': 'HP', 'HPQ': 'HP'}
PLACEHOLDER_BAND = {'on': False, 'type': 'PK', 'fc': 1000.0, 'gain': 0.0, 'q': 1.0}


def parse_band(text):
    """peq_band_parse: one AutoEQ / Equalizer APO filter, with or without "Filter N:". None when invalid."""
    s = text.strip()
    m = re.match(r'(?i)filter\b[^:]*:\s*', s)
    if m:
        s = s[m.end():]
    m = re.match(r'(?i)(on|off)\s+([a-z]+)(.*)$', s)
    kind = m and BAND_TYPES.get(m.group(2).upper())
    if not kind:
        return None
    rest = m.group(3)

    def value(key, unit=''):
        found = re.search(r'(?i)\b' + key + r'\s+' + unit + '(' + NUM_RE + r')\s*(khz|hz)?', rest)
        if not found:
            return None, None
        return float(found.group(1).replace(',', '.')), (found.group(2) or '').lower()
    fc, unit = value('fc')
    if fc is None or not fc > 0:
        return None
    fc *= 1000 if unit == 'khz' else 1
    gain = value('gain')[0] or 0.0
    q = value('q')[0]
    bw = value('bw', r'(?:oct\s+)?')[0]
    if q is not None and not q > 0:
        return None
    if bw is not None:
        if not 0 < bw <= 10:
            return None
        q = math.sqrt(2 ** bw) / (2 ** bw - 1)
    band = {'on': m.group(1).lower() == 'on', 'type': kind, 'fc': min(40000.0, max(10.0, fc)),
            'gain': min(30.0, max(-30.0, gain)), 'q': min(30.0, max(0.05, q if q is not None else 0.7071))}
    if kind in ('LP', 'HP'):
        band['gain'] = 0.0
    return band


def format_band(b):
    head = '%s %s Fc %s Hz' % ('ON' if b['on'] else 'OFF', b['type'], fmt_float(b['fc'], 0, 2))
    if b['type'] in ('LP', 'HP'):
        return head + ' Q ' + fmt_float(b['q'], 2, 3)
    return head + ' Gain %s dB Q %s' % (fmt_float(b['gain'], 1, 2), fmt_float(b['q'], 2, 3))


def parse_autoeq(text):
    """eq_preset_parse_autoeq: (preamp, bands) or None when the text holds neither a preamp nor a filter."""
    preamp, have_preamp, bands = 0.0, False, []
    for line in text.lstrip('﻿').splitlines():
        s = line.strip(' \t')
        if s.lower().startswith('preamp'):
            m = re.match(r'[^:]*:[ \t]*(' + NUM_RE + ')', s)
            if m:
                preamp += float(m.group(1).replace(',', '.'))
                have_preamp = True
        elif s.lower().startswith('filter'):
            b = parse_band(s)
            if b and len(bands) < DSP_MAX_BANDS:
                bands.append(b)
    if not have_preamp and not bands:
        return None
    return min(30.0, max(-30.0, preamp)), bands


def name_valid(name):
    """net_name_valid: a file or folder name the API may create."""
    return (0 < len(name.encode()) <= 255 and name not in ('.', '..') and not re.search(r'[\x00-\x1f\x7f/\\"*:<>?|]', name)
            and not name.endswith(('.', ' ')))


def preset_name_valid(name):
    return name_valid(name) and len(name.encode()) <= PRESET_NAME_MAX and not name.startswith('.')


def wpa_pass_valid(p):
    if len(p) == 64:
        return bool(re.fullmatch(r'[0-9a-fA-F]{64}', p))
    return 8 <= len(p) <= 63 and all(0x20 <= ord(c) <= 0x7e for c in p)


def host_allowed(host):
    """net_host_allowed: an IP literal, a single-label name or a local zone (DNS rebinding guard)."""
    if not host:
        return True
    h = host.lower()
    if h.startswith('['):
        return ']' in h
    h = h.rsplit(':', 1)[0] if h.count(':') == 1 else h
    try:
        ipaddress.ip_address(h)
        return True
    except ValueError:
        pass
    h = h.rstrip('.')
    return '.' not in h or h.endswith(LOCAL_ZONES)


def origin_allowed(origin, host):
    """net_origin_allowed: the Origin of a state-changing request must name the Host."""
    if origin == 'null':
        return False
    parts = urllib.parse.urlsplit(origin)
    return parts.scheme in ('http', 'https') and parts.netloc.lower() == (host or '').lower()


# JSON value helpers of net_json.c: numbers and numeric strings are accepted.
def nj_float(v):
    if isinstance(v, bool) or not isinstance(v, str):
        return None
    try:
        f = float(v.strip(' \t'))
    except ValueError:
        return None
    return f if math.isfinite(f) else None


def nj_int(v):
    f = nj_float(v)
    return int(f) if f is not None and f == math.floor(f) and abs(f) <= 9e15 else None


def nj_bool(v):
    if isinstance(v, bool):
        return v
    if isinstance(v, str):
        t = v.strip(' \t').lower()
        if t in ('true', '1', 'on', 'yes'):
            return True
        if t in ('false', '0', 'off', 'no'):
            return False
    return None


# --------------------------------------------------------------------------- settings (core/src/settings/settings.c)

B, I, F, E, S, BAND, OUTBITS = 'bool', 'int', 'float', 'enum', 'str', 'band', 'outbits'
# (key, type, default in the mock, range / names / max bytes, check). Defaults differ from the firmware's where a
# playing demo needs them (mode "wifi": the page only exists in Wi-Fi mode; an AutoEQ preset is active).
SETTINGS_TABLE = [
    ('version', I, '1', (0, 1000000), None),
    ('mode', E, 'wifi', ('wired', 'bluetooth', 'wifi'), None),
    ('volume_db', F, '-18.0', (-96, 0), None),
    ('volume_max_db', F, '-6.0', (-60, 0), None),
    ('volume_start_max_db', F, '-20.0', (-96, 0), None),
    ('gapless', B, 'on', None, None),
    ('resume_on_start', B, 'on', None, None),
    ('shuffle', B, 'off', None, None),
    ('repeat', E, 'all', ('off', 'all', 'one'), None),
    ('dsp.eq_enabled', B, 'on', None, None),
    ('dsp.eq.name', S, None, 48, None),
    ('dsp.eq.preamp_db', F, None, (-30, 30), None),
] + [('dsp.eq.band%d' % i, BAND, None, i - 1, None) for i in range(1, DSP_MAX_BANDS + 1)] + [
    ('dsp.rg_mode', E, 'auto', ('off', 'track', 'album', 'auto'), None),
    ('dsp.rg_preamp_db', F, '0.0', (-30, 30), None),
    ('dsp.rg_fallback_db', F, '-6.0', (-30, 30), None),
    ('dsp.rg_prevent_clip', B, 'on', None, None),
    ('dsp.crossfeed_enabled', B, 'off', None, None),
    ('dsp.crossfeed_fcut_hz', I, '700', (300, 2000), None),
    ('dsp.crossfeed_level_db', F, '4.5', (1, 15), None),
    ('dsp.sw_volume', B, 'off', None, None),
    ('dsp.volume_db', F, '0.0', (-127, 0), None),
    ('dsp.limiter_enabled', B, 'on', None, None),
    ('dsp.out_bits', OUTBITS, '32', None, None),
    ('eq_preset_file', S, '', 256, 'eqfile'),
    ('bt_last_device', S, 'a0:c9:a0:12:34:56', 18, 'mac'),
    ('bt_last_name', S, 'WH-1000XM4', 64, None),
    ('bt_sbc_xq', B, 'on', None, None),
    ('bt_auto_reconnect', B, 'on', None, None),
    ('wifi_ssid', S, '', 33, 'ssid'),
    ('wifi_pass', S, 'secret-password', 65, 'wpa'),
    ('wifi_ap_mode', B, 'on', None, None),
    ('device_name', S, 'player', 32, 'host'),
    ('brightness', I, '40', (1, 100), None),
    ('auto_brightness', B, 'off', None, None),
    ('screen_timeout_s', I, '10', (0, 3600), None),
    ('theme', E, 'dark', ('dark', 'light', 'contrast'), None),
    ('lang', E, 'ru', ('ru', 'en'), None),
    ('wheel_reverse', B, 'off', None, None),
    ('wheel_role', E, 'volume', ('volume', 'seek'), None),
    ('hold_allows_volume', B, 'on', None, None),
    ('headset_buttons', B, 'on', None, None),
    ('sleep_timer_default_min', I, '30', (0, 600), None),
    ('auto_off_min', I, '20', (0, 600), None),
    ('scrobble_log', B, 'on', None, None),
    ('library_ignore_articles', B, 'on', None, None),
    ('first_boot_done', B, 'on', None, None),
]
SETTINGS_SPEC = {row[0]: row for row in SETTINGS_TABLE}


def canonical(kind, spec, check, value):
    """settings_set_string + format_value for the plain keys: the stored text, or None when refused."""
    if kind == B:
        b = parse_bool(value)
        return None if b is None else ('on' if b else 'off')
    if kind == I:
        x = parse_int(value)
        return None if x is None else str(min(spec[1], max(spec[0], x)))
    if kind == F:
        x = parse_float(value)
        return None if x is None else fmt_float(min(spec[1], max(spec[0], x)), 1, 2)
    if kind == OUTBITS:
        x = parse_int(value)
        return str(x) if x in (16, 24, 32) else None
    if kind == E:
        v = value.strip(' \t').lower()
        if v in spec:
            return v
        x = parse_int(v)
        return spec[x] if x is not None and 0 <= x < len(spec) else None
    # string
    if len(value.encode()) >= spec or re.search(r'[\x00-\x1f\x7f]', value):
        return None
    if check == 'mac':
        if value == '':
            return ''
        if not re.fullmatch(r'[0-9a-fA-F]{2}([:-][0-9a-fA-F]{2}){5}', value):
            return None
        return re.sub('-', ':', value).lower()
    if check == 'host' and not re.fullmatch(r'[A-Za-z0-9](?:[A-Za-z0-9-]{0,29}[A-Za-z0-9])?', value):
        return None
    if check == 'ssid' and len(value.encode()) > 32:
        return None
    return value


# --------------------------------------------------------------------------- fake card

def _dir():
    return {'type': 'dir', 'children': {}}


def _file(size, data=None):
    return {'type': 'file', 'size': size, 'data': data}


def _preset(preamp, bands):
    lines = ['Preamp: %.1f dB' % preamp]
    for i, (kind, fc, gain, q) in enumerate(bands, 1):
        lines.append('Filter %d: ON %s Fc %d Hz Gain %.1f dB Q %.2f' % (i, kind, fc, gain, q))
    return ('\n'.join(lines) + '\n').encode()


# Made-up example curves in the AutoEQ ParametricEQ.txt format (not measurement data).
PRESETS = {
    'Sennheiser HD 600': _preset(-6.2, [('LSC', 105, 5.8, 0.70), ('PK', 180, -1.9, 0.62), ('PK', 1350, -1.6, 1.80),
                                        ('PK', 2900, 3.1, 2.40), ('PK', 4400, -1.8, 4.10), ('PK', 5900, 2.6, 3.20),
                                        ('PK', 7600, -2.9, 5.50), ('PK', 9900, 1.7, 2.00), ('HSC', 10000, -2.4, 0.70),
                                        ('PK', 13500, -1.2, 1.50)]),
    'Moondrop Aria': _preset(-4.1, [('LSC', 105, 3.2, 0.70), ('PK', 42, 1.1, 0.40), ('PK', 1900, -2.2, 1.30),
                                    ('PK', 3300, 1.4, 3.00), ('PK', 5200, -3.0, 3.40), ('PK', 8200, 2.4, 2.80),
                                    ('HSC', 10000, 1.9, 0.70)]),
    'Sony WH-1000XM4': _preset(-7.4, [('LSC', 105, -3.4, 0.70), ('PK', 260, -2.8, 0.90), ('PK', 1100, 1.6, 1.10),
                                      ('PK', 2600, 6.1, 1.70), ('PK', 4700, 3.5, 3.60), ('PK', 7100, -3.8, 3.80),
                                      ('PK', 9300, 2.2, 2.50), ('HSC', 10000, -1.8, 0.70), ('PK', 15000, -2.5, 1.30),
                                      ('PK', 60, 0.8, 1.00)]),
}

# The firmware's built-in presets (core/src/dsp/eq_preset.c).
BUILTIN = {
    'Flat': (0.0, []),
    'Bass': (-6.0, [('LSC', 105, 6.0, 0.70)]),
    'Treble': (-5.0, [('HSC', 6000, 5.0, 0.70)]),
    'Vocal': (-3.5, [('LSC', 120, -2.0, 0.70), ('PK', 300, -1.5, 1.00), ('PK', 2500, 3.0, 1.00),
                     ('HSC', 10000, -1.0, 0.70)]),
    'Loudness': (-6.5, [('LSC', 90, 6.0, 0.70), ('PK', 2800, -1.5, 1.20), ('HSC', 9000, 4.0, 0.70)]),
}


def builtin_eq(name):
    preamp, bands = BUILTIN[name]
    return {'name': name, 'preamp': preamp,
            'bands': [{'on': True, 'type': k, 'fc': float(fc), 'gain': g, 'q': q} for k, fc, g, q in bands]}


ALBUMS = [
    ('Pink Floyd', 'The Dark Side of the Moon', 1973, 'flac', 44100, 16,
     [('Speak to Me', 68), ('Breathe (In the Air)', 169), ('On the Run', 225), ('Time', 413),
      ('The Great Gig in the Sky', 276), ('Money', 382), ('Us and Them', 469), ('Any Colour You Like', 206),
      ('Brain Damage', 226), ('Eclipse', 123)]),
    ('Кино', 'Группа крови', 1988, 'flac', 44100, 16,
     [('Группа крови', 285), ('Закрой за мной дверь, я ухожу', 256), ('Война', 261), ('Спокойная ночь', 364),
      ('Мама, мы все тяжело больны', 247), ('Звезда по имени Солнце', 225)]),
    ('Glenn Gould', 'Bach - Goldberg Variations [24-96]', 1981, 'flac', 96000, 24,
     [('Aria', 184), ('Variatio 1', 66), ('Variatio 2', 45), ('Variatio 3', 68), ('Variatio 4', 36)]),
    ('Radiohead', 'OK Computer', 1997, 'mp3', 44100, 16,
     [('Airbag', 284), ('Paranoid Android', 383), ('Subterranean Homesick Alien', 267), ('Exit Music', 264),
      ('Let Down', 299), ('Karma Police', 264)]),
    ('Miles Davis', 'Kind of Blue [DSD64]', 1959, 'dsf', 2822400, 1,
     [('So What', 562), ('Freddie Freeloader', 586)]),
]


def track_size(codec, rate, bits, seconds):
    if codec == 'mp3':
        return seconds * 320 * 1000 // 8
    if codec == 'dsf':
        return seconds * rate * 2 // 8
    return int(seconds * rate * bits * 2 / 8 * 0.62)      # FLAC compresses to about 62 %


def build_card():
    root = _dir()
    music = root['children'].setdefault('Music', _dir())
    queue = []
    for artist, album, year, codec, rate, bits, tracks in ALBUMS:
        folder = music['children'].setdefault(artist, _dir())['children'].setdefault(album, _dir())
        for no, (title, seconds) in enumerate(tracks, 1):
            name = '%02d %s.%s' % (no, title, codec)
            folder['children'][name] = _file(track_size(codec, rate, bits, seconds))
            queue.append({'title': title, 'artist': artist, 'album': album, 'year': year, 'track_no': no,
                          'path': '/Music/%s/%s/%s' % (artist, album, name), 'duration_ms': seconds * 1000,
                          'codec': codec, 'sample_rate': rate, 'bits': bits,
                          'bitrate_kbps': 320 if codec == 'mp3' else rate * bits * 2 * 62 // 100000})
        folder['children']['cover.jpg'] = _file(412_338)
    books = root['children'].setdefault('Audiobooks', _dir())
    book = books['children'].setdefault('Стругацкие - Пикник на обочине', _dir())
    for no in range(1, 9):
        book['children']['%02d.mp3' % no] = _file(28_000_000 + no * 731_117)
    lists = root['children'].setdefault('Playlists', _dir())
    lists['children']['Избранное.m3u8'] = _file(1_204)
    state = root['children'].setdefault('.player', _dir())
    state['children'].setdefault('db', _dir())['children']['library.idx'] = _file(2_411_520)
    eq = state['children'].setdefault('eq', _dir())
    for name, text in PRESETS.items():
        eq['children'][name + '.txt'] = _file(len(text), text)
    return root, queue


class Player:
    """The mock's whole state. Every method is called with self.lock held."""

    def __init__(self, speed_kbs, reboot_s):
        self.lock = threading.RLock()
        self.speed = speed_kbs * 1024
        self.reboot_s = reboot_s
        self.card, self.queue = build_card()
        self.settings = {k: v for k, kind, v, spec, check in SETTINGS_TABLE if v is not None}
        self.eq = builtin_eq('Flat')
        self.firmware = '0.1.0'
        self.ota_rollback = False
        self.boot = time.monotonic()
        self.down_until = 0.0
        self.clock = (self.boot, 0.0)      # (monotonic, unix) pair: the ESP32 starts at 1970 after a boot
        self.stored = 0
        self.state, self.index, self.pos_ms, self.tick = 'playing', 3, 97_000, time.monotonic()
        self.scan = None
        self.files_seen = 0
        self.files_total = 0
        self.scrobbles = [self._scrobble_line(self.queue[i], 1_758_900_000 + i * 400, 'L') for i in range(12)]
        self.scrobbles.append(self._scrobble_line(self.queue[12], 1_758_905_000, 'S'))
        self.put_settings({'eq_preset_file': EQ_DIR + '/Sennheiser HD 600.txt'})

    # ---- clock ----
    def now(self):
        mono, unix = self.clock
        return unix + (time.monotonic() - mono)

    def set_time(self, unix):
        """POST /api/time: set when the clock is not set (before 2024) or more than 5 s off."""
        cur = self.now()
        if cur >= TIME_MIN and abs(cur - unix) <= TIME_TOLERANCE:
            return False
        self.clock = (time.monotonic(), unix)
        return True

    # ---- card ----
    @staticmethod
    def split(path):
        """net_path_resolve: drop empty and "." segments, refuse "..", dot/space endings, backslashes, controls."""
        if path is None:
            raise ApiError(400, 'missing parameter "path"')
        parts = [p for p in path.split('/') if p not in ('', '.')]
        for p in parts:
            if p.endswith(('.', ' ')) or re.search(r'[\x00-\x1f\x7f\\]', p):
                raise ApiError(400, 'invalid path')
        return parts

    def api_path(self, path):
        return '/' + '/'.join(self.split(path))

    def protected(self, path):
        p = self.api_path(path).lower()
        return p in ('/', STATE_DIR) or p == DB_DIR or p.startswith(DB_DIR + '/')

    def check_protected(self, *paths):
        for p in paths:
            if self.protected(p):
                raise ApiError(403, 'this folder belongs to the player and cannot be changed here')

    def node(self, path, want=None):
        cur = self.card
        for part in self.split(path):
            if cur['type'] != 'dir' or part not in cur['children']:
                raise ApiError(404, 'path not found')
            cur = cur['children'][part]
        if want == 'file' and cur['type'] == 'dir':
            raise ApiError(409, 'path is a folder')
        if want == 'dir' and cur['type'] != 'dir':
            raise ApiError(409, 'folder is not a folder')
        return cur

    def find(self, path):
        try:
            return self.node(path)
        except ApiError:
            return None

    def parent(self, path, create=False):
        parts = self.split(path)
        if not parts:
            raise ApiError(403, 'this folder belongs to the player and cannot be changed here')
        cur = self.card
        for part in parts[:-1]:
            nxt = cur['children'].get(part)
            if nxt is None:
                if not create:
                    raise ApiError(404, 'target folder not found')
                if not name_valid(part):
                    raise ApiError(400, 'invalid folder name')
                nxt = cur['children'][part] = _dir()
            if nxt['type'] != 'dir':
                raise ApiError(409, 'target folder is not a folder')
            cur = nxt
        return cur, parts[-1]

    def used(self, node=None):
        node = node or self.card
        if node['type'] == 'file':
            return node['size']
        return sum(self.used(c) for c in node['children'].values())

    def free(self):
        return max(0, CARD_BYTES - OTHER_USED_BYTES - self.used())

    def forget(self, node):
        if node['type'] == 'file':
            if node['data'] is not None:
                self.stored -= len(node['data'])
        else:
            for child in node['children'].values():
                self.forget(child)

    def busy(self, path):
        """api_path_busy: the file that plays (or a folder holding it) cannot be changed."""
        if self.state == 'stopped':
            return False
        cur, p = self.queue[self.index]['path'].lower(), self.api_path(path).lower()
        return p == '/' or cur == p or cur.startswith(p + '/')

    def check_busy(self, path):
        if self.busy(path):
            raise ApiError(409, 'this file is playing right now: stop playback first')

    # ---- player ----
    @staticmethod
    def _scrobble_line(tr, when, rating):
        return '\t'.join([tr['artist'], tr['album'], tr['title'], str(tr['track_no']), str(tr['duration_ms'] // 1000),
                          rating, str(int(when)), ''])

    def advance(self):
        now = time.monotonic()
        if self.state == 'playing':
            self.pos_ms += int((now - self.tick) * 1000)
            while self.pos_ms >= self.queue[self.index]['duration_ms']:
                tr = self.queue[self.index]
                self.pos_ms -= tr['duration_ms']
                if self.settings['scrobble_log'] == 'on':
                    self.scrobbles.append(self._scrobble_line(tr, self.now(), 'L'))
                if self.settings['repeat'] != 'one':
                    self.index += 1
                    if self.index >= len(self.queue):
                        self.index = 0
                        if self.settings['repeat'] == 'off':
                            self.state, self.pos_ms = 'stopped', 0
                            break
        self.tick = now

    def command(self, body):
        cmd, value = body.get('cmd'), body.get('value')
        if not isinstance(cmd, str) or isinstance(cmd, JsonNum) or not cmd or len(cmd) >= 16:
            raise ApiError(400, 'missing "cmd"')
        self.advance()
        if cmd == 'toggle':
            self.state = 'paused' if self.state == 'playing' else 'playing'
        elif cmd == 'play':
            self.state = 'playing'
        elif cmd == 'pause':
            if self.state == 'playing':
                self.state = 'paused'
        elif cmd == 'stop':
            self.state, self.pos_ms = 'stopped', 0
        elif cmd in ('next', 'prev'):
            if cmd == 'prev' and self.pos_ms > 3000:
                self.pos_ms = 0
            else:
                if cmd == 'next' and self.state != 'stopped' and self.settings['scrobble_log'] == 'on':
                    self.scrobbles.append(self._scrobble_line(self.queue[self.index], self.now(), 'S'))
                self.index = (self.index + (1 if cmd == 'next' else -1)) % len(self.queue)
                self.pos_ms = 0
        elif cmd == 'volume':
            f = nj_float(value)
            if f is None:
                raise ApiError(400, '"volume" needs a number in dB (-60..0)')
            self.set_volume(f)
        elif cmd == 'volume_step':
            n = nj_int(value)
            if n is None:
                raise ApiError(400, '"volume_step" needs a whole number of steps')
            self.set_volume(float(self.settings['volume_db']) + max(-100, min(100, n)))
        elif cmd == 'seek':
            f = nj_float(value)
            if f is None:
                raise ApiError(400, '"seek" needs a position in milliseconds')
            self.pos_ms = int(max(0, min(self.queue[self.index]['duration_ms'] - 1, f)))
        elif cmd == 'shuffle':
            b = nj_bool(value)
            if b is None:
                raise ApiError(400, '"shuffle" needs 0 or 1')
            self.settings['shuffle'] = 'on' if b else 'off'
        elif cmd == 'repeat':
            modes = ('off', 'all', 'one')
            n = value if isinstance(value, str) and not isinstance(value, JsonNum) and value in modes else None
            if n is None:
                i = nj_int(value)
                n = modes[i] if i is not None and 0 <= i <= 2 else None
            if n is None:
                raise ApiError(400, '"repeat" needs 0 (off), 1 (all) or 2 (one)')
            self.settings['repeat'] = n
        elif cmd == 'jump':
            i = nj_int(value)
            if i is None or not 0 <= i < len(self.queue):
                raise ApiError(400, '"jump" needs a queue index')
            self.index, self.pos_ms, self.state = i, 0, 'playing'
        else:
            raise ApiError(400, 'unknown command')

    def set_volume(self, db):
        limit = float(self.settings['volume_max_db'])
        self.settings['volume_db'] = fmt_float(max(-60.0, min(limit, 0.0, db)), 1, 2)

    def dsp_flags(self):
        flags = 0
        if self.settings['dsp.rg_mode'] != 'off':
            flags |= 1
        if self.settings['dsp.eq_enabled'] == 'on' and self.eq['bands']:
            flags |= 2
        if self.settings['dsp.crossfeed_enabled'] == 'on':
            flags |= 4
        if self.settings['dsp.limiter_enabled'] == 'on' and flags:
            flags |= 16
        return flags

    def status(self):
        self.advance()
        tr = self.queue[self.index] if self.state != 'stopped' or self.pos_ms else None
        dop = tr is not None and tr['codec'] == 'dsf'
        flags = self.dsp_flags() if tr and not dop else 0     # DoP bypasses the DSP
        player = {'state': self.state, 'title': '', 'artist': '', 'album': '', 'year': 0, 'track_no': 0, 'path': '',
                  'position_ms': 0, 'duration_ms': 0, 'volume_db': float(self.settings['volume_db']),
                  'volume_max_db': float(self.settings['volume_max_db']), 'codec': '', 'sample_rate': 0, 'bits': 0,
                  'bitrate_kbps': 0, 'bitperfect': False, 'out_rate': 0, 'out_bits': 0, 'dsp_flags': 0,
                  'output': 'Wired', 'output_detail': 'PCM5102A', 'queue_index': self.index,
                  'queue_length': len(self.queue), 'shuffle': self.settings['shuffle'] == 'on',
                  'repeat': self.settings['repeat'], 'sleep_left_s': 0, 'underruns': 0}
        if tr:
            player.update({k: tr[k] for k in ('title', 'artist', 'album', 'year', 'track_no', 'path', 'duration_ms',
                                              'codec', 'sample_rate', 'bits', 'bitrate_kbps')})
            player.update({'position_ms': self.pos_ms, 'bitperfect': not flags, 'dsp_flags': flags,
                           'out_rate': tr['sample_rate'] // 16 if dop else tr['sample_rate'],
                           'out_bits': 24 if dop else tr['bits']})
        up_min = (time.monotonic() - self.boot) / 60
        percent = max(5, 78 - int(up_min / 3))
        if self.scan:
            elapsed = time.monotonic() - self.scan['t0']
            self.files_seen = min(self.scan['total'], int(elapsed * (60 if self.scan['full'] else 400)))
            self.files_total = self.scan['total'] if elapsed > 0.8 else 0     # counted while the scan starts
            if self.files_seen >= self.scan['total']:
                self.scan = None
                self.files_total = self.files_seen
        return {
            'player': player,
            'battery': {'present': True, 'percent': percent, 'charging': False, 'usb_power': False,
                        'volts': round(3.55 + percent * 0.0065, 2), 'hours_left_estimate': percent // 5},
            'storage': {'mounted': True, 'total_bytes': CARD_BYTES, 'free_bytes': self.free(), 'fs_type': 'exFAT'},
            'wifi': {'state': 'ap', 'ssid': self.settings['device_name'] + '-4F2A', 'address': 'http://192.168.4.1',
                     'clients': 1},
            'library': {'scanning': self.scan is not None, 'files_seen': self.files_seen,
                        'files_total': self.files_total, 'tracks': self.count_audio(self.card) + OTHER_TRACKS},
            'version': self.firmware,
        }

    def rescan(self, full):
        self.scan = {'full': bool(full), 't0': time.monotonic(), 'total': self.count_audio(self.card) + OTHER_TRACKS}
        self.files_seen = self.files_total = 0

    def count_audio(self, node):
        return sum(self.count_audio(c) if c['type'] == 'dir' else bool(AUDIO_EXT.search(n))
                   for n, c in node['children'].items())

    # ---- settings ----
    def get_settings(self):
        out = {}
        for key, kind, _, spec, _ in SETTINGS_TABLE:
            if key == 'wifi_pass':
                out[key] = ''                                   # write-only
            elif key == 'dsp.eq.name':
                out[key] = self.eq['name']
            elif key == 'dsp.eq.preamp_db':
                out[key] = fmt_float(self.eq['preamp'], 1, 2)
            elif kind == BAND:
                out[key] = format_band(self.eq['bands'][spec]) if spec < len(self.eq['bands']) else ''
            else:
                out[key] = self.settings[key]
        return out

    def put_settings(self, body):
        """net_settings_apply_json: apply what can be applied, return the rejected keys."""
        rejected = []
        for key, value in body.items():
            spec = SETTINGS_SPEC.get(key)
            if spec is None or key == 'version' or value is None or isinstance(value, (list, dict)):
                rejected.append(key)
                continue
            text = ('on' if value else 'off') if isinstance(value, bool) else value
            if not self.set_setting(spec, text):
                rejected.append(key)
        return rejected

    def set_setting(self, spec, text):
        key, kind, _, rng, check = spec
        if check == 'wpa':
            if text == '':
                return True                                     # "" from GET means unchanged
            if not wpa_pass_valid(text):
                return False
        if check == 'eqfile':
            return self.link_eq_file(text)
        if key == 'dsp.eq.name':
            v = canonical(S, rng, None, text)
            if v is None:
                return False
            self.eq['name'] = v
            return True
        if key == 'dsp.eq.preamp_db':
            v = parse_float(text)
            if v is None:
                return False
            self.eq['preamp'] = min(30.0, max(-30.0, v))
            return True
        if kind == BAND:
            return self.set_band(rng, text)
        v = canonical(kind, rng, check, text)
        if v is None:
            return False
        self.settings[key] = v
        return True

    def set_band(self, idx, text):
        bands = self.eq['bands']
        if not text.strip(' \t'):
            if idx < len(bands):
                bands[idx] = dict(PLACEHOLDER_BAND)
                while bands and bands[-1] == PLACEHOLDER_BAND:
                    bands.pop()
            return True
        b = parse_band(text)
        if b is None:
            return False
        while len(bands) <= idx:
            bands.append(dict(PLACEHOLDER_BAND))
        bands[idx] = b
        return True

    # ---- equalizer ----
    def presets(self):
        folder = self.find(EQ_DIR)
        if not folder or folder['type'] != 'dir':
            return []
        return sorted((n[:-4] for n, c in folder['children'].items()
                       if c['type'] == 'file' and n.lower().endswith('.txt') and len(n) > 4 and not n.startswith('.')),
                      key=str.casefold)

    def load_eq_file(self, api_path):
        node = self.find(api_path)
        if node is None:
            raise ApiError(404, 'preset not found')
        if node['type'] != 'file' or node['size'] > EQ_FILE_MAX:
            raise ApiError(400, 'the preset file holds no filters')
        parsed = parse_autoeq((node['data'] or b'').decode('utf-8', 'replace'))
        if not parsed or not parsed[1]:
            raise ApiError(400, 'the preset file holds no filters')
        stem = posixpath.basename(api_path)
        return {'name': stem[:-4] if stem.lower().endswith('.txt') else stem, 'preamp': parsed[0], 'bands': parsed[1]}

    def link_eq_file(self, value):
        if value == '':
            self.settings['eq_preset_file'] = ''                # the bands stay
            return True
        if value.startswith(MUSIC_ROOT + '/'):
            value = value[len(MUSIC_ROOT):]                     # the file-system form the player's screen stores
        try:
            path = self.api_path(value)
            if len(MUSIC_ROOT + path) >= 256:
                return False
            self.eq = self.load_eq_file(path)
        except ApiError:
            return False
        self.settings['eq_preset_file'] = path
        return True

    def eq_source(self):
        if self.settings['eq_preset_file']:
            return 'file'
        return 'builtin' if self.eq['name'] in BUILTIN else 'custom'

    def eq_active(self):
        f = self.settings['eq_preset_file']
        if f:
            stem = posixpath.basename(f)
            return stem[:-4] if stem.lower().endswith('.txt') else stem
        return self.eq['name']

    def eq_info(self):
        return {'presets': self.presets(), 'builtin': list(BUILTIN), 'active': self.eq_active(),
                'source': self.eq_source(), 'enabled': self.settings['dsp.eq_enabled'] == 'on'}

    def eq_put(self, body):
        active, enabled, source = body.get('active'), body.get('enabled'), body.get('source')
        usage = 'expected {"active": "<preset name>" | "", "enabled": true | false}'
        if 'active' in body and (not isinstance(active, str) or isinstance(active, JsonNum)):
            raise ApiError(400, usage)
        if 'enabled' in body:
            enabled = nj_bool(enabled)
            if enabled is None:
                raise ApiError(400, usage)
        if 'active' not in body and 'enabled' not in body:
            raise ApiError(400, usage)
        if 'source' in body and source not in ('file', 'builtin'):
            raise ApiError(400, usage)
        if active == '' and enabled:
            raise ApiError(400, '"active": "" turns the equalizer off; send {"enabled": true} to turn it on')
        if 'source' in body and not active:
            raise ApiError(400, '"source" needs a preset name in "active"')
        on = self.settings['dsp.eq_enabled'] == 'on' if enabled is None else enabled
        if active:
            if not preset_name_valid(active):
                raise ApiError(400, 'invalid preset name: up to 47 bytes, no / \\ : * ? " < > |')
            path = EQ_DIR + '/' + active + '.txt'
            if source != 'builtin' and self.find(path) is not None:
                self.eq = self.load_eq_file(path)
                self.settings['eq_preset_file'] = path
            elif source != 'file' and active in BUILTIN:
                self.eq = builtin_eq(active)
                self.settings['eq_preset_file'] = ''
            else:
                raise ApiError(404, 'preset not found')
            on = True if enabled is None else enabled
        elif 'active' in body:
            on = False
        self.settings['dsp.eq_enabled'] = 'on' if on else 'off'
        info = self.eq_info()
        return {'ok': True, 'active': info['active'], 'source': info['source'], 'enabled': info['enabled']}

    def put_preset(self, name, text):
        if not preset_name_valid(name):
            raise ApiError(400, 'invalid preset name: up to 47 bytes, no / \\ : * ? " < > |')
        parsed = parse_autoeq(text)
        if not parsed or not parsed[1]:
            raise ApiError(400, 'no filters found: expected AutoEQ ParametricEQ.txt text')
        folder, fname = self.parent(EQ_DIR + '/' + name + '.txt', create=True)
        data = text.encode()
        old = folder['children'].get(fname)
        if old:
            self.forget(old)
        folder['children'][fname] = _file(len(data), data)
        self.stored += len(data)
        if self.settings['eq_preset_file'] == EQ_DIR + '/' + fname:
            self.eq = self.load_eq_file(EQ_DIR + '/' + fname)   # re-saving the active preset applies it
        return len(parsed[1])

    def delete_preset(self, name):
        if not preset_name_valid(name):
            raise ApiError(400, 'invalid preset name: up to 47 bytes, no / \\ : * ? " < > |')
        path = EQ_DIR + '/' + name + '.txt'
        node = self.find(path)
        if node is None or node['type'] != 'file':
            raise ApiError(404, 'preset not found')
        folder, fname = self.parent(path)
        self.forget(folder['children'].pop(fname))
        if self.settings['eq_preset_file'] == path:
            self.settings['eq_preset_file'] = ''                # the curve keeps playing: source "custom"

    # ---- system ----
    def system(self):
        up = time.monotonic() - self.boot
        return {'firmware': self.firmware, 'board': 'lite-devkitc', 'dac': 'PCM5102A', 'idf': 'v6.1',
                'free_internal': 52_000 + int(up * 37) % 4096, 'min_free_internal': 38_912,
                'free_psram': 3_140_000 - self.stored % 100_000, 'uptime_s': int(up),
                'project': 'esp32-music-player', 'built': 'Sep 30 2026 12:00:00',
                'elf_sha256': hashlib.sha256(self.firmware.encode()).hexdigest()[:16],
                'partition': 'ota_0', 'update_partition': 'ota_1', 'update_max_bytes': OTA_SLOT_BYTES}

    def go_down(self, seconds):
        self.down_until = time.monotonic() + seconds
        self.boot = self.down_until
        self.clock = (self.down_until, 0.0)
        self.state = 'paused'


# --------------------------------------------------------------------------- HTTP

class Handler(BaseHTTPRequestHandler):
    server_version = 'mock-player/0.2'
    protocol_version = 'HTTP/1.0'   # one request per connection, bodies are always read or drained
    timeout = 30                    # drop idle or stalled connections

    def log_message(self, fmt, *args):
        if self.server.verbose:
            sys.stderr.write('%s %s\n' % (self.log_date_time_string(), fmt % args))

    def do_GET(self):
        self.route('GET')

    def do_POST(self):
        self.route('POST')

    def do_PUT(self):
        self.route('PUT')

    def do_DELETE(self):
        self.route('DELETE')

    # ---- plumbing ----
    def send(self, status, body=b'', ctype='application/json; charset=utf-8', extra=None, cache='no-store'):
        if isinstance(body, (dict, list)):
            body = json.dumps(body, ensure_ascii=False).encode()
        elif isinstance(body, str):
            body = body.encode()
        self.send_response(status)
        self.send_header('Content-Type', ctype)
        self.send_header('Content-Length', str(len(body)))
        self.send_header('Cache-Control', cache)
        for k, v in (extra or {}).items():
            self.send_header(k, v)
        self.end_headers()
        if self.command != 'HEAD':
            self.wfile.write(body)

    def length(self, required=True):
        raw = self.headers.get('Content-Length')
        if raw is None:
            if required:
                raise ApiError(411, 'Content-Length is required')
            return 0
        try:
            n = int(raw)
        except ValueError:
            raise ApiError(400, 'bad Content-Length')
        if n < 0:
            raise ApiError(400, 'bad Content-Length')
        return n

    def body(self, limit):
        n = self.length(required=False)
        if n > limit:
            raise ApiError(413, 'request body is too large')
        data = self.rfile.read(n) if n else b''
        self._consumed = len(data)
        return data

    def json_body(self, limit=JSON_BODY_MAX):
        """One flat JSON object, numbers kept as JsonNum text (net_json.c nj_parse_flat)."""
        try:
            data = json.loads(self.body(limit).decode('utf-8') or '{}', parse_int=JsonNum, parse_float=JsonNum,
                              parse_constant=_no_constant)
        except (ValueError, UnicodeDecodeError):
            raise ApiError(400, 'body is not a JSON object')
        if not isinstance(data, dict):
            raise ApiError(400, 'body is not a JSON object')
        return data

    def drain(self):
        """Read an unread request body so the client sees our answer instead of a reset connection."""
        try:
            left = int(self.headers.get('Content-Length') or 0) - getattr(self, '_consumed', 0)
            while left > 0:
                chunk = self.rfile.read(min(65536, left))
                if not chunk:
                    break
                left -= len(chunk)
        except (OSError, ValueError):
            pass

    def stream_in(self, n, on_chunk):
        """Read n body bytes in 16 KB chunks at the configured speed. Raises ConnectionError on a short body."""
        self._consumed = 0
        t0, got = time.monotonic(), 0
        while got < n:
            chunk = self.rfile.read(min(16384, n - got))
            if not chunk:
                raise ConnectionError('client went away')
            got += len(chunk)
            self._consumed = got
            on_chunk(chunk, got)
            speed = self.server.player.speed
            if speed:
                ahead = got / speed - (time.monotonic() - t0)
                if ahead > 0:
                    time.sleep(ahead)

    # ---- routing ----
    def route(self, method):
        # esp_http_server runs one handler at a time; so does the mock unless --parallel. The lock is taken after the
        # headers are parsed, so idle pre-connected browser sockets do not stall the server.
        lock = self.server.serial_lock if self.server.serial else None
        if lock:
            lock.acquire()
        try:
            self.dispatch(method)
        finally:
            if lock:
                lock.release()

    def dispatch(self, method):
        self._consumed = 0
        url = urllib.parse.urlsplit(self.path)
        q = {k: v[0] for k, v in urllib.parse.parse_qs(url.query, keep_blank_values=True).items()}
        path = url.path.rstrip('/') if len(url.path) > 1 else url.path
        try:
            if not path.startswith('/api/'):
                if method != 'GET':
                    raise ApiError(405, 'method not allowed', {'Allow': 'GET'})
                return self.static(path)
            host = self.headers.get('Host', '')
            if not host_allowed(host):
                raise ApiError(403, 'unknown host name: open the player by its IP address or name.local')
            origin = self.headers.get('Origin')
            handler = ROUTES.get((method, path))
            if handler and method != 'GET' and origin is not None and not origin_allowed(origin, host):
                raise ApiError(403, 'cross-site request refused')
            p = self.server.player
            if time.monotonic() < p.down_until:
                raise ApiError(503, 'the player is restarting')
            if handler is None:
                allow = [m for m, r in ROUTES if r == path]
                if allow:
                    raise ApiError(405, 'method not allowed', {'Allow': ', '.join(allow)})
                raise ApiError(404, 'no such API endpoint')
            handler(self, q)
        except ApiError as e:
            self.drain()
            self.send(e.status, {'error': e.message}, extra=e.headers)
        except (ConnectionError, BrokenPipeError):
            pass

    def static(self, path):
        if path == '/favicon.ico':
            return self.send(404, b'', 'text/plain', cache='max-age=86400')
        if path == '/api':
            raise ApiError(404, 'no such API endpoint')
        name = STATIC.get(path, 'index.html')   # single-page app: unknown paths get index.html
        try:
            with open(os.path.join(self.server.www, name), 'rb') as f:
                data = f.read()
        except OSError:
            raise ApiError(500, 'cannot read ' + name)
        etag = '"%s"' % hashlib.sha256(data).hexdigest()[:16]
        extra = {'ETag': etag, 'X-Content-Type-Options': 'nosniff'}
        if etag in self.headers.get('If-None-Match', ''):
            self.send_response(304)
            for k, v in extra.items():
                self.send_header(k, v)
            self.send_header('Cache-Control', 'no-cache')
            self.end_headers()
            return None
        if 'gzip' in self.headers.get('Accept-Encoding', ''):   # the firmware always sends its embedded .gz
            data = gzip.compress(data, 9, mtime=0)
            extra['Content-Encoding'] = 'gzip'
        return self.send(200, data, MIME[os.path.splitext(name)[1]], extra, cache='no-cache')

    # ---- endpoints ----
    def api_status(self, q):
        with self.server.player.lock:
            self.send(200, self.server.player.status())

    def api_player(self, q):
        body = self.json_body()
        with self.server.player.lock:
            self.server.player.command(body)
        self.send(200, {'ok': True})

    def api_time(self, q):
        body = self.json_body()
        v = body.get('unix')
        m = re.fullmatch(r'[ \t]*(\d+)(?:\.(\d+))?[ \t]*', v) if isinstance(v, str) else None
        if not m or not TIME_MIN <= int(m.group(1)) < TIME_MAX:
            raise ApiError(400, 'expected {"unix": seconds since 1970 (UTC), year 2024..2099}')
        unix = int(m.group(1)) + float('0.' + (m.group(2) or '0')[:6])
        with self.server.player.lock:
            changed = self.server.player.set_time(unix)
        self.send(200, {'ok': True, 'set': changed})

    def api_settings_get(self, q):
        with self.server.player.lock:
            self.send(200, self.server.player.get_settings())

    def api_settings_put(self, q):
        body = self.json_body(SETTINGS_BODY_MAX)
        with self.server.player.lock:
            rejected = self.server.player.put_settings(body)
        self.send(200, {'ok': True, 'rejected': rejected})

    def api_files(self, q):
        path = q.get('path', '/')
        p = self.server.player
        with p.lock:
            node = p.node(path, 'dir')
            items = sorted(node['children'].items(), key=lambda kv: (kv[1]['type'] != 'dir', kv[0].casefold()))
            entries = [{'name': n, 'type': 'dir'} if c['type'] == 'dir' else {'name': n, 'type': 'file', 'size': c['size']}
                       for n, c in items]
            self.send(200, {'path': p.api_path(path), 'entries': entries})

    def api_files_delete(self, q):
        p = self.server.player
        path = q.get('path')
        with p.lock:
            p.check_protected(path)
            node = p.node(path)
            p.check_busy(path)
            if node['type'] == 'dir' and node['children'] and not re.fullmatch(r'(?i)1|true|yes|on',
                                                                               q.get('recursive', '')):
                raise ApiError(409, 'folder is not empty')
            folder, name = p.parent(path)
            p.forget(node)
            del folder['children'][name]
        self.send(200, {'ok': True})

    def api_mkdir(self, q):
        p = self.server.player
        path = q.get('path')
        with p.lock:
            if not all(name_valid(s) for s in p.split(path)):
                raise ApiError(400, 'invalid folder name')
            p.check_protected(path)
            node = p.find(path)
            if node is not None:
                if node['type'] == 'dir':
                    return self.send(200, {'ok': True})          # already there
                raise ApiError(409, 'a file with this name already exists')
            folder, name = p.parent(path, create=True)
            folder['children'][name] = _dir()
        self.send(200, {'ok': True})

    def api_rename(self, q):
        p = self.server.player
        src, dst = q.get('from'), q.get('to')
        with p.lock:
            if src is None or dst is None:
                raise ApiError(400, 'missing parameter "%s"' % ('from' if src is None else 'to'))
            if not all(name_valid(s) for s in p.split(dst)):
                raise ApiError(400, 'invalid new name')
            p.check_protected(src, dst)
            node = p.find(src)
            if node is None:
                raise ApiError(404, 'source not found')
            s_parts, d_parts = p.split(src), p.split(dst)
            if s_parts == d_parts:
                return self.send(200, {'ok': True})
            if node['type'] == 'dir' and d_parts[:len(s_parts)] == s_parts:
                raise ApiError(400, 'a folder cannot be moved into itself')
            if p.find(dst) is not None:
                raise ApiError(409, 'target already exists')
            dst_dir, dname = p.parent(dst)
            p.check_busy(src)
            src_dir, sname = p.parent(src)
            dst_dir['children'][dname] = src_dir['children'].pop(sname)
        self.send(200, {'ok': True})

    def api_download(self, q):
        p = self.server.player
        with p.lock:
            node = p.node(q.get('path'), 'file')
            name = p.split(q['path'])[-1]
            data, size = node['data'], node['size']
        self.send_response(200)
        self.send_header('Content-Type', 'application/octet-stream')
        self.send_header('Content-Length', str(size))
        self.send_header('Cache-Control', 'no-store')
        self.send_header('Content-Disposition', "attachment; filename=\"%s\"; filename*=UTF-8''%s" % (
            re.sub(r'[^\x20-\x7e]|"', '_', name), urllib.parse.quote(name)))
        self.end_headers()
        if data is not None:
            self.wfile.write(data)
            return
        filler, left = b'MOCK-AUDIO-' * 6000, size   # a modelled file without content: filler of the right size
        while left > 0:
            chunk = filler[:min(len(filler), left)]
            self.wfile.write(chunk)
            left -= len(chunk)

    def api_upload(self, q):
        p = self.server.player
        path = q.get('path')
        with p.lock:
            if not p.split(path) or not all(name_valid(s) for s in p.split(path)):
                raise ApiError(400, 'invalid file name')
            p.check_protected(path)
            n = self.length()
            if n + 256 * 1024 > p.free():
                raise ApiError(507, 'the card is full')
            old = p.find(path)
            if old is not None and old['type'] == 'dir':
                raise ApiError(409, 'target is a folder')
            if old is not None:
                p.check_busy(path)
            folder, name = p.parent(path, create=True)
            part = folder['children'][name + '.part'] = _file(0)
        keep = p.stored + n <= STORE_LIMIT
        buf = bytearray() if keep else None

        def on_chunk(chunk, got):
            if keep:
                buf.extend(chunk)
            part['size'] = got
        try:
            self.stream_in(n, on_chunk)
        except ConnectionError:
            with p.lock:   # like the firmware: a broken upload never leaves a half file
                folder['children'].pop(name + '.part', None)
            raise
        with p.lock:
            folder['children'].pop(name + '.part', None)
            old = folder['children'].get(name)
            if old:
                p.forget(old)
            folder['children'][name] = _file(n, bytes(buf) if keep else None)
            if keep:
                p.stored += n
        self.send(200, {'ok': True, 'size': n, 'path': p.api_path(path)})

    def api_rescan(self, q):
        body = self.json_body()
        full = nj_bool(body['full']) if 'full' in body else False
        if full is None:
            raise ApiError(400, 'expected {"full": true|false}')
        with self.server.player.lock:
            self.server.player.rescan(full)
        self.send(200, {'ok': True})

    def api_eq(self, q):
        p = self.server.player
        with p.lock:
            self.send(200, p.eq_info())

    def api_eq_put(self, q):
        body = self.json_body()
        p = self.server.player
        with p.lock:
            self.send(200, p.eq_put(body))

    def api_eq_preset_get(self, q):
        p = self.server.player
        name = q.get('name')
        if name is None:
            raise ApiError(400, 'missing parameter "name"')
        if not preset_name_valid(name):
            raise ApiError(400, 'invalid preset name: up to 47 bytes, no / \\ : * ? " < > |')
        with p.lock:
            node = p.find(EQ_DIR + '/' + name + '.txt')
            if node is None or node['type'] != 'file':
                raise ApiError(404, 'preset not found')
            data = node['data'] or b''
        self.send(200, data, 'text/plain; charset=utf-8')

    def api_eq_preset_put(self, q):
        p = self.server.player
        name = q.get('name')
        if name is None:
            raise ApiError(400, 'missing parameter "name"')
        raw = self.body(EQ_FILE_MAX)
        try:
            text = raw.decode('utf-8')
        except UnicodeDecodeError:
            raise ApiError(400, 'the preset must be UTF-8 text')
        if '\x00' in text:
            raise ApiError(400, 'the preset must be UTF-8 text')
        with p.lock:
            bands = p.put_preset(name, text)
        self.send(200, {'ok': True, 'bands': bands})

    def api_eq_preset_delete(self, q):
        p = self.server.player
        name = q.get('name')
        if name is None:
            raise ApiError(400, 'missing parameter "name"')
        with p.lock:
            p.delete_preset(name)
        self.send(200, {'ok': True})

    def api_scrobbles(self, q):
        p = self.server.player
        with p.lock:
            p.advance()
            text = '#AUDIOSCROBBLER/1.1\n#TZ/UTC\n#CLIENT/esp32-music-player %s\n' % p.firmware
            text += ''.join(line + '\n' for line in p.scrobbles)
        self.send(200, text, 'text/plain; charset=utf-8')

    def api_scrobbles_delete(self, q):
        with self.server.player.lock:
            self.server.player.scrobbles = []
        self.send(200, {'ok': True})

    def api_system(self, q):
        with self.server.player.lock:
            self.send(200, self.server.player.system())

    def api_ota(self, q):
        p = self.server.player
        n = self.length()
        if n > OTA_SLOT_BYTES:
            raise ApiError(413, 'the image is larger than the update partition')
        first = bytearray()

        def on_chunk(chunk, got):
            if not first:
                first.extend(chunk[:1])
        self.stream_in(n, on_chunk)
        if not first or first[0] != 0xE9:
            raise ApiError(400, 'not an ESP32 firmware image')
        with p.lock:
            if not p.ota_rollback:   # --ota-rollback simulates an image that fails its self-test
                major, minor, patch = (int(x) for x in p.firmware.split('.'))
                version = '%d.%d.%d' % (major, minor, patch + 1)
            else:
                version = p.firmware
            self.send(200, {'ok': True, 'version': version})
            if not p.ota_rollback:
                p.firmware = version
            p.go_down(p.reboot_s + 2)

    def api_reboot(self, q):
        self.body(JSON_BODY_MAX)
        with self.server.player.lock:
            self.send(200, {'ok': True})
            self.server.player.go_down(self.server.player.reboot_s)


ROUTES = {
    ('GET', '/api/status'): Handler.api_status,
    ('POST', '/api/player'): Handler.api_player,
    ('POST', '/api/time'): Handler.api_time,
    ('GET', '/api/settings'): Handler.api_settings_get,
    ('PUT', '/api/settings'): Handler.api_settings_put,
    ('GET', '/api/files'): Handler.api_files,
    ('DELETE', '/api/files'): Handler.api_files_delete,
    ('POST', '/api/upload'): Handler.api_upload,
    ('POST', '/api/mkdir'): Handler.api_mkdir,
    ('POST', '/api/rename'): Handler.api_rename,
    ('GET', '/api/download'): Handler.api_download,
    ('POST', '/api/library/rescan'): Handler.api_rescan,
    ('GET', '/api/eq'): Handler.api_eq,
    ('PUT', '/api/eq'): Handler.api_eq_put,
    ('GET', '/api/eq/preset'): Handler.api_eq_preset_get,
    ('PUT', '/api/eq/preset'): Handler.api_eq_preset_put,
    ('DELETE', '/api/eq/preset'): Handler.api_eq_preset_delete,
    ('GET', '/api/scrobbles'): Handler.api_scrobbles,
    ('DELETE', '/api/scrobbles'): Handler.api_scrobbles_delete,
    ('GET', '/api/system'): Handler.api_system,
    ('POST', '/api/ota'): Handler.api_ota,
    ('POST', '/api/reboot'): Handler.api_reboot,
}


class Server(ThreadingHTTPServer):
    daemon_threads = True
    allow_reuse_address = True
    request_queue_size = 64   # browsers open several sockets at once; the default backlog of 5 refuses some

    def handle_error(self, request, client_address):
        if isinstance(sys.exc_info()[1], (ConnectionError, TimeoutError)):
            return   # a browser closed an idle pre-connected socket
        super().handle_error(request, client_address)

    def __init__(self, addr, www, speed_kbs=300, serial=True, verbose=False, reboot_s=4.0):
        super().__init__(addr, Handler)
        self.www = www
        self.serial = serial
        self.serial_lock = threading.Lock()
        self.verbose = verbose
        self.player = Player(speed_kbs, reboot_s)


# --------------------------------------------------------------------------- self-test

STATUS_FIELDS = {
    'player': {'state', 'title', 'artist', 'album', 'year', 'track_no', 'path', 'position_ms', 'duration_ms',
               'volume_db', 'volume_max_db', 'codec', 'sample_rate', 'bits', 'bitrate_kbps', 'bitperfect', 'out_rate',
               'out_bits', 'dsp_flags', 'output', 'output_detail', 'queue_index', 'queue_length', 'shuffle', 'repeat',
               'sleep_left_s', 'underruns'},
    'battery': {'present', 'percent', 'charging', 'usb_power', 'volts', 'hours_left_estimate'},
    'storage': {'mounted', 'total_bytes', 'free_bytes', 'fs_type'},
    'wifi': {'state', 'ssid', 'address', 'clients'},
    'library': {'scanning', 'files_seen', 'files_total', 'tracks'},
}


def selftest(www):
    srv = Server(('127.0.0.1', 0), www, speed_kbs=0, serial=False, reboot_s=0.4)
    port = srv.server_address[1]
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    checks = {'n': 0}

    def req(method, path, body=None, headers=None, query=None, raw=False):
        if query:
            path += '?' + urllib.parse.urlencode(query)
        conn = http.client.HTTPConnection('127.0.0.1', port, timeout=10)
        hdrs = dict(headers or {})
        if isinstance(body, (dict, list)):
            body = json.dumps(body).encode()
            hdrs.setdefault('Content-Type', 'application/json')
        conn.request(method, path, body=body, headers=hdrs)
        r = conn.getresponse()
        data = r.read()
        conn.close()
        if raw:
            return r.status, data, r
        try:
            return r.status, json.loads(data.decode() or 'null')
        except ValueError:
            return r.status, data.decode(errors='replace')

    def check(cond, what):
        checks['n'] += 1
        if not cond:
            raise AssertionError(what)

    # static files: gzip, ETag, the single-page fallback, favicon, size budget
    raw_total = 0
    for name in ('index.html', 'app.js', 'style.css'):
        with open(os.path.join(www, name), 'rb') as f:
            raw_total += len(f.read())
    check(raw_total < WWW_RAW_LIMIT, 'www files are %d bytes, the budget is %d' % (raw_total, WWW_RAW_LIMIT))
    for path, needle in (('/', b'<title>'), ('/app.js', b"'use strict'"), ('/style.css', b':root'),
                         ('/files/deep/link', b'<title>')):
        st, data, r = req('GET', path, headers={'Accept-Encoding': 'gzip'}, raw=True)
        check(st == 200 and r.getheader('Content-Encoding') == 'gzip' and needle in gzip.decompress(data),
              'static ' + path)
        check(r.getheader('Cache-Control') == 'no-cache' and r.getheader('ETag'), 'static cache headers ' + path)
    st, data, r = req('GET', '/app.js', raw=True)
    check(st == 200 and data.startswith(b'//') and not r.getheader('Content-Encoding'), 'plain without gzip')
    etag = r.getheader('ETag')
    check(req('GET', '/app.js', headers={'If-None-Match': etag}, raw=True)[0] == 304, 'ETag revalidation 304')
    check(req('GET', '/favicon.ico', raw=True)[0] == 404, 'favicon 404')
    check(req('GET', '/api')[0] == 404, '/api is not the page')
    check(req('POST', '/index.html')[0] == 405, 'POST on a page 405')
    st, _, r = req('GET', '/api/nope', raw=True)
    check(st == 404 and r.getheader('Cache-Control') == 'no-store', 'unknown endpoint 404, no-store')
    st, _, r = req('POST', '/api/status', raw=True)
    check(st == 405 and r.getheader('Allow') == 'GET', 'wrong method 405 with Allow')
    check(req('GET', '/api/status', headers={'Host': 'evil.example.com'})[0] == 403, 'foreign Host refused')
    check(req('GET', '/api/status', headers={'Host': 'player.local'})[0] == 200, 'player.local accepted')
    check(req('POST', '/api/player', {'cmd': 'play'}, {'Origin': 'http://evil.example.com'})[0] == 403, 'CSRF refused')
    check(req('POST', '/api/player', {'cmd': 'play'}, {'Origin': 'http://127.0.0.1:%d' % port})[0] == 200,
          'same-origin POST accepted')

    # status: every documented field, lower-case codec
    st, s, r = req('GET', '/api/status', raw=True)
    s = json.loads(s)
    check(st == 200 and r.getheader('Cache-Control') == 'no-store', 'status no-store')
    check(set(s) == set(STATUS_FIELDS) | {'version'}, 'status keys %r' % sorted(s))
    for part, fields in STATUS_FIELDS.items():
        check(set(s[part]) == fields, '%s fields: %r' % (part, sorted(set(s[part]) ^ fields)))
    check(s['player']['codec'] == 'flac' and s['player']['repeat'] in ('off', 'all', 'one'), 'codec lower case')
    check(s['wifi']['state'] == 'ap' and isinstance(s['library']['tracks'], int), 'wifi state, tracks')

    # player commands
    for cmd in ('pause', 'play', 'toggle', 'toggle', 'next', 'prev', 'stop', 'play'):
        check(req('POST', '/api/player', {'cmd': cmd}) == (200, {'ok': True}), 'cmd ' + cmd)
    check(req('POST', '/api/player', {'cmd': 'volume', 'value': -33})[0] == 200, 'volume')
    check(req('GET', '/api/status')[1]['player']['volume_db'] == -33, 'volume applied')
    check(req('POST', '/api/player', {'cmd': 'volume', 'value': 5})[0] == 200, 'volume above limit')
    check(req('GET', '/api/status')[1]['player']['volume_db'] == -6, 'volume clamped to the limit')
    check(req('POST', '/api/player', {'cmd': 'volume_step', 'value': -4})[0] == 200, 'volume_step')
    check(req('GET', '/api/status')[1]['player']['volume_db'] == -10, 'volume_step applied')
    check(req('POST', '/api/player', {'cmd': 'seek', 'value': '30000'})[0] == 200, 'seek with a numeric string')
    check(abs(req('GET', '/api/status')[1]['player']['position_ms'] - 30000) < 1500, 'seek applied')
    check(req('POST', '/api/player', {'cmd': 'shuffle', 'value': 1})[0] == 200, 'shuffle 1')
    check(req('GET', '/api/status')[1]['player']['shuffle'] is True, 'shuffle on')
    check(req('POST', '/api/player', {'cmd': 'shuffle', 'value': 0})[0] == 200, 'shuffle 0')
    check(req('GET', '/api/status')[1]['player']['shuffle'] is False, 'shuffle off')
    for value, name in ((2, 'one'), (0, 'off'), (1, 'all'), ('one', 'one'), ('0', 'off')):
        check(req('POST', '/api/player', {'cmd': 'repeat', 'value': value})[0] == 200, 'repeat %r' % (value,))
        check(req('GET', '/api/status')[1]['player']['repeat'] == name, 'repeat %r -> %s' % (value, name))
    check(req('POST', '/api/player', {'cmd': 'repeat', 'value': 3})[0] == 400, 'repeat 3 refused')
    check(req('POST', '/api/player', {'cmd': 'shuffle', 'value': 'maybe'})[0] == 400, 'shuffle "maybe" refused')
    check(req('POST', '/api/player', {'cmd': 'jump', 'value': 2})[0] == 200, 'jump')
    check(req('GET', '/api/status')[1]['player']['queue_index'] == 2, 'jump applied')
    check(req('POST', '/api/player', {'cmd': 'jump', 'value': 999})[0] == 400, 'jump out of the queue 400')
    check(req('POST', '/api/player', {'cmd': 'volume'})[0] == 400, 'volume without value 400')
    check(req('POST', '/api/player', {'cmd': 'dance'})[0] == 400, 'unknown cmd 400')
    check(req('POST', '/api/player', {'value': 1})[0] == 400, 'missing cmd 400')
    check(req('POST', '/api/player', b'{bad', {'Content-Type': 'application/json'})[0] == 400, 'bad JSON 400')
    check(req('POST', '/api/player', b'{"cmd": "' + b'x' * 2000 + b'"}')[0] == 413, 'body limit 413')

    # clock
    now = int(time.time())
    check(req('POST', '/api/time', {'unix': now}) == (200, {'ok': True, 'set': True}), 'time set from 1970')
    check(req('POST', '/api/time', {'unix': now + 3}) == (200, {'ok': True, 'set': False}), 'time within 5 s kept')
    check(req('POST', '/api/time', {'unix': now + 60.5}) == (200, {'ok': True, 'set': True}), 'time off by 60 s set')
    for bad in (-5, 1_600_000_000, 5_000_000_000, 'soon', '1.7e9', True, None):
        check(req('POST', '/api/time', {'unix': bad})[0] == 400, 'time %r refused' % (bad,))
    check(req('POST', '/api/time', {})[0] == 400, 'time without unix refused')

    # settings: every key, firmware text forms, clamping, validation
    st, s = req('GET', '/api/settings')
    check(st == 200 and all(isinstance(v, str) for v in s.values()), 'settings are strings')
    check(list(s) == [row[0] for row in SETTINGS_TABLE], 'settings keys in settings_key_at() order')
    check(s['wifi_pass'] == '' and s['device_name'] == 'player', 'wifi_pass is write-only')
    check(s['gapless'] == 'on' and s['volume_max_db'] == '-6.0' and s['dsp.eq.band1'].startswith('ON LSC Fc 105 Hz'),
          'firmware formats: %r %r %r' % (s['gapless'], s['volume_max_db'], s['dsp.eq.band1']))
    st, r = req('PUT', '/api/settings', {'brightness': '55', 'theme': 'LIGHT', 'no.such.key': '1', 'auto_off_min': 999,
                                         'gapless': False, 'volume_max_db': '-10 dB', 'version': '2', 'lang': [1],
                                         'screen_timeout_s': '1.5', 'device_name': 'bad name!', 'wifi_pass': '',
                                         'dsp.crossfeed_level_db': '5,5', 'repeat': '2', 'dsp.out_bits': 20})
    check(st == 200 and sorted(r['rejected']) == ['device_name', 'dsp.out_bits', 'lang', 'no.such.key',
                                                  'screen_timeout_s', 'version'], 'settings PUT rejects: %r' % r)
    s = req('GET', '/api/settings')[1]
    check(s['brightness'] == '55' and s['theme'] == 'light' and s['auto_off_min'] == '600' and s['gapless'] == 'off'
          and s['volume_max_db'] == '-10.0' and s['dsp.crossfeed_level_db'] == '5.5' and s['repeat'] == 'one',
          'settings applied and clamped: %r' % {k: s[k] for k in ('brightness', 'auto_off_min', 'volume_max_db')})
    check(req('PUT', '/api/settings', {'wifi_pass': 'short'})[1]['rejected'] == ['wifi_pass'], 'WPA2 length rule')
    check(req('PUT', '/api/settings', {'wifi_pass': 'long enough pass'})[1]['rejected'] == [], 'wifi_pass stored')
    check(req('GET', '/api/settings')[1]['wifi_pass'] == '', 'wifi_pass still write-only')
    check(req('PUT', '/api/settings', {'bt_last_device': 'AA-BB-CC-DD-EE-FF'})[1]['rejected'] == [], 'MAC accepted')
    check(req('GET', '/api/settings')[1]['bt_last_device'] == 'aa:bb:cc:dd:ee:ff', 'MAC normalized')
    check(req('PUT', '/api/settings', {'dsp.eq.band12': 'ON PK Fc 1 kHz'})[1]['rejected'] == ['dsp.eq.band12'],
          'no band 12')
    check(req('PUT', '/api/settings', b'[1]')[0] == 400, 'settings body must be an object')

    # files
    st, r = req('GET', '/api/files', query={'path': '/'})
    check(st == 200 and r['path'] == '/' and {'Music', 'Audiobooks', '.player'} <= {e['name'] for e in r['entries']},
          'root listing')
    check(req('GET', '/api/files')[1]['path'] == '/', 'listing without path is the root')
    st, r = req('GET', '/api/files', query={'path': '/Music/Кино/Группа крови'})
    check(st == 200 and any(e['type'] == 'file' and e['size'] > 0 for e in r['entries']), 'unicode path listing')
    check(req('GET', '/api/files', query={'path': '/Nope'})[0] == 404, 'missing folder 404')
    check(req('GET', '/api/files', query={'path': '/Music/../..'})[0] == 400, '.. rejected')
    check(req('POST', '/api/mkdir', query={'path': '/Test'}) == (200, {'ok': True}), 'mkdir')
    check(req('POST', '/api/mkdir', query={'path': '/Test'}) == (200, {'ok': True}), 'mkdir of an existing folder')
    check(req('POST', '/api/mkdir', query={'path': '/Test/a:b'})[0] == 400, 'mkdir with a reserved character')
    payload = bytes(range(256)) * 300
    st, r = req('POST', '/api/upload', payload, query={'path': '/Test/Альбом/01 трек.flac'})
    check(st == 200 and r == {'ok': True, 'size': len(payload), 'path': '/Test/Альбом/01 трек.flac'},
          'upload with parent folders: %r' % (r,))
    st, data, resp = req('GET', '/api/download', query={'path': '/Test/Альбом/01 трек.flac'}, raw=True)
    check(st == 200 and data == payload and 'attachment' in resp.getheader('Content-Disposition'), 'download')
    check(req('GET', '/api/download', query={'path': '/Test'})[0] == 409, 'download of a folder 409')
    conn = http.client.HTTPConnection('127.0.0.1', port, timeout=10)
    conn.putrequest('POST', '/api/upload?path=/Test/x.bin')
    conn.endheaders()
    check(conn.getresponse().status == 411, 'upload without Content-Length 411')
    conn.close()
    check(req('POST', '/api/rename', query={'from': '/Test/Альбом/01 трек.flac', 'to': '/Test/Альбом/02.flac'})[0] == 200,
          'rename')
    check(req('POST', '/api/rename', query={'from': '/Test/Альбом/missing', 'to': '/Test/y'})[0] == 404, 'rename 404')
    req('POST', '/api/upload', b'x', query={'path': '/Test/Альбом/03.flac'})
    check(req('POST', '/api/rename', query={'from': '/Test/Альбом/02.flac', 'to': '/Test/Альбом/03.flac'})[0] == 409,
          'rename onto existing 409')
    check(req('POST', '/api/rename', query={'from': '/Test', 'to': '/Test/Альбом/inner'})[0] == 400, 'folder into itself')
    check(req('DELETE', '/api/files', query={'path': '/Test/Альбом/03.flac'})[0] == 200, 'delete file')
    check(req('DELETE', '/api/files', query={'path': '/Test'})[0] == 409, 'non-empty folder needs recursive')
    check(req('DELETE', '/api/files', query={'path': '/Test', 'recursive': '1'})[0] == 200, 'recursive delete')
    check('Test' not in {e['name'] for e in req('GET', '/api/files', query={'path': '/'})[1]['entries']}, 'deleted')
    for path in ('/', '/.player', '/.player/db', '/.player/db/library.idx'):
        check(req('DELETE', '/api/files', query={'path': path, 'recursive': '1'})[0] == 403, path + ' is protected')
    playing = req('GET', '/api/status')[1]['player']['path']
    check(req('DELETE', '/api/files', query={'path': playing})[0] == 409, 'the playing file cannot be deleted')

    # slow uploads like the ESP32
    srv.player.speed = 300 * 1024
    t0 = time.monotonic()
    req('POST', '/api/upload', b'\0' * 150_000, query={'path': '/slow.bin'})
    elapsed = time.monotonic() - t0
    srv.player.speed = 0
    check(0.4 < elapsed < 3, 'upload throttled to ~300 KB/s (%.2f s for 150 KB)' % elapsed)

    # library scan
    check(req('POST', '/api/library/rescan', {'full': False}) == (200, {'ok': True}), 'rescan')
    lib = req('GET', '/api/status')[1]['library']
    check(lib['scanning'] is True and lib['files_total'] == 0, 'scan started, total not known yet')
    srv.player.scan['t0'] -= 1
    lib = req('GET', '/api/status')[1]['library']
    check(lib['scanning'] is True and lib['files_total'] > lib['files_seen'] > 0, 'scan progress: %r' % lib)
    srv.player.scan['t0'] -= 3600
    lib = req('GET', '/api/status')[1]['library']
    check(lib['scanning'] is False and lib['files_seen'] == lib['files_total'] == lib['tracks'], 'scan done: %r' % lib)
    check(req('POST', '/api/library/rescan', {'full': 'sometimes'})[0] == 400, 'rescan with a bad flag')

    # equalizer: presets, activation, on/off
    st, eq = req('GET', '/api/eq')
    check(st == 200 and eq == {'presets': sorted(PRESETS, key=str.casefold), 'builtin': list(BUILTIN),
                               'active': 'Sennheiser HD 600', 'source': 'file', 'enabled': True}, 'eq list: %r' % eq)
    st, text = req('GET', '/api/eq/preset', query={'name': 'Moondrop Aria'})
    check(st == 200 and text.startswith('Preamp:') and 'Filter 1: ON' in text, 'eq preset text')
    check(req('PUT', '/api/eq', {'active': ''}) == (200, {'ok': True, 'active': 'Sennheiser HD 600', 'source': 'file',
                                                           'enabled': False}), 'eq off keeps the selection')
    check(req('GET', '/api/eq')[1]['active'] == 'Sennheiser HD 600', 'active reported while off')
    check(req('GET', '/api/settings')[1]['dsp.eq_enabled'] == 'off', 'eq off in the settings')
    check(req('PUT', '/api/eq', {'enabled': True})[1]['enabled'] is True, 'eq back on')
    r = req('PUT', '/api/eq', {'active': 'Moondrop Aria'})
    check(r == (200, {'ok': True, 'active': 'Moondrop Aria', 'source': 'file', 'enabled': True}), 'eq use a file')
    s = req('GET', '/api/settings')[1]
    check(s['eq_preset_file'] == EQ_DIR + '/Moondrop Aria.txt' and s['dsp.eq.name'] == 'Moondrop Aria'
          and s['dsp.eq.band7'] and not s['dsp.eq.band8'], 'file preset loaded into the settings')
    r = req('PUT', '/api/eq', {'active': 'Bass', 'enabled': False})
    check(r == (200, {'ok': True, 'active': 'Bass', 'source': 'builtin', 'enabled': False}), 'eq select a built-in')
    check(req('GET', '/api/settings')[1]['eq_preset_file'] == '', 'built-in preset clears the file link')
    check(req('PUT', '/api/eq', {'active': 'Moondrop Aria', 'source': 'builtin'})[0] == 404, 'source restricts')
    check(req('PUT', '/api/eq', {'active': 'Nope'})[0] == 404, 'eq unknown preset 404')
    check(req('PUT', '/api/eq', {'active': 'a/b'})[0] == 400, 'eq bad name 400')
    check(req('PUT', '/api/eq', {'active': '', 'enabled': True})[0] == 400, 'eq contradiction 400')
    check(req('PUT', '/api/eq', {})[0] == 400, 'eq empty body 400')
    check(req('PUT', '/api/eq', {'active': 5})[0] == 400, 'eq active must be a string')
    many = 'Preamp: -3 dB\n' + ''.join('Filter %d: ON PK Fc %d Hz Gain 1.0 dB Q 1.0\n' % (i, 100 * i) for i in range(1, 13))
    st, r = req('PUT', '/api/eq/preset', many.encode(), {'Content-Type': 'text/plain'}, {'name': 'Мои наушники'})
    check(st == 200 and r == {'ok': True, 'bands': 10}, 'eq preset saved, bands capped at 10: %r' % (r,))
    check(req('PUT', '/api/eq/preset', b'hello', query={'name': 'Bad'})[0] == 400, 'eq text without filters 400')
    check(req('PUT', '/api/eq/preset', many.encode(), query={'name': 'a/b'})[0] == 400, 'eq bad name 400')
    check(req('PUT', '/api/settings', {'eq_preset_file': EQ_DIR + '/Мои наушники.txt'})[1]['rejected'] == [],
          'eq_preset_file through the settings')
    check(req('PUT', '/api/settings', {'eq_preset_file': EQ_DIR + '/missing.txt'})[1]['rejected'] == ['eq_preset_file'],
          'eq_preset_file must exist')
    check(req('GET', '/api/eq')[1]['active'] == 'Мои наушники', 'eq active follows the setting')
    check(req('DELETE', '/api/eq/preset', query={'name': 'Мои наушники'})[0] == 200, 'eq delete')
    check(req('GET', '/api/eq/preset', query={'name': 'Мои наушники'})[0] == 404, 'eq deleted')
    eq = req('GET', '/api/eq')[1]
    check(eq['active'] == 'Мои наушники' and eq['source'] == 'custom', 'deleted active preset keeps playing: %r' % eq)

    # scrobbles
    st, text = req('GET', '/api/scrobbles')
    check(st == 200 and text.startswith('#AUDIOSCROBBLER/1.1') and text.count('\t') >= 7 * 13, 'scrobbles text')
    check(req('DELETE', '/api/scrobbles') == (200, {'ok': True}), 'scrobbles clear')
    check(req('GET', '/api/scrobbles')[1].count('\n') == 3, 'only the header after clear')

    # system, OTA, reboot
    st, s = req('GET', '/api/system')
    check(st == 200 and {'firmware', 'board', 'dac', 'idf', 'free_internal', 'min_free_internal', 'free_psram',
                         'uptime_s', 'project', 'built', 'elf_sha256', 'partition', 'update_partition',
                         'update_max_bytes'} == set(s), 'system keys')
    check(req('POST', '/api/ota', b'\x00' * 4096)[0] == 400, 'OTA rejects a non-ESP32 image')
    check(req('POST', '/api/ota', b'\xE9' + b'\0' * (OTA_SLOT_BYTES + 1))[0] == 413, 'OTA rejects an oversized image')
    check(req('POST', '/api/ota', b'\xE9' + b'\x05' * 300_000) == (200, {'ok': True, 'version': '0.1.1'}), 'OTA accepted')
    check(req('GET', '/api/status')[0] == 503, 'API down while rebooting')
    time.sleep(2.6)
    st, s = req('GET', '/api/system')
    check(st == 200 and s['firmware'] == '0.1.1' and s['uptime_s'] < 5, 'back with the new firmware: %r' % s)
    check(req('POST', '/api/time', {'unix': now})[1]['set'] is True, 'the clock restarts at 1970 after a reboot')
    check(req('POST', '/api/reboot') == (200, {'ok': True}), 'reboot')
    check(req('GET', '/api/system')[0] == 503, 'down after reboot')
    time.sleep(0.6)
    check(req('GET', '/api/system')[0] == 200, 'back after reboot')

    srv.shutdown()
    return checks['n']


# --------------------------------------------------------------------------- EQ preview math of app.js

def rbj(kind, f0, gain_db, q, fs):
    """Audio EQ Cookbook (R. Bristow-Johnson) biquad, written independently of app.js. Returns (b, a)."""
    amp = 10 ** (gain_db / 40)
    w0 = 2 * math.pi * f0 / fs
    cw, alpha = math.cos(w0), math.sin(w0) / (2 * q)
    root = 2 * math.sqrt(amp) * alpha
    if kind == 'PK':
        return [1 + alpha * amp, -2 * cw, 1 - alpha * amp], [1 + alpha / amp, -2 * cw, 1 - alpha / amp]
    if kind == 'LS':
        return ([amp * ((amp + 1) - (amp - 1) * cw + root), 2 * amp * ((amp - 1) - (amp + 1) * cw),
                 amp * ((amp + 1) - (amp - 1) * cw - root)],
                [(amp + 1) + (amp - 1) * cw + root, -2 * ((amp - 1) + (amp + 1) * cw), (amp + 1) + (amp - 1) * cw - root])
    if kind == 'HS':
        return ([amp * ((amp + 1) + (amp - 1) * cw + root), -2 * amp * ((amp - 1) + (amp + 1) * cw),
                 amp * ((amp + 1) + (amp - 1) * cw - root)],
                [(amp + 1) - (amp - 1) * cw + root, 2 * ((amp - 1) - (amp + 1) * cw), (amp + 1) - (amp - 1) * cw - root])
    if kind == 'LP':
        return [(1 - cw) / 2, 1 - cw, (1 - cw) / 2], [1 + alpha, -2 * cw, 1 - alpha]
    return [(1 + cw) / 2, -(1 + cw), (1 + cw) / 2], [1 + alpha, -2 * cw, 1 - alpha]   # HP


def response_db(b, a, f, fs):
    z = cmath.exp(-2j * math.pi * f / fs)   # evaluate H(z) directly as complex numbers
    return 20 * math.log10(abs((b[0] + b[1] * z + b[2] * z * z) / (a[0] + a[1] * z + a[2] * z * z)))


EQ_CASES = [('PK', 1000, 6.0, 1.0), ('PK', 105, -4.5, 0.7), ('PK', 9500, 3.2, 4.1), ('LS', 105, 5.8, 0.7),
            ('LS', 250, -3.0, 0.5), ('HS', 10000, -2.4, 0.7), ('HS', 4000, 6.0, 0.9), ('LP', 5000, 0.0, math.sqrt(0.5)),
            ('LP', 12000, 0.0, 2.0), ('HP', 60, 0.0, math.sqrt(0.5)), ('HP', 300, 0.0, 0.5)]
EQ_FREQS = [1, 20, 31.5, 60, 105, 250, 1000, 2900, 4000, 5000, 9500, 10000, 12000, 16000, 20000, 23900]
EQ_TEXT = """# comment
Preamp: -6,3 dB
Filter 1: ON PK Fc 105 Hz Gain -2.9 dB Q 0.70
Filter 2: ON LSC Fc 105 Hz Gain 5.8 dB Q 0.70
Filter 3: OFF PK Fc 3000 Hz Gain 4 dB Q 2
Filter 4: ON HPQ Fc 20 Hz
Filter: ON HSC Fc 10000 Hz Gain -2.4 dB Q 0.7
Filter 6: ON PK Fc 30000 Hz Gain 1 dB Q 1
Filter 7: ON XYZ Fc 100 Hz Gain 1 dB Q 1
this line is garbage
"""


def eq_math_check(www, fs=48000.0):
    """Run parseEq/coef/magDb from app.js in Node and compare with rbj()/response_db(). Returns checks or 0."""
    node = shutil.which('node')
    if not node:
        return 0
    with open(os.path.join(www, 'app.js'), encoding='utf-8') as f:
        found = re.search(r'/\* eq-math\b.*?\*/(.*?)/\* eq-math end \*/', f.read(), re.S)
    if not found:
        raise AssertionError('eq-math markers not found in app.js')
    harness = 'const FS = %r;\n%s\nconsole.log(JSON.stringify({resp: %s.map(c => %s.map(f => magDb(coef(' \
              '{ ty: c[0], fc: c[1], g: c[2], q: c[3], on: true }, FS), f, FS))), parsed: parseEq(%s)}));\n' % (
                  fs, found.group(1), json.dumps(EQ_CASES), json.dumps(EQ_FREQS), json.dumps(EQ_TEXT))
    with tempfile.NamedTemporaryFile('w', suffix='.js', delete=False, encoding='utf-8') as f:
        f.write(harness)
    try:
        out = subprocess.run([node, f.name], capture_output=True, text=True, timeout=60)
    finally:
        os.unlink(f.name)
    if out.returncode:
        raise AssertionError('node failed: ' + out.stderr.strip()[:500])
    got, n = json.loads(out.stdout), 0
    for case, row in zip(EQ_CASES, got['resp']):
        b, a = rbj(case[0], case[1], case[2], case[3], fs)
        for f0, db in zip(EQ_FREQS, row):
            ref = response_db(b, a, f0, fs)
            if abs(db - ref) > 1e-6 * max(1.0, abs(ref)):
                raise AssertionError('%s at %g Hz: app.js %.6f dB, reference %.6f dB' % (case, f0, db, ref))
            n += 1
    at = {c: dict(zip(EQ_FREQS, r)) for c, r in zip(map(tuple, EQ_CASES), got['resp'])}

    def near(value, want, tol, what):
        if abs(value - want) > tol:
            raise AssertionError('%s: %.3f dB, expected %.3f' % (what, value, want))
    near(at[EQ_CASES[0]][1000], 6.0, 1e-9, 'peak gain at Fc')                      # the textbook identities
    near(at[EQ_CASES[3]][105], 5.8 / 2, 1e-9, 'low shelf is at half gain at Fc')
    near(at[EQ_CASES[3]][1], 5.8, 0.01, 'low shelf reaches full gain at DC')
    near(at[EQ_CASES[5]][10000], -1.2, 1e-9, 'high shelf is at half gain at Fc')
    near(at[EQ_CASES[7]][5000], -10 * math.log10(2), 1e-9, 'Butterworth low-pass is -3.01 dB at Fc')
    near(at[EQ_CASES[9]][60], -10 * math.log10(2), 1e-9, 'Butterworth high-pass is -3.01 dB at Fc')
    near(at[EQ_CASES[7]][1], 0.0, 1e-6, 'low-pass is flat at DC')
    n += 7
    p = got['parsed']
    bands = [(b['ty'], b['fc'], b['g'], round(b['q'], 4), b['on']) for b in p['bands']]
    want = [('PK', 105, -2.9, 0.7, True), ('LS', 105, 5.8, 0.7, True), ('PK', 3000, 4, 2, False),
            ('HP', 20, 0, 0.7071, True), ('HS', 10000, -2.4, 0.7, True)]
    if abs(p['pre'] + 6.3) > 1e-9 or bands != want or p['bad'] != 3:
        raise AssertionError('parseEq: pre=%r bad=%r bands=%r' % (p['pre'], p['bad'], bands))
    return n + 1


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('--host', default='127.0.0.1', help='address to listen on (0.0.0.0 to test from a phone)')
    ap.add_argument('--port', type=int, default=8080)
    ap.add_argument('--www', default=WWW_DEFAULT, help='folder with index.html, app.js, style.css')
    ap.add_argument('--speed', type=float, default=300, help='upload/OTA speed in KB/s, 0 = unlimited')
    ap.add_argument('--parallel', action='store_true', help='serve requests in parallel (the ESP32 does not)')
    ap.add_argument('--ota-rollback', action='store_true', help='OTA images "fail" their self-test')
    ap.add_argument('--verbose', action='store_true', help='log every request')
    ap.add_argument('--selftest', action='store_true', help='exercise every endpoint and exit')
    args = ap.parse_args()
    if args.selftest:
        try:
            n = selftest(args.www)
            m = eq_math_check(args.www)
        except AssertionError as e:
            print('selftest FAILED: %s' % e)
            return 1
        print('selftest: %d API checks passed; EQ math: %s' % (
            n, '%d checks passed (node)' % m if m else 'skipped, node not found'))
        return 0
    srv = Server((args.host, args.port), args.www, args.speed, not args.parallel, args.verbose)
    srv.player.ota_rollback = args.ota_rollback
    # Open http://127.0.0.1:port rather than localhost: on Windows "localhost" tries IPv6 first (+0.4 s a request).
    print('Mock player on http://%s:%d/ (www: %s, %s KB/s, %s)' % (
        args.host, srv.server_address[1], args.www, args.speed or 'unlimited',
        'parallel' if args.parallel else 'one request at a time'))
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass
    return 0


if __name__ == '__main__':
    sys.exit(main())
