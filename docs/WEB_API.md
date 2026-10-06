# Web API

The player serves its web interface and this JSON API in Wi-Fi mode, at `http://player.local` (the `device_name` setting) or at its IP address (`http://192.168.4.1` on its own access point). The firmware side lives in `firmware/components/net`, the browser side in `firmware/components/web/www`, and `tools/mock_web_api.py` implements the same contract on a PC.

## General rules

- All paths in the API are relative to the music root on the card (`/sdcard`): `/Music/a.flac` is `/sdcard/Music/a.flac`. Paths with `..` segments, backslashes or control characters are rejected with 400. The player's own folder is `/.player`.
- Strings are UTF-8. Request bodies of the JSON endpoints are one flat JSON object; nested objects and arrays as values are refused (400).
- Every answer under `/api/` carries `Cache-Control: no-store`.
- Errors are a non-2xx status with `{"error": "message"}`. The message is written for people and may change; clients decide by the status code:

| Status | Meaning |
|---|---|
| 400 | malformed request: bad JSON, missing or invalid parameter, invalid name or path |
| 403 | unknown `Host` name, cross-site request, or a folder the file manager must not change |
| 404 | no such endpoint, file, folder or preset |
| 405 | the path exists, the method does not (`Allow` header lists the methods) |
| 409 | conflict: target exists, folder not empty, the file is playing, an update is already installed |
| 411 | `Content-Length` missing on an upload |
| 413 | body too large |
| 414 | query string too long |
| 503 | not ready: no card, no player, out of memory for this request (retry) |
| 507 | the card is full |
| 500 | anything else |

- **Security.** The `Host` header must be an IP address, a single-label name (`player`) or a name in a local zone (`.local`, `.lan`, `.home`, `.home.arpa`, `.internal`, ...): this stops DNS rebinding. Requests other than GET must not carry an `Origin` of another site (CSRF). Both refusals are 403 and close the connection.
- **One request at a time.** The ESP32 HTTP server handles one request after another. The web page pauses its status polling while an upload or an update runs.
- **Body limits.** `/api/player`, `/api/library/rescan`, `/api/eq`, `/api/time`: 1 KB. `/api/settings`: 8 KB. `/api/eq/preset`: 64 KB. Uploads and OTA are streamed and limited only by the card and the update partition.

## Status

`GET /api/status` is polled about once a second. Every field below is always present.

```json
{"player": {...}, "battery": {...}, "storage": {...}, "wifi": {...}, "library": {...}, "version": "0.1.0+lite"}
```

`version` is the firmware version with the board tag (`0.1.0+lite`, `0.2.0-dev+abc1234.lite` for a development build).

### `player`

| Field | Type | Meaning |
|---|---|---|
| `state` | string | `"stopped"`, `"playing"`, `"paused"` |
| `title`, `artist`, `album` | string | tags of the current track; `title` falls back to the file name; `""` when nothing is loaded |
| `year`, `track_no` | number | 0 when unknown |
| `path` | string | API path of the current file, `""` when nothing is loaded |
| `position_ms`, `duration_ms` | number | `duration_ms` is 0 when unknown |
| `volume_db` | number | current volume in dB (0 = full scale, negative is quieter), one decimal |
| `volume_max_db` | number | hearing-protection limit (setting `volume_max_db`); `volume_db` never exceeds it |
| `codec` | string | lower case: `"wav"`, `"aiff"`, `"flac"`, `"mp3"`, `"vorbis"`, `"opus"`, `"aac"`, `"alac"`, `"wavpack"`, `"ape"`, `"dsf"`, `"dff"`; `""` when nothing is open |
| `sample_rate` | number | of the file in Hz; for DSD (DoP) the DSD rate (DSD64 = 2822400) |
| `bits` | number | of the file; 1 for DSD |
| `bitrate_kbps` | number | 0 when unknown |
| `bitperfect` | boolean | samples reach the DAC unchanged (no DSP, no resampling, hardware volume) |
| `out_rate`, `out_bits` | number | format sent to the output |
| `dsp_flags` | number | active processing, bit mask: 1 ReplayGain, 2 EQ, 4 crossfeed, 8 software volume, 16 limiter, 32 dither, 64 resampler |
| `output`, `output_detail` | string | name of the output and details about it (the DAC, or the Bluetooth device and codec) |
| `queue_index`, `queue_length` | number | position in the play queue (0-based) and its length |
| `shuffle` | boolean | |
| `repeat` | string | `"off"`, `"all"`, `"one"` |
| `sleep_left_s` | number | sleep timer, 0 = off |
| `underruns` | number | output buffer underruns since boot |

