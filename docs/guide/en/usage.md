# Using the player

This guide matches firmware 0.1. What already works and what is planned is listed in the [README](../../../README.en.md#what-works-and-what-is-planned). Menu names below are the English interface texts; switch the language in "Settings → Display → Language".

Russian version: [../usage.md](../usage.md).

## Controls

A long press fires after 0.6 s. Holding a volume button repeats the step; holding Next or Previous seeks in 10-second steps.

| Action | Lite | Pro | Short press | Long press |
|---|---|---|---|---|
| Scroll | turn the encoder | turn the wheel | moves through a list, with acceleration and a large letter when turned fast | |
| Select | press the encoder | wheel centre | opens the item | action menu |
| Back | BACK button or BOOT on the board | wheel tilt up | one level back | main menu |
| Play/Pause | PLAY button | tilt down and the Play button on the side | pause and resume | power menu |
| Next | NEXT button | tilt right | next track; in a sorted list, jump to the next letter | fast forward |
| Previous | PREV button | tilt left | previous track; in a list, jump to the previous letter | rewind |
| Volume | VOL+ and VOL− | Vol+ and Vol− on the side | one volume step | repeated steps |
| Lock | HOLD switch | Hold switch | locks every button | |

The Pro layout comes from the draft pin map; the board itself is still in development.

On the "Now playing" screen the wheel changes the volume. Pressing the wheel switches it to seeking and back; the default is set in "Settings → Controls → Wheel in player". A long press of the wheel opens the quick menu: brightness, shuffle, repeat, equalizer, sleep timer, add to playlist, go to artist or album, and the "Signal path" screen.

With the screen off, Play, Next, Previous and the volume buttons work without turning it on. Other buttons turn the screen on first. With HOLD on, buttons do nothing; volume can be allowed in "Settings → Controls → Volume keys on hold".

A powered-off player starts with a button press. On Lite any button on the PCF8574 expander works, the encoder push included: the expander wakes the player through its INT line on IO39. The BOOT button on the board and turning the encoder do not start it. On Pro the buttons and the wheel tilts start it; they are on the expander too.

In Bluetooth mode the headphone buttons work: pause, next and previous track. The player sends its volume to the headphones as AVRCP absolute volume when the headphones support it.

## Menu

```
Player
├── Now playing
├── Music
│   ├── Shuffle all
│   ├── Artists → Albums → Tracks
│   ├── Albums
│   ├── All tracks
│   ├── Genres
│   ├── Folders
│   └── Recently added
├── Playlists             Favourites, saved queues, .m3u and .m3u8 files
├── Audiobooks
├── Queue
├── Bluetooth             find headphones, devices, codec, bitrate
└── Settings
    ├── Output mode       Wired, Bluetooth, Wi-Fi
    ├── Sound             equalizer, ReplayGain, crossfeed, gapless playback,
    │                     volume limit, start volume limit, SBC-XQ
    ├── Display           brightness, auto brightness (no effect in 0.1), screen off after,
    │                     theme, language
    ├── Controls          wheel direction, wheel in player, volume keys on hold, headset buttons
    ├── Sleep timer       15, 30, 45, 60, 90 or 120 minutes
    ├── Memory card       free space, update or rebuild the library, format to FAT32
    ├── Wi-Fi and web
    ├── Signal path       sample rate and bit depth at the DAC input, active processing
    ├── System            auto power off, resume on start, scrobble log,
    │                     sort without The and A, reconnect automatically, restart
    └── About             version, board, DAC, memory, battery, licenses
```

Auto brightness does nothing in firmware 0.1: there is no light sensor driver yet, and Lite has no sensor at all. Set the brightness by hand in "Settings → Display → Brightness".

A long press on an album, artist, track or folder opens the action menu: "Shuffle", "Play next", "Add to queue", "Add to playlist", "Go to artist", "Go to album". The items depend on what the cursor is on.

## Output modes

The mode is set in "Settings → Output mode". Modes run one at a time: the classic ESP32 does not have the internal RAM for Bluetooth, Wi-Fi and the interface together.

| Mode | What works | What is off |
|---|---|---|
| Wired | audio to the 3.5 mm jack at the file's native sample rate | Bluetooth and Wi-Fi |
| Bluetooth | audio to wireless headphones over A2DP | wired output and Wi-Fi |
| Wi-Fi | web interface: file upload, settings, equalizer, firmware update | audio |

Over the wire the file reaches the DAC without resampling. With the equalizer, ReplayGain, crossfeed and software volume off, samples arrive at the DAC input unchanged; the status bar and the "Signal path" screen show it. The PCM5102A on Lite has no volume control of its own, so there samples pass unchanged only at full volume.

## Bluetooth

1. Switch to Bluetooth mode: "Settings → Output mode → Bluetooth".
2. Put the headphones into pairing mode as their manual describes.
3. Open "Bluetooth → Find headphones" and pick the headphones in the list.
4. Once connected, the Bluetooth screen shows the headphone name, codec, bitpool and bitrate.

The player remembers the headphones and reconnects to the last ones when Bluetooth mode starts; turn this off in "Settings → System → Reconnect automatically". A long press on a device in the list offers "Connect", "Disconnect" and "Forget device".

By default the player tries SBC-XQ: dual channel with bitpool 38, which is 452 kbit/s. If the headphones reject that stream or the link drops within the first 20 seconds, the player falls back to regular SBC at 328 kbit/s and remembers this for those headphones. After 30 seconds of a running SBC-XQ stream the player marks the headphones as SBC-XQ capable. "Settings → Sound → SBC-XQ, higher bitrate" turns SBC-XQ off entirely.

SBC and SBC-XQ are lossy. Files above 48 kHz are downsampled to 44.1 or 48 kHz for Bluetooth. The Bluetooth code follows the ESP-IDF 6.1 documentation and has not been tested with headphones yet. Please report headphones that work or fail in the issues.

## Web interface

1. Switch to Wi-Fi mode: "Settings → Output mode → Wi-Fi".
2. Open "Settings → Wi-Fi and web". It shows the network name, password and address.
3. Connect a phone or computer to the player's network and open `http://player.local` or `http://192.168.4.1`.

By default the player opens its own hotspot named like `player-XXXX` with an 8-digit password. To make the player join a home network, enter it in the "Settings" section of the web interface.

| Section | Contents |
|---|---|
| Now playing | track, pause, skip, volume, seek |
| Files | card folders: upload, new folder, rename, delete, download |
| Library | library rescan |
| Equalizer | AutoEQ profiles: upload, select, delete |
| Settings | every player setting, Wi-Fi included |
| Scrobbles | the `.scrobbler.log`: download and clear |
| System | version, board, memory, restart, firmware update |

The ESP32 writes to the card over Wi-Fi at about 100-400 KB/s. That is fine for a couple of albums; copy a whole library through a card reader. The web interface has no password: in hotspot mode the network is protected by the Wi-Fi password, and on a home network every device of that network can reach it. Details are in [SECURITY.md](../../../SECURITY.md).

## Equalizer and AutoEQ

The equalizer is parametric with up to 10 bands, computed in float32. Profiles for specific headphones come from the [AutoEQ](https://github.com/jaakkopasanen/AutoEq) database of more than 6000 models.

1. Find your headphones in the [results](https://github.com/jaakkopasanen/AutoEq/tree/master/results) folder of the AutoEQ repository or on [autoeq.app](https://autoeq.app).
2. Download the `... ParametricEQ.txt` file. It holds a `Preamp` line and filters like `Filter 1: ON PK Fc 105 Hz Gain -2.4 dB Q 0.70`.
3. Put the file on the card into `/.player/eq/`, named after the model, for example `/.player/eq/Sennheiser HD 600.txt`. The file name without `.txt` becomes the preset name. Alternatively, upload the file in the "Equalizer" section of the web interface.
4. On the player, choose the profile in "Settings → Sound → Equalizer → Preset" and turn the equalizer on.

From a profile with more than 10 filters the player takes the first 10. The preamp from the `Preamp` line prevents clipping; adjust it on the equalizer screen if needed.

## Memory card

The card must be FAT32. Windows does not format cards above 32 GB as FAT32 with its own tools; the player does it in "Settings → Memory card → Format to FAT32", which erases the whole card. exFAT is not supported in 0.1.

Music can live in any folders. The library is built from tags, and "Folders" shows the card as it is. File names and tags in Cyrillic are read in UTF-8, UTF-16 and CP1251.

```
/                        music in any folders, .cue files next to the audio
├── Playlists/           .m3u and .m3u8 playlists
├── update/firmware.bin  firmware update from the card
└── .player/             the player's own folder
    ├── settings.ini     settings, a "key = value" text file
    ├── db/              library index
    ├── eq/              AutoEQ profiles
    ├── favorites.m3u8   Favourites
    ├── queue.m3u8       saved queue
    ├── bt_devices.txt   headphones and their SBC-XQ result
    └── .scrobbler.log   scrobble log in the Rockbox format
```

Settings and the index live on the card: during playback the player does not write to the internal flash. Settings survive reflashing. If the index gets damaged, "Settings → Memory card → Rebuild library" recreates it.

## Formats

| Format | Extensions | In firmware 0.1 |
|---|---|---|
| FLAC | `.flac` | yes, 16 and 24 bit; FLAC 24/96 should work by estimate, 24/192 is not promised before bench tests |
| WAV | `.wav` | yes, 8-32 bit and float, WAVE_FORMAT_EXTENSIBLE, RF64 |
| AIFF, AIFC | `.aif`, `.aiff`, `.aifc` | yes |
| MP3 | `.mp3` | yes, gapless from the LAME header |
| Ogg Vorbis | `.ogg` | yes |
| DSD | `.dsf`, `.dff` | the decoder outputs DoP; DoP needs a DAC that accepts it, and the PCM5102A of Lite does not play DSD |
| CUE | `.cue` | yes, UTF-8 and CP1251 |
| Playlists | `.m3u`, `.m3u8` | yes |
| AAC, ALAC, Opus, WavPack | `.m4a`, `.m4b`, `.opus`, `.wv` | planned |

Tracks play without gaps where the format allows it. ReplayGain comes from track or album tags; the mode is in "Settings → Sound → ReplayGain". Files with DRM and MQA decoding are not supported.

## Battery

- By the research estimate the lit screen adds 0.13-0.22 W, as much as all of the wired playback on Pro. The screen timeout is in "Settings → Display"; the shorter it is, the longer the player runs.
- Wired playback draws the least. Bluetooth draws about twice as much by estimate, Wi-Fi more still: run updates and uploads on the charger.
- On pause in Wired mode the player stops the DAC clocks, and the CPU sleeps between button polls. "Settings → System → Auto power off" turns the player off after 5 to 60 minutes paused or stopped. In Wi-Fi mode it stays on while a device is connected to its hotspot or the web interface was used in the last 2 minutes.
- The sleep timer stops playback after the chosen time.
- The MAX17048 gauge reports the charge in percent. Lite without it estimates the charge from the voltage of the divider on IO36, and those numbers depend on the load.
- The research estimates Lite at 15+ hours wired and 12+ hours over Bluetooth on 2500 mAh, and Pro at 30+ and 18+ hours. Both are estimates before measurement; a full discharge test will replace them.
