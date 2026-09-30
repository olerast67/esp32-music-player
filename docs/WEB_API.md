# Web API

The player serves its web interface and this JSON API in Wi-Fi mode (`http://player.local` or `http://192.168.4.1` in access point mode). All paths in the API are relative to the music root on the card (`/sdcard`). Paths containing `..` are rejected. Strings are UTF-8. Errors return a non-2xx status with `{"error": "message"}`.

The firmware side lives in `firmware/components/net`, the browser side in `firmware/components/web/www`.

## Status and player

| Method | Path | Body / query | Response |
|---|---|---|---|
| GET | `/api/status` | | `{"player": {...}, "battery": {...}, "storage": {...}, "wifi": {...}, "version": "0.1.0"}` |
| POST | `/api/player` | `{"cmd": "toggle" \| "play" \| "pause" \| "next" \| "prev" \| "stop" \| "volume" \| "seek", "value": number}` | `{"ok": true}` |

`player` object: `state` ("stopped", "playing", "paused"), `title`, `artist`, `album`, `position_ms`, `duration_ms`, `volume_db`, `codec`, `sample_rate`, `bits`, `bitperfect`, `queue_index`, `queue_length`, `shuffle`, `repeat` ("off", "all", "one").

`volume` takes dB (`-60..0`), `seek` takes milliseconds.

## Settings

| Method | Path | Body | Response |
|---|---|---|---|
| GET | `/api/settings` | | flat object `{"key": "value", ...}` with every key from `settings_key_at()` (values are strings, as in `settings.ini`) |
| PUT | `/api/settings` | `{"key": "value", ...}` (any subset) | `{"ok": true, "rejected": ["bad.key"]}` |

The Wi-Fi password key is write-only: GET returns it as an empty string.

## Files

| Method | Path | Query / body | Response |
|---|---|---|---|
| GET | `/api/files` | `path=/Music` | `{"path": "/Music", "entries": [{"name": "Album", "type": "dir"}, {"name": "01.flac", "type": "file", "size": 31457280}]}` |
| POST | `/api/upload` | `path=/Music/Album/01.flac`; raw body, `Content-Length` required | `{"ok": true, "size": N}`. Parent folders are created. The file is written to `<name>.part` and renamed at the end, so a broken upload never leaves a half file |
| POST | `/api/mkdir` | `path=/Music/New` | `{"ok": true}` |
| POST | `/api/rename` | `from=/a.flac&to=/b.flac` | `{"ok": true}` |
| DELETE | `/api/files` | `path=/Music/old.mp3` (`recursive=1` for folders) | `{"ok": true}` |
| GET | `/api/download` | `path=/Music/01.flac` | raw file, `Content-Disposition: attachment` |

Uploads are slow over the ESP32 Wi-Fi (around 100–400 KB/s): fine for a couple of albums, use the USB card reader or the card itself for a whole library.

## Library, equalizer, scrobbles

| Method | Path | Body | Response |
|---|---|---|---|
| POST | `/api/library/rescan` | `{"full": false}` | `{"ok": true}` (progress via `/api/status` → `library.scanning`, `library.files_seen`) |
| GET | `/api/eq` | | `{"presets": ["Sennheiser HD 600", ...], "active": "Sennheiser HD 600"}` |
| GET | `/api/eq/preset` | `name=...` | AutoEQ text (`ParametricEQ.txt` format) |
| PUT | `/api/eq/preset` | `name=...`; body = AutoEQ text | `{"ok": true, "bands": 10}` (saved to `/.player/eq/<name>.txt`) |
| DELETE | `/api/eq/preset` | `name=...` | `{"ok": true}` |
| GET | `/api/scrobbles` | | `.scrobbler.log` (Rockbox format) as text |
| DELETE | `/api/scrobbles` | | `{"ok": true}` (after a successful upload to ListenBrainz or Last.fm) |

## System and update

| Method | Path | Body | Response |
|---|---|---|---|
| GET | `/api/system` | | `{"firmware": "0.1.0", "board": "lite-devkitc", "dac": "PCM5102A", "idf": "v6.1", "free_internal": N, "free_psram": N, "uptime_s": N}` |
| POST | `/api/ota` | raw `firmware.bin`, `Content-Length` required | `{"ok": true}`, then the player reboots into the new image. The new image must pass its self-test on first boot or the bootloader rolls back |
| POST | `/api/reboot` | | `{"ok": true}` |

## Static files

`GET /` → `index.html`, `GET /app.js`, `GET /style.css`. Everything else under `/api/` is JSON. Other paths return `index.html` (single-page app).