Before the player runs, `player` is a stopped player with the stored `volume_db`, `volume_max_db`, `shuffle` and `repeat`.

### `battery`

| Field | Type | Meaning |
|---|---|---|
| `present` | boolean | false on boards without a battery gauge; the other fields are then 0 / false |
| `percent` | number | 0..100 |
| `charging` | boolean | |
| `usb_power` | boolean | USB power is connected |
| `volts` | number | cell voltage, two decimals |
| `hours_left_estimate` | number | rough estimate, 0 when unknown |

### `storage`

| Field | Type | Meaning |
|---|---|---|
| `mounted` | boolean | a card is inserted and readable |
| `total_bytes`, `free_bytes` | number | 0 when not mounted |
| `fs_type` | string | `"FAT32"`, `"exFAT"`, `""` when not mounted |

### `wifi`

| Field | Type | Meaning |
|---|---|---|
| `state` | string | `"off"`, `"starting"`, `"ap"` (own access point), `"sta"` (joined a network), `"error"` |
| `ssid` | string | network name: the access point's own name, or the joined network |
| `address` | string | how to open the page, e.g. `"http://player.local"` or `"http://192.168.4.1"` |
| `clients` | number | stations on the player's access point (0 in `sta` mode) |

### `library`

| Field | Type | Meaning |
|---|---|---|
| `scanning` | boolean | a scan runs (also true for a few seconds right after `POST /api/library/rescan`) |
| `files_seen` | number | files checked by the running or last scan |
| `files_total` | number | files the scan expects, 0 while unknown (the progress bar is then indeterminate) |
| `tracks` | number | tracks in the library |

## Player commands

`POST /api/player` with `{"cmd": "<command>", "value": ...}` answers `{"ok": true}`. It is 400 for an unknown command or a bad value, 503 when the player does not run.

| `cmd` | `value` | Action |
|---|---|---|
| `toggle` | | play/pause |
| `play` | | resume; from stopped, starts the current queue item |
| `pause` | | pause |
| `stop` | | stop |
| `next`, `prev` | | next / previous track; `prev` restarts the track after 3 s of playback |
| `volume` | number, dB | set the volume, clamped to `-60..0` and to `volume_max_db` |
| `volume_step` | integer | change the volume by that many steps (±100 at most) |
| `seek` | number, ms | jump to the position |
| `shuffle` | `0` or `1` | shuffle off / on (`true`/`false` accepted) |
| `repeat` | `0`, `1` or `2` | off, all, one (`"off"`, `"all"`, `"one"` accepted) |
| `jump` | integer | play queue item `value` (0-based) |

Numbers may also come as numeric strings (`"-20"`).

## Clock

`POST /api/time` with `{"unix": <seconds since 1970-01-01 UTC>}` answers `{"ok": true, "set": true|false}`.

The ESP32 has no battery-backed clock and starts at 1970 after every boot. The web page sends the browser's clock when it loads (and again when the player comes back after a reboot), so the timestamps in the scrobble log are real. The player sets its system clock (`settimeofday`) when its clock is not set yet (earlier than 2024-01-01) or differs from `unix` by more than 5 s; otherwise it keeps its clock and answers `"set": false`. `unix` may have a fraction (`1727712000.25`). Values before 2024-01-01 or from 2100 on, negative values and exponents are refused with 400.

## Settings

| Method | Path | Body | Response |
|---|---|---|---|
| GET | `/api/settings` | | flat object `{"key": "value", ...}` with every key below, values as strings |
| PUT | `/api/settings` | `{"key": value, ...}`, any subset | `{"ok": true, "rejected": ["key", ...]}` |

GET returns every key of the settings module (`settings_key_at()`) in the text form of `settings.ini`. PUT applies the keys it can and lists the others in `rejected` (`"rejected_truncated": true` is added when the list was cut). A body that is not a flat JSON object changes nothing (400). Changed settings take effect at once and are saved to the card; `wifi_ssid`, `wifi_pass`, `wifi_ap_mode` and `device_name` restart the radio about 1.5 s after the answer.

**Value formats.** A PUT value may be a JSON string, number or boolean (a boolean becomes `"on"` / `"off"`, a number its JSON text); `null`, objects and arrays are rejected.

