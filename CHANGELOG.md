# Changelog

All notable changes to this project are documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html). Versions before 1.0.0 may change settings files and APIs between minor releases.

## [0.1.0] - Unreleased

The first public version. The list below is the scope of 0.1.0; the firmware has not been tested on hardware yet, and the Pro board exists only as a draft pin map.

### Added

- Playback of FLAC, WAV (8-32 bit integer and float, WAVE_FORMAT_EXTENSIBLE, RF64), AIFF and AIFC, MP3 and Ogg Vorbis.
- DSD files (DSF, DFF) converted to DoP64 for DACs that accept DoP. The PCM5102A of the Lite build does not.
- Gapless playback, including MP3 with LAME/Xing encoder delay and padding.
- ReplayGain in track, album and auto modes with preamp and clipping prevention.
- 10-band parametric equalizer in float32 with import of AutoEQ `ParametricEQ.txt` profiles from `/.player/eq/` or through the web interface.
- Crossfeed, limiter, volume limit and start volume.
- Wired output over I2S at the native sample rate of the file up to 192 kHz, with processing bypass for unchanged samples up to the DAC input.
- Bluetooth output as an A2DP source: SBC with an SBC-XQ attempt (dual channel, bitpool 38, 452 kbit/s) and automatic fallback to SBC 328 kbit/s remembered per headphone, codec and bitrate on screen, AVRCP absolute volume and headphone buttons.
- Music library index on the memory card with incremental scans: artists, albums, tracks, genres, recently added, audiobooks, folders.
- Tags from ID3v1, ID3v2, Vorbis comments, RIFF INFO and MP4, with CP1251 detection for old Russian tags.
- Playlists in M3U and M3U8, CUE sheets, Favourites, queue with play next and add to queue, shuffle, repeat, resume on start.
- `.scrobbler.log` in the Rockbox format.
- User interface on LVGL 9 for a 320×240 screen with wheel and buttons: dark, light and high-contrast themes, Russian and English, Inter font with Cyrillic and Vietnamese.
- Wi-Fi mode with the player's own hotspot or a home network, `player.local` over mDNS, a web interface and a JSON API ([docs/WEB_API.md](docs/WEB_API.md)) for playback, files, library, equalizer, settings, scrobbles and system information.
- Firmware update over Wi-Fi and from `/update/firmware.bin` on the card, with rollback when the new image fails its self-test.
- Settings, library and queue stored on the memory card.
- Boards: Lite (ESP32-DevKitC-VE with modules, 8 MB flash; the buttons and the encoder push sit on a PCF8574 expander whose INT line also wakes the player) and a draft pin map for Pro rev A (16 MB flash, CS43131 audio board).
- Host build of the core and UI with unit tests, AddressSanitizer and UBSan, a UI simulator that renders screenshots, and a mock of the web API.
- Licensing: Apache-2.0 firmware, CERN-OHL-S-2.0 hardware, CC BY-SA 4.0 documentation, REUSE annotations and a scanner for forbidden licenses.
- CI for host tests, firmware builds of both boards with an app size check, license checks and releases with merged images, app images, a file with the third-party notices and license texts, and a browser flasher based on ESP Web Tools. The firmware version comes from the git tag (`-DPLAYER_VERSION`), and the release tool checks it in every image.
- Documentation: Lite wiring guide with diagram and BOM, flashing, building, usage, FAQ and troubleshooting guides.

[0.1.0]: https://github.com/olerast67/esp32-music-player/releases/tag/v0.1.0
