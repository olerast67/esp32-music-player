#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Mock of the player's web API (docs/WEB_API.md) for working on the web UI without hardware.

Serves index.html, app.js and style.css from firmware/components/web/www (read from disk on every request, so
edits show up on reload) and answers every /api/ endpoint with in-memory data: a music card, a playing queue,
library scans, EQ presets stored as files on the card, a scrobbler log, OTA and reboot.

It behaves like the ESP32 where it matters for the UI:
  * uploads and OTA images are throttled (default 300 KB/s) and written to "<name>.part" first;
  * the server handles one request at a time, like esp_http_server (use --parallel to lift that);
  * after OTA or reboot the API answers 503 for a few seconds.

Usage:
    python tools/mock_web_api.py [--port 8080] [--speed 300] [--parallel] [--verbose]
    python tools/mock_web_api.py --selftest        # exercise every endpoint and exit (0 = all passed)

--selftest also checks the EQ preview math of app.js (the code between the eq-math markers) against an independent
RBJ cookbook implementation when Node.js is on PATH.

Standard library only, Python 3.8+.
"""

import argparse
import cmath
import http.client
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
MIME = {'.html': 'text/html; charset=utf-8', '.js': 'application/javascript; charset=utf-8',
        '.css': 'text/css; charset=utf-8'}

CARD_BYTES = 63_864_569_856          # a "64 GB" microSD card
OTHER_USED_BYTES = 21_474_836_480    # music that is on the card but not modelled file by file
STORE_LIMIT = 256 * 1024 * 1024      # uploaded bytes kept in memory; beyond that only sizes are kept
OTA_SLOT_BYTES = 3 * 1024 * 1024     # Lite board: 3 MB OTA slots
EQ_DIR = '/.player/eq'
DSP_MAX_BANDS = 10
AUDIO_EXT = re.compile(r'\.(flac|mp3|wav|aiff?|ogg|oga|opus|m4a|m4b|aac|dsf|dff|wv|ape)$', re.I)
FILTER_LINE = re.compile(r'^\s*filter\s*\d*\s*:\s*(on|off)\s+(pk|peq|lsc?|hsc?|lpq?|hpq?)\b.*\bfc\s+[\d.]+', re.I)


class ApiError(Exception):
    def __init__(self, status, message):
        super().__init__(message)
        self.status = status
        self.message = message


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

ALBUMS = [
    ('Pink Floyd', 'The Dark Side of the Moon (1973)', 'flac', 44100, 16,
     [('Speak to Me', 68), ('Breathe (In the Air)', 169), ('On the Run', 225), ('Time', 413),
      ('The Great Gig in the Sky', 276), ('Money', 382), ('Us and Them', 469), ('Any Colour You Like', 206),
      ('Brain Damage', 226), ('Eclipse', 123)]),
    ('Кино', 'Группа крови', 'flac', 44100, 16,
     [('Группа крови', 285), ('Закрой за мной дверь, я ухожу', 256), ('Война', 261), ('Спокойная ночь', 364),
      ('Мама, мы все тяжело больны', 247), ('Звезда по имени Солнце', 225)]),
    ('Glenn Gould', 'Bach - Goldberg Variations (1981) [24-96]', 'flac', 96000, 24,
     [('Aria', 184), ('Variatio 1', 66), ('Variatio 2', 45), ('Variatio 3', 68), ('Variatio 4', 36)]),
    ('Radiohead', 'OK Computer', 'mp3', 44100, 16,
     [('Airbag', 284), ('Paranoid Android', 383), ('Subterranean Homesick Alien', 267), ('Exit Music', 264),
      ('Let Down', 299), ('Karma Police', 264)]),
]


def track_size(codec, rate, bits, seconds):
    if codec == 'mp3':
        return seconds * 320 * 1000 // 8
    return int(seconds * rate * bits * 2 / 8 * 0.62)      # FLAC compresses to about 62 %


def build_card():
    root = _dir()
    music = root['children'].setdefault('Music', _dir())
    queue = []
    for artist, album, codec, rate, bits, tracks in ALBUMS:
        folder = music['children'].setdefault(artist, _dir())['children'].setdefault(album, _dir())
        for no, (title, seconds) in enumerate(tracks, 1):
            name = '%02d %s.%s' % (no, title, codec)
            folder['children'][name] = _file(track_size(codec, rate, bits, seconds))
            queue.append({'title': title, 'artist': artist, 'album': album, 'duration_ms': seconds * 1000,
                          'codec': codec, 'sample_rate': rate, 'bits': bits})
        folder['children']['cover.jpg'] = _file(412_338)
    books = root['children'].setdefault('Audiobooks', _dir())
    book = books['children'].setdefault('Стругацкие - Пикник на обочине', _dir())
    for no in range(1, 9):
        book['children']['%02d.mp3' % no] = _file(28_000_000 + no * 731_117)
    lists = root['children'].setdefault('Playlists', _dir())
    lists['children']['Избранное.m3u8'] = _file(1_204)
    state = root['children'].setdefault('.player', _dir())
    eq = state['children'].setdefault('eq', _dir())
    for name, text in PRESETS.items():
        eq['children'][name + '.txt'] = _file(len(text), text)
    return root, queue


DEFAULT_SETTINGS = [
    ('version', '1'), ('mode', 'wifi'), ('volume_db', '-18'), ('volume_max_db', '-6'),
    ('volume_start_max_db', '-20'), ('gapless', 'true'), ('resume_on_start', 'true'), ('shuffle', 'false'),
    ('repeat', 'all'), ('dsp.eq_enabled', 'true'), ('eq_preset_file', EQ_DIR + '/Sennheiser HD 600.txt'),
    ('dsp.rg_mode', 'auto'), ('dsp.rg_preamp_db', '0'), ('dsp.rg_fallback_db', '-6'), ('dsp.rg_prevent_clip', 'true'),
    ('dsp.crossfeed_enabled', 'false'), ('dsp.crossfeed_fcut_hz', '700'), ('dsp.crossfeed_level_db', '4.5'),
    ('dsp.limiter_enabled', 'true'), ('bt_last_device', 'a0:c9:a0:12:34:56'), ('bt_last_name', 'WH-1000XM4'),
    ('bt_sbc_xq', 'true'), ('bt_auto_reconnect', 'true'), ('wifi_ssid', ''), ('wifi_pass', 'secret-password'),
    ('wifi_ap_mode', 'true'), ('device_name', 'player'), ('brightness', '40'), ('auto_brightness', 'false'),
    ('screen_timeout_s', '10'), ('theme', 'dark'), ('lang', 'ru'), ('wheel_reverse', 'false'),
    ('wheel_role', 'volume'), ('hold_allows_volume', 'true'), ('headset_buttons', 'true'),
    ('sleep_timer_default_min', '30'), ('auto_off_min', '20'), ('scrobble_log', 'true'),
    ('library_ignore_articles', 'true'), ('first_boot_done', 'true'), ('ui.cover_cache_mb', '32'),
    ('listenbrainz.token', ''),
]
BOOL_KEYS = {k for k, v in DEFAULT_SETTINGS if v in ('true', 'false')}
NUM_RANGES = {'volume_db': (-60, 0), 'volume_max_db': (-40, 0), 'volume_start_max_db': (-60, 0),
              'dsp.rg_preamp_db': (-15, 15), 'dsp.rg_fallback_db': (-15, 15), 'dsp.crossfeed_fcut_hz': (300, 2000),
              'dsp.crossfeed_level_db': (1, 15), 'brightness': (1, 100), 'screen_timeout_s': (0, 3600),
              'sleep_timer_default_min': (0, 240), 'auto_off_min': (0, 240), 'ui.cover_cache_mb': (0, 512)}
ENUMS = {'mode': ('wired', 'bluetooth', 'wifi'), 'repeat': ('off', 'all', 'one'),
         'dsp.rg_mode': ('off', 'track', 'album', 'auto'), 'theme': ('dark', 'light', 'contrast'),
         'lang': ('ru', 'en'), 'wheel_role': ('volume', 'seek')}
WRITE_ONLY = {'wifi_pass', 'listenbrainz.token'}
READ_ONLY = {'version'}


class Player:
    """The mock's whole state. Every method is called with self.lock held."""

    def __init__(self, speed_kbs, reboot_s):
        self.lock = threading.RLock()
        self.speed = speed_kbs * 1024
        self.reboot_s = reboot_s
        self.card, self.queue = build_card()
        self.settings = dict(DEFAULT_SETTINGS)
        self.firmware = '0.1.0'
        self.ota_rollback = False
        self.boot = time.monotonic()
        self.down_until = 0.0
        self.stored = 0
        self.state, self.index, self.pos_ms, self.tick = 'playing', 3, 97_000, time.monotonic()
        self.scan = None
        self.files_seen = 0
        self.scrobbles = [self._scrobble_line(self.queue[i], 1_758_900_000 + i * 400, 'L') for i in range(12)]
        self.scrobbles.append(self._scrobble_line(self.queue[12], 1_758_905_000, 'S'))

    # ---- card ----
    @staticmethod
    def split(path):
        if path is None or path == '':
            raise ApiError(400, 'path is required')
        if '..' in path.split('/') or '\\' in path or '\x00' in path:
            raise ApiError(400, 'bad path')
        return [p for p in path.split('/') if p not in ('', '.')]

    def node(self, path, want=None):
        cur = self.card
        for part in self.split(path):
            if cur['type'] != 'dir' or part not in cur['children']:
                raise ApiError(404, 'not found: ' + path)
            cur = cur['children'][part]
        if want and cur['type'] != want:
            raise ApiError(409 if want == 'dir' else 400, ('not a folder: ' if want == 'dir' else 'is a folder: ') + path)
        return cur

    def parent(self, path, create=False):
        parts = self.split(path)
        if not parts:
            raise ApiError(400, 'the card root cannot be changed')
        cur = self.card
        for part in parts[:-1]:
            nxt = cur['children'].get(part)
            if nxt is None:
                if not create:
                    raise ApiError(404, 'no such folder: /' + '/'.join(parts[:-1]))
                nxt = cur['children'][part] = _dir()
            if nxt['type'] != 'dir':
                raise ApiError(409, 'not a folder: ' + part)
            cur = nxt
        name = parts[-1]
        if not name.strip() or re.search(r'[:*?"<>|]', name) or name.endswith(('.', ' ')):
            raise ApiError(400, 'bad file name')
        return cur, name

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

    # ---- player ----
    @staticmethod
    def _scrobble_line(tr, when, rating):
        return '\t'.join([tr['artist'], tr['album'], tr['title'], '', str(tr['duration_ms'] // 1000), rating,
                          str(when), ''])

    def advance(self):
        now = time.monotonic()
        if self.state == 'playing':
            self.pos_ms += int((now - self.tick) * 1000)
            while self.pos_ms >= self.queue[self.index]['duration_ms']:
                tr = self.queue[self.index]
                self.pos_ms -= tr['duration_ms']
                if self.settings.get('scrobble_log') == 'true':
                    self.scrobbles.append(self._scrobble_line(tr, int(time.time()), 'L'))
                if self.settings.get('repeat') != 'one':
                    self.index += 1
                    if self.index >= len(self.queue):
                        self.index = 0
                        if self.settings.get('repeat') == 'off':
                            self.state, self.pos_ms = 'stopped', 0
                            break
        self.tick = now

    def command(self, body):
        cmd, value = body.get('cmd'), body.get('value')
        self.advance()
        if cmd in ('volume', 'seek') and not isinstance(value, (int, float)):
            raise ApiError(400, cmd + ' needs a numeric value')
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
                if cmd == 'next' and self.state != 'stopped' and self.settings.get('scrobble_log') == 'true':
                    self.scrobbles.append(self._scrobble_line(self.queue[self.index], int(time.time()), 'S'))
                self.index = (self.index + (1 if cmd == 'next' else -1)) % len(self.queue)
                self.pos_ms = 0
        elif cmd == 'volume':
            limit = float(self.settings.get('volume_max_db', '0'))
            self.settings['volume_db'] = _fmt_num(max(-60.0, min(limit, float(value))))
        elif cmd == 'seek':
            self.pos_ms = int(max(0, min(self.queue[self.index]['duration_ms'] - 1, value)))
        else:
            raise ApiError(400, 'unknown cmd: %r' % (cmd,))

    def status(self):
        self.advance()
        tr = self.queue[self.index] if self.state != 'stopped' or self.pos_ms else None
        eq_on = self.settings.get('dsp.eq_enabled') == 'true' and self.active_preset()
        player = {'state': self.state, 'title': '', 'artist': '', 'album': '', 'position_ms': 0, 'duration_ms': 0,
                  'volume_db': float(self.settings['volume_db']), 'volume_max_db': float(self.settings['volume_max_db']),
                  'codec': '', 'sample_rate': 0, 'bits': 0, 'bitperfect': False,
                  'queue_index': self.index, 'queue_length': len(self.queue),
                  'shuffle': self.settings.get('shuffle') == 'true', 'repeat': self.settings.get('repeat', 'off')}
        if tr:
            player.update({k: tr[k] for k in ('title', 'artist', 'album', 'duration_ms', 'codec', 'sample_rate', 'bits')})
            player['position_ms'] = self.pos_ms
            player['bitperfect'] = not eq_on and self.settings.get('dsp.crossfeed_enabled') != 'true'
        up_min = (time.monotonic() - self.boot) / 60
        percent = max(5, 78 - int(up_min / 3))
        if self.scan:
            rate = 60 if self.scan['full'] else 400
            self.files_seen = min(self.scan['total'], int((time.monotonic() - self.scan['t0']) * rate))
            if self.files_seen >= self.scan['total']:
                self.scan = None
        return {
            'player': player,
            'battery': {'percent': percent, 'charging': False, 'usb_power': False, 'present': True,
                        'volts': round(3.55 + percent * 0.0065, 2), 'hours_left_estimate': percent // 5},
            'storage': {'mounted': True, 'total_bytes': CARD_BYTES, 'free_bytes': self.free(), 'fs_type': 'exFAT'},
            'wifi': {'state': 'ap', 'ssid': self.settings['device_name'] + '-4F2A', 'address': 'http://192.168.4.1',
                     'clients': 1},
            'library': {'scanning': self.scan is not None, 'files_seen': self.files_seen},
            'version': self.firmware,
        }

    def rescan(self, full):
        audio = self._count_audio(self.card)
        self.scan = {'full': bool(full), 't0': time.monotonic(), 'total': audio + 1840}
        self.files_seen = 0

    def _count_audio(self, node):
        return sum(self._count_audio(c) if c['type'] == 'dir' else bool(AUDIO_EXT.search(n))
                   for n, c in node['children'].items())

    # ---- settings and EQ ----
    def get_settings(self):
        return {k: ('' if k in WRITE_ONLY else v) for k, v in self.settings.items()}

    def put_settings(self, body):
        rejected = []
        for key, value in body.items():
            value = value if isinstance(value, str) else json.dumps(value)
            if key not in self.settings or key in READ_ONLY or not _valid_setting(key, value):
                rejected.append(key)
            else:
                self.settings[key] = value
        return rejected

    def presets(self):
        try:
            folder = self.node(EQ_DIR, 'dir')
        except ApiError:
            return []
        return sorted(n[:-4] for n, c in folder['children'].items() if c['type'] == 'file' and n.endswith('.txt'))

    def active_preset(self):
        path = self.settings.get('eq_preset_file', '')
        name = posixpath.basename(path)[:-4] if path.endswith('.txt') else ''
        return name if path == EQ_DIR + '/' + name + '.txt' and name in self.presets() else ''

    @staticmethod
    def preset_path(name):
        if not name or len(name) > 47 or re.search(r'[\\/:*?"<>|\x00-\x1f]', name) or name in ('.', '..') \
                or name.endswith(('.', ' ')):
            raise ApiError(400, 'bad preset name')
        return EQ_DIR + '/' + name + '.txt'

    def put_preset(self, name, text):
        bands = sum(1 for line in text.splitlines() if FILTER_LINE.match(line))
        if not bands:
            raise ApiError(400, 'no filters found (expected AutoEQ ParametricEQ.txt)')
        folder, fname = self.parent(self.preset_path(name), create=True)
        data = text.encode()
        old = folder['children'].get(fname)
        if old:
            self.forget(old)
        folder['children'][fname] = _file(len(data), data)
        self.stored += len(data)
        return min(bands, DSP_MAX_BANDS)

    # ---- system ----
    def system(self):
        up = time.monotonic() - self.boot
        return {'firmware': self.firmware, 'board': 'lite-devkitc', 'dac': 'PCM5102A', 'idf': 'v6.1',
                'free_internal': 52_000 + int(up * 37) % 4096, 'min_free_internal': 38_912,
                'free_psram': 3_140_000 - self.stored % 100_000, 'uptime_s': int(up)}

    def go_down(self, seconds):
        self.down_until = time.monotonic() + seconds
        self.boot = self.down_until
        self.state = 'paused'


def _fmt_num(x):
    return ('%.1f' % x).rstrip('0').rstrip('.')


def _valid_setting(key, value):
    if key in BOOL_KEYS:
        return value in ('true', 'false')
    if key in NUM_RANGES:
        try:
            lo, hi = NUM_RANGES[key]
            return lo <= float(value) <= hi
        except ValueError:
            return False
    if key in ENUMS:
        return value in ENUMS[key]
    if key == 'device_name':
        return bool(re.fullmatch(r'[a-z0-9-]{1,31}', value))
    if key == 'wifi_pass':
        return value == '' or 8 <= len(value) <= 63
    return len(value) < 256


# --------------------------------------------------------------------------- HTTP

class Handler(BaseHTTPRequestHandler):
    server_version = 'mock-player/0.1'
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
    def send(self, status, body=b'', ctype='application/json; charset=utf-8', extra=None):
        if isinstance(body, (dict, list)):
            body = json.dumps(body, ensure_ascii=False).encode()
        elif isinstance(body, str):
            body = body.encode()
        self.send_response(status)
        self.send_header('Content-Type', ctype)
        self.send_header('Content-Length', str(len(body)))
        self.send_header('Cache-Control', 'no-store')
        for k, v in (extra or {}).items():
            self.send_header(k, v)
        self.end_headers()
        if self.command != 'HEAD':
            self.wfile.write(body)

    def length(self, required=True):
        raw = self.headers.get('Content-Length')
        if raw is None:
            if required:
                raise ApiError(411, 'Content-Length required')
            return 0
        try:
            n = int(raw)
        except ValueError:
            raise ApiError(400, 'bad Content-Length')
        if n < 0:
            raise ApiError(400, 'bad Content-Length')
        return n

    def body(self, limit=64 * 1024):
        n = self.length(required=False)
        if n > limit:
            raise ApiError(413, 'request body too large')
        data = self.rfile.read(n) if n else b''
        self._consumed = len(data)
        return data

    def json_body(self):
        try:
            data = json.loads(self.body().decode('utf-8') or '{}')
        except (ValueError, UnicodeDecodeError):
            raise ApiError(400, 'bad JSON')
        if not isinstance(data, dict):
            raise ApiError(400, 'JSON object expected')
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
        path = url.path
        try:
            if not path.startswith('/api/'):
                if method != 'GET':
                    raise ApiError(405, 'method not allowed')
                return self.static(path)
            p = self.server.player
            if time.monotonic() < p.down_until:
                raise ApiError(503, 'rebooting')
            handler = ROUTES.get((method, path))
            if handler is None:
                raise ApiError(404 if not any(r[1] == path for r in ROUTES) else 405, 'no such endpoint')
            handler(self, q)
        except ApiError as e:
            self.drain()
            self.send(e.status, {'error': e.message})
        except (ConnectionError, BrokenPipeError):
            pass

    def static(self, path):
        name = STATIC.get(path, 'index.html')   # single-page app: unknown paths get index.html
        try:
            with open(os.path.join(self.server.www, name), 'rb') as f:
                data = f.read()
        except OSError:
            raise ApiError(500, 'cannot read ' + name)
        self.send(200, data, MIME[os.path.splitext(name)[1]])

    # ---- endpoints ----
    def api_status(self, q):
        with self.server.player.lock:
            self.send(200, self.server.player.status())

    def api_player(self, q):
        body = self.json_body()
        with self.server.player.lock:
            self.server.player.command(body)
        self.send(200, {'ok': True})

    def api_settings_get(self, q):
        with self.server.player.lock:
            self.send(200, self.server.player.get_settings())

    def api_settings_put(self, q):
        body = self.json_body()
        with self.server.player.lock:
            rejected = self.server.player.put_settings(body)
        self.send(200, {'ok': True, 'rejected': rejected})

    def api_files(self, q):
        path = q.get('path', '/')
        p = self.server.player
        with p.lock:
            node = p.node(path, 'dir')
            entries = [{'name': n, 'type': 'dir'} if c['type'] == 'dir' else {'name': n, 'type': 'file', 'size': c['size']}
                       for n, c in node['children'].items()]
        self.send(200, {'path': '/' + '/'.join(p.split(path)), 'entries': entries})

    def api_files_delete(self, q):
        p = self.server.player
        with p.lock:
            folder, name = p.parent(q.get('path'))
            node = folder['children'].get(name)
            if node is None:
                raise ApiError(404, 'not found')
            if node['type'] == 'dir' and node['children'] and q.get('recursive') != '1':
                raise ApiError(409, 'folder is not empty')
            p.forget(node)
            del folder['children'][name]
        self.send(200, {'ok': True})

    def api_mkdir(self, q):
        p = self.server.player
        with p.lock:
            folder, name = p.parent(q.get('path'), create=True)
            if name in folder['children']:
                raise ApiError(409, 'already exists')
            folder['children'][name] = _dir()
        self.send(200, {'ok': True})

    def api_rename(self, q):
        p = self.server.player
        with p.lock:
            src_dir, src = p.parent(q.get('from'))
            dst_dir, dst = p.parent(q.get('to'))
            node = src_dir['children'].get(src)
            if node is None:
                raise ApiError(404, 'not found')
            if dst in dst_dir['children']:
                raise ApiError(409, 'target exists')
            src_parts, dst_parts = p.split(q['from']), p.split(q['to'])
            if node['type'] == 'dir' and dst_parts[:len(src_parts)] == src_parts:
                raise ApiError(400, 'cannot move a folder into itself')
            dst_dir['children'][dst] = src_dir['children'].pop(src)
        self.send(200, {'ok': True})

    def api_download(self, q):
        p = self.server.player
        with p.lock:
            node = p.node(q.get('path'), 'file')
            name = p.split(q['path'])[-1]
            data = node['data']
            size = node['size']
        self.send_response(200)
        self.send_header('Content-Type', 'application/octet-stream')
        self.send_header('Content-Length', str(size))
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
        n = self.length()
        with p.lock:
            folder, name = p.parent(q.get('path'), create=True)
            if folder['children'].get(name, {}).get('type') == 'dir':
                raise ApiError(409, 'a folder has this name')
            if n > p.free():
                raise ApiError(507, 'not enough space on the card')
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
        self.send(200, {'ok': True, 'size': n})

    def api_rescan(self, q):
        body = self.json_body()
        with self.server.player.lock:
            self.server.player.rescan(bool(body.get('full')))
        self.send(200, {'ok': True})

    def api_eq(self, q):
        p = self.server.player
        with p.lock:
            self.send(200, {'presets': p.presets(), 'active': p.active_preset()})

    def api_eq_preset_get(self, q):
        p = self.server.player
        with p.lock:
            node = p.node(p.preset_path(q.get('name', '')), 'file')
            data = node['data'] or b''
        self.send(200, data, 'text/plain; charset=utf-8')

    def api_eq_preset_put(self, q):
        p = self.server.player
        try:
            text = self.body().decode('utf-8')
        except UnicodeDecodeError:
            raise ApiError(400, 'preset text must be UTF-8')
        with p.lock:
            bands = p.put_preset(q.get('name', ''), text)
        self.send(200, {'ok': True, 'bands': bands})

    def api_eq_preset_delete(self, q):
        p = self.server.player
        with p.lock:
            folder, name = p.parent(p.preset_path(q.get('name', '')))
            if name not in folder['children']:
                raise ApiError(404, 'no such preset')
            p.forget(folder['children'].pop(name))
        self.send(200, {'ok': True})

    def api_scrobbles(self, q):
        p = self.server.player
        with p.lock:
            p.advance()
            text = '#AUDIOSCROBBLER/1.1\n#TZ/UNKNOWN\n#CLIENT/esp32-music-player %s\n' % p.firmware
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
            raise ApiError(413, 'image is larger than the OTA slot (%d bytes)' % OTA_SLOT_BYTES)
        first = bytearray()

        def on_chunk(chunk, got):
            if not first:
                first.extend(chunk[:1])
        self.stream_in(n, on_chunk)
        if not first or first[0] != 0xE9:
            raise ApiError(400, 'not an ESP32 app image (magic byte 0xE9 expected)')
        with p.lock:
            if not p.ota_rollback:   # --ota-rollback simulates an image that fails its self-test
                major, minor, patch = (int(x) for x in p.firmware.split('.'))
                p.firmware = '%d.%d.%d' % (major, minor, patch + 1)
            p.go_down(p.reboot_s + 2)
        self.send(200, {'ok': True})

    def api_reboot(self, q):
        self.body()
        with self.server.player.lock:
            self.server.player.go_down(self.server.player.reboot_s)
        self.send(200, {'ok': True})


ROUTES = {
    ('GET', '/api/status'): Handler.api_status,
    ('POST', '/api/player'): Handler.api_player,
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

    # static files and the single-page fallback
    for path, needle in (('/', b'<title>'), ('/app.js', b"'use strict'"), ('/style.css', b':root'),
                         ('/files/deep/link', b'<title>')):
        st, data, r = req('GET', path, raw=True)
        check(st == 200 and needle in data, 'static ' + path)
    check(req('GET', '/api/nope')[0] == 404, 'unknown endpoint 404')
    check(req('POST', '/api/status')[0] == 405, 'wrong method 405')

    # status and player commands
    st, s = req('GET', '/api/status')
    check(st == 200 and {'player', 'battery', 'storage', 'wifi', 'version', 'library'} <= set(s), 'status keys')
    check({'state', 'title', 'position_ms', 'duration_ms', 'volume_db', 'codec', 'sample_rate', 'bits', 'bitperfect',
           'queue_index', 'queue_length', 'shuffle', 'repeat'} <= set(s['player']), 'player keys')
    for cmd in ('pause', 'play', 'toggle', 'toggle', 'next', 'prev', 'stop', 'play'):
        check(req('POST', '/api/player', {'cmd': cmd}) == (200, {'ok': True}), 'cmd ' + cmd)
    check(req('POST', '/api/player', {'cmd': 'volume', 'value': -33})[0] == 200, 'volume')
    check(req('GET', '/api/status')[1]['player']['volume_db'] == -33, 'volume applied')
    check(req('POST', '/api/player', {'cmd': 'volume', 'value': 5})[0] == 200, 'volume above limit')
    check(req('GET', '/api/status')[1]['player']['volume_db'] == -6, 'volume clamped to the limit')
    check(req('POST', '/api/player', {'cmd': 'seek', 'value': 30000})[0] == 200, 'seek')
    check(abs(req('GET', '/api/status')[1]['player']['position_ms'] - 30000) < 1500, 'seek applied')
    check(req('POST', '/api/player', {'cmd': 'volume'})[0] == 400, 'volume without value 400')
    check(req('POST', '/api/player', {'cmd': 'dance'})[0] == 400, 'unknown cmd 400')
    check(req('POST', '/api/player', b'{bad', {'Content-Type': 'application/json'})[0] == 400, 'bad JSON 400')

    # settings
    st, s = req('GET', '/api/settings')
    check(st == 200 and all(isinstance(v, str) for v in s.values()), 'settings are strings')
    check(s['wifi_pass'] == '' and s['device_name'] == 'player', 'wifi_pass is write-only')
    st, r = req('PUT', '/api/settings', {'brightness': '55', 'theme': 'light', 'no.such.key': '1', 'auto_off_min': '999'})
    check(st == 200 and sorted(r['rejected']) == ['auto_off_min', 'no.such.key'], 'settings PUT rejects: %r' % r)
    s = req('GET', '/api/settings')[1]
    check(s['brightness'] == '55' and s['theme'] == 'light' and s['auto_off_min'] == '20', 'settings applied')

    # files
    st, r = req('GET', '/api/files', query={'path': '/'})
    check(st == 200 and r['path'] == '/' and {'Music', 'Audiobooks', '.player'} <= {e['name'] for e in r['entries']},
          'root listing')
    st, r = req('GET', '/api/files', query={'path': '/Music/Кино/Группа крови'})
    check(st == 200 and any(e['type'] == 'file' and e['size'] > 0 for e in r['entries']), 'unicode path listing')
    check(req('GET', '/api/files', query={'path': '/Nope'})[0] == 404, 'missing folder 404')
    check(req('GET', '/api/files', query={'path': '/Music/../..'})[0] == 400, '.. rejected')
    check(req('POST', '/api/mkdir', query={'path': '/Test'}) == (200, {'ok': True}), 'mkdir')
    check(req('POST', '/api/mkdir', query={'path': '/Test'})[0] == 409, 'mkdir twice 409')
    payload = bytes(range(256)) * 300
    st, r = req('POST', '/api/upload', payload, query={'path': '/Test/Альбом/01 трек.flac'})
    check(st == 200 and r == {'ok': True, 'size': len(payload)}, 'upload with parent folders: %r' % (r,))
    st, data, resp = req('GET', '/api/download', query={'path': '/Test/Альбом/01 трек.flac'}, raw=True)
    check(st == 200 and data == payload and 'attachment' in resp.getheader('Content-Disposition'), 'download')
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
    check(req('DELETE', '/api/files', query={'path': '/'})[0] == 400, 'root cannot be deleted')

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
    check(lib['scanning'] is True and 'files_seen' in lib, 'scan in progress')
    srv.player.scan['t0'] -= 3600
    lib = req('GET', '/api/status')[1]['library']
    check(lib['scanning'] is False and lib['files_seen'] > 1800, 'scan finished: %r' % lib)

    # equalizer
    st, eq = req('GET', '/api/eq')
    check(st == 200 and 'Sennheiser HD 600' in eq['presets'] and eq['active'] == 'Sennheiser HD 600', 'eq list')
    st, text = req('GET', '/api/eq/preset', query={'name': 'Moondrop Aria'})
    check(st == 200 and text.startswith('Preamp:') and 'Filter 1: ON' in text, 'eq preset text')
    many = 'Preamp: -3 dB\n' + ''.join('Filter %d: ON PK Fc %d Hz Gain 1.0 dB Q 1.0\n' % (i, 100 * i) for i in range(1, 13))
    st, r = req('PUT', '/api/eq/preset', many.encode(), {'Content-Type': 'text/plain'}, {'name': 'Мои наушники'})
    check(st == 200 and r == {'ok': True, 'bands': 10}, 'eq preset saved, bands capped at 10: %r' % (r,))
    check(req('PUT', '/api/eq/preset', b'hello', query={'name': 'Bad'})[0] == 400, 'eq text without filters 400')
    check(req('PUT', '/api/eq/preset', many.encode(), query={'name': 'a/b'})[0] == 400, 'eq bad name 400')
    check(req('PUT', '/api/settings', {'eq_preset_file': EQ_DIR + '/Мои наушники.txt'})[1]['rejected'] == [], 'eq use')
    check(req('GET', '/api/eq')[1]['active'] == 'Мои наушники', 'eq active follows the setting')
    check(req('DELETE', '/api/eq/preset', query={'name': 'Мои наушники'})[0] == 200, 'eq delete')
    check(req('GET', '/api/eq/preset', query={'name': 'Мои наушники'})[0] == 404, 'eq deleted')
    check(req('GET', '/api/eq')[1]['active'] == '', 'no active preset after delete')

    # scrobbles
    st, text = req('GET', '/api/scrobbles')
    check(st == 200 and text.startswith('#AUDIOSCROBBLER/1.1') and text.count('\t') >= 7 * 13, 'scrobbles text')
    check(req('DELETE', '/api/scrobbles') == (200, {'ok': True}), 'scrobbles clear')
    check(req('GET', '/api/scrobbles')[1].count('\n') == 3, 'only the header after clear')

    # system, OTA, reboot
    st, s = req('GET', '/api/system')
    check(st == 200 and {'firmware', 'board', 'dac', 'idf', 'free_internal', 'free_psram', 'uptime_s'} <= set(s),
          'system keys')
    check(req('POST', '/api/ota', b'\x00' * 4096)[0] == 400, 'OTA rejects a non-ESP32 image')
    check(req('POST', '/api/ota', b'\xE9' + b'\0' * (OTA_SLOT_BYTES + 1))[0] == 413, 'OTA rejects an oversized image')
    check(req('POST', '/api/ota', b'\xE9' + b'\x05' * 300_000) == (200, {'ok': True}), 'OTA accepted')
    check(req('GET', '/api/status')[0] == 503, 'API down while rebooting')
    time.sleep(2.6)
    st, s = req('GET', '/api/system')
    check(st == 200 and s['firmware'] == '0.1.1' and s['uptime_s'] < 5, 'back with the new firmware: %r' % s)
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