| Type | GET gives | PUT accepts |
|---|---|---|
| bool | `"on"` / `"off"` | `on`, `off`, `true`, `false`, `yes`, `no`, `1`, `0` in any case, or a JSON boolean |
| int | whole number, `"60"` | whole number, optional sign and unit word (`"15 s"`); clamped into the range |
| float | 1 to 2 decimals, `"-6.0"`, `"4.5"` | decimal number (`,` works as the decimal point), optional unit (`"-6 dB"`); clamped into the range |
| enum | the name | the name in any case, or its index (`"1"`) |
| string | the text | the text: no control characters, at most the length given (bytes) |
| band | AutoEQ filter, `"ON PK Fc 105 Hz Gain -2.9 dB Q 0.70"`, `""` when unused | a filter in AutoEQ / Equalizer APO syntax (types `PK`, `LSC`, `HSC`, `LS`, `HS`, `LP`, `HP`, `LPQ`, `HPQ`; `Q` or `BW Oct`), `""` removes the band |

Out-of-range numbers are clamped, not rejected: only values that cannot be parsed land in `rejected`. Read the settings again to see what was stored.

### Output and playback

| Key | Type | Range / values | Default | Notes |
|---|---|---|---|---|
| `version` | int | | `1` | format version of `settings.ini`, read-only (PUT rejects it) |
| `mode` | enum | `wired`, `bluetooth`, `wifi` | `wired` | output mode; anything but `wifi` turns Wi-Fi and this page off |
| `volume_db` | float | -96..0 dB | `-20.0` | last volume, restored on boot (use `POST /api/player` `volume` to change it live) |
| `volume_max_db` | float | -60..0 dB | `-6.0` | volume limit (hearing protection) |
| `volume_start_max_db` | float | -96..0 dB | `-20.0` | the volume at start never exceeds this |
| `gapless` | bool | | `on` | gapless playback |
| `resume_on_start` | bool | | `on` | continue where playback stopped |
| `shuffle` | bool | | `off` | |
| `repeat` | enum | `off`, `all`, `one` | `off` | |

### Sound

| Key | Type | Range / values | Default | Notes |
|---|---|---|---|---|
| `dsp.eq_enabled` | bool | | `off` | equalizer on/off (also through `PUT /api/eq`) |
| `dsp.eq.name` | string | < 48 bytes | `Flat` | name of the loaded EQ curve |
| `dsp.eq.preamp_db` | float | -30..30 dB | `0.0` | EQ preamp |
| `dsp.eq.band1` .. `dsp.eq.band10` | band | Fc 10..40000 Hz, gain -30..30 dB, Q 0.05..30 | `""` | EQ filters; setting band N adds disabled placeholder bands below it |
| `dsp.rg_mode` | enum | `off`, `track`, `album`, `auto` | `off` | ReplayGain; `auto` uses album gain when an album plays in order |
| `dsp.rg_preamp_db` | float | -30..30 dB | `0.0` | added to the ReplayGain value |
| `dsp.rg_fallback_db` | float | -30..30 dB | `0.0` | gain for files without ReplayGain tags |
| `dsp.rg_prevent_clip` | bool | | `on` | limit the gain by the track peak |
| `dsp.crossfeed_enabled` | bool | | `off` | headphone crossfeed |
| `dsp.crossfeed_fcut_hz` | int | 300..2000 Hz | `700` | crossfeed cutoff |
| `dsp.crossfeed_level_db` | float | 1..15 dB | `4.5` | crossfeed level |
| `dsp.limiter_enabled` | bool | | `off` | soft limiter when gains may exceed 0 dBFS |
| `dsp.sw_volume` | bool | | `off` | set by the firmware for the current output (no hardware volume); do not change |
| `dsp.volume_db` | float | -127..0 dB | `0.0` | software volume, managed by the firmware |
| `dsp.out_bits` | int | `16`, `24` or `32` only | `32` | output resolution for dither, managed by the firmware |
| `eq_preset_file` | string | API path | `""` | AutoEQ file of the selected preset, e.g. `/.player/eq/HD 600.txt`. PUT loads its bands (rejected when the file is missing or holds no filter); `""` unlinks the file and keeps the bands. `PUT /api/eq` is the simpler way |

### Bluetooth

| Key | Type | Range / values | Default | Notes |
|---|---|---|---|---|
| `bt_last_device` | string | `aa:bb:cc:dd:ee:ff` or `""` | `""` | last headphones; `-` separators accepted, stored in lower case |
| `bt_last_name` | string | < 64 bytes | `""` | their name |
| `bt_sbc_xq` | bool | | `on` | allow SBC-XQ (dual channel, high bitpool) |
| `bt_auto_reconnect` | bool | | `on` | reconnect to the last headphones |

### Wi-Fi

| Key | Type | Range / values | Default | Notes |
|---|---|---|---|---|
| `wifi_ssid` | string | ≤ 32 bytes | `""` | network to join when `wifi_ap_mode` is off |
| `wifi_pass` | string | WPA2: 8..63 printable ASCII characters or 64 hex digits | | write-only: GET always returns `""`, PUT `""` keeps the stored password |
| `wifi_ap_mode` | bool | | `on` | own access point (`<device_name>-XXXX`) instead of joining `wifi_ssid`; a failed join falls back to the access point |
| `device_name` | string | 1..31 letters, digits and `-`, not at the ends | `player` | mDNS name: `http://<device_name>.local` |

### Display and controls

| Key | Type | Range / values | Default | Notes |
|---|---|---|---|---|
| `brightness` | int | 1..100 % | `60` | |
| `auto_brightness` | bool | | `on` | no effect in 0.1: there is no light sensor driver yet (Lite has no sensor) |
| `screen_timeout_s` | int | 0..3600 s | `15` | 0 = never |
| `theme` | enum | `dark`, `light`, `contrast` | `dark` | |
| `lang` | enum | `ru`, `en` | `ru` | language of the player's screen |
| `wheel_reverse` | bool | | `off` | reverse the wheel direction |
| `wheel_role` | enum | `volume`, `seek` | `volume` | what the wheel does on the Now playing screen |
| `hold_allows_volume` | bool | | `off` | the wheel changes the volume while HOLD is on |
| `headset_buttons` | bool | | `on` | react to headset buttons |
| `sleep_timer_default_min` | int | 0..600 min | `30` | 0 = off |

### System

| Key | Type | Range / values | Default | Notes |
|---|---|---|---|---|
| `auto_off_min` | int | 0..600 min | `20` | power off after this long paused or stopped, 0 = never |
| `scrobble_log` | bool | | `on` | write `.scrobbler.log` |
| `library_ignore_articles` | bool | | `off` | sort artists without "The", "A" |
| `first_boot_done` | bool | | `off` | the first-start wizard was completed |

## Equalizer

| Method | Path | Query / body | Response |
|---|---|---|---|
| GET | `/api/eq` | | `{"presets": ["HD 600", ...], "builtin": ["Flat", "Bass", ...], "active": "HD 600", "source": "file", "enabled": true}` |
| PUT | `/api/eq` | `{"active": "<name>" \| "", "enabled": true \| false, "source": "file" \| "builtin"}` | `{"ok": true, "active": "HD 600", "source": "file", "enabled": true}` |
| GET | `/api/eq/preset` | `name=...` | the AutoEQ text (`ParametricEQ.txt` format), `text/plain` |
| PUT | `/api/eq/preset` | `name=...`; body = AutoEQ text | `{"ok": true, "bands": 10}`, saved to `/.player/eq/<name>.txt` |
| DELETE | `/api/eq/preset` | `name=...` | `{"ok": true}` |

`presets` are the AutoEQ files in `/.player/eq`, sorted, without `.txt`. `builtin` are the presets inside the firmware. The selection and the on/off switch are independent, so `active` is reported also when `enabled` is false:

- `active`: the selected preset, `""` when none;
- `source`: `"file"` (an AutoEQ file is linked through `eq_preset_file`), `"builtin"` (a built-in preset), `"custom"` (bands set through the `dsp.eq.*` settings, or the linked file was deleted: its bands stay loaded under its name);
- `enabled`: `dsp.eq_enabled`.

`PUT /api/eq`:

- `{"active": "<name>"}` selects the preset and turns the equalizer on. The name is looked up as `/.player/eq/<name>.txt` first, then among the built-in presets; `"source"` restricts the lookup to one of them. A file preset sets `eq_preset_file` and loads its bands, a built-in one clears `eq_preset_file`. Add `"enabled": false` to select without turning it on. 404 when there is no such preset, 400 when the file holds no filter.
- `{"active": ""}` turns the equalizer off and keeps the selection.
- `{"enabled": true}` / `{"enabled": false}` switches the current selection on or off.

Preset names: 1..47 bytes of UTF-8, no `/ \ : * ? " < > |` or control characters, not starting with `.`, no trailing dot or space. The preset text must be UTF-8 with at least one filter line; bands beyond 10 are dropped (`bands` tells how many were kept). Saving the active preset again applies the new curve at once. Deleting the active preset unlinks the file; the curve keeps playing (`source` becomes `"custom"`).

## Files

| Method | Path | Query / body | Response |
|---|---|---|---|
| GET | `/api/files` | `path=/Music` (the card root when missing) | `{"path": "/Music", "entries": [{"name": "Album", "type": "dir"}, {"name": "01.flac", "type": "file", "size": 31457280}]}`; folders first, then by name; `"truncated": true` after 5000 entries |
| POST | `/api/upload` | `path=/Music/Album/01.flac`; raw body, `Content-Length` required | `{"ok": true, "size": N, "path": "/Music/Album/01.flac"}` |
| POST | `/api/mkdir` | `path=/Music/New` | `{"ok": true}`; parent folders are created, an existing folder is fine |
| POST | `/api/rename` | `from=/a.flac&to=/b.flac` | `{"ok": true}`; also moves between folders; the target folder must exist |
| DELETE | `/api/files` | `path=/Music/old.mp3` (`recursive=1` for a folder with content) | `{"ok": true}` |
| GET | `/api/download` | `path=/Music/01.flac` | the file with `Content-Length` and `Content-Disposition: attachment` |

- Uploads go to `<name>.part` and are renamed at the end, so a broken upload never leaves a half file; an existing file is replaced. Parent folders are created. 507 when the card is full.
- The card root, `/.player` itself and the library index `/.player/db` cannot be changed (403). Files and folders holding the track that plays are refused with 409 until playback stops.
- New names: valid UTF-8, no `/ \ : * ? " < > |` or control characters, not `.` / `..`, no trailing dot or space.
- 503 when no card is inserted.
- Uploads are slow over the ESP32 Wi-Fi (around 100–400 KB/s): fine for a couple of albums, use a card reader for a whole library.

## Library and scrobbles

| Method | Path | Body | Response |
|---|---|---|---|
| POST | `/api/library/rescan` | `{"full": false}` | `{"ok": true}`; progress in `GET /api/status` → `library`. `full: true` re-reads every tag, `false` only new and changed files. 503 without a card |
| GET | `/api/scrobbles` | | `.scrobbler.log` (Rockbox format) as `text/plain`, empty when nothing was played |
| DELETE | `/api/scrobbles` | | `{"ok": true}`, after a successful upload to ListenBrainz or Last.fm |

## System and update

| Method | Path | Body | Response |
|---|---|---|---|
| GET | `/api/system` | | see below |
| POST | `/api/ota` | raw `firmware.bin`, `Content-Length` required | `{"ok": true, "version": "0.2.0+lite"}`, then the player reboots into the new image |
| POST | `/api/reboot` | | `{"ok": true}`, the player restarts right after the answer |

`GET /api/system`: `{"firmware": "0.1.0+lite", "board": "lite-devkitc", "dac": "PCM5102A", "idf": "v6.1", "free_internal": N, "min_free_internal": N, "free_psram": N, "uptime_s": N, "project": "esp32-music-player", "built": "Sep 30 2026 12:00:00", "elf_sha256": "0123456789abcdef", "partition": "ota_0", "update_partition": "ota_1", "update_max_bytes": N}`.

OTA streams the image into the other OTA partition. Before the first flash write it checks the image header (ESP32 image, this chip, an application of this project, the same board tag after `+` or `.` at the end of the version, for example `+lite`) and refuses a wrong file with 400 and a message such as `this firmware is built for another board`; 413 when the image does not fit. Playback stops during the update. The new image boots in "pending verify" state and must pass its self-test, otherwise the bootloader returns to the old one. A second update before the reboot is 409.

## Static files

| Path | Content |
|---|---|
| `/`, `/index.html` | the single-page app |
| `/app.js`, `/style.css` | its script and style sheet |
| `/favicon.ico` | 404 (the page declares an empty icon) |
| any other path outside `/api/` | `index.html` (the app's router reads `location.hash`) |

The files are embedded into the firmware gzip-compressed (`gzip -9` at build time) and sent with `Content-Encoding: gzip`: about 27 KB instead of 76 KB. They carry `Cache-Control: no-cache` and an `ETag` that changes with every firmware build, so the browser revalidates with a cheap 304 and picks up a new web UI right after an update. Use `curl --compressed` to read them from the command line. `/api` without the slash is a JSON 404, not the page.
