# Flashing and updates

The board gets its first firmware over a USB cable: from the browser, with esptool, or from source with `idf.py`. Later updates can go over Wi-Fi from the player's web interface or through a file on the memory card. Building Lite and wiring the modules is covered in [hardware/lite](../../../hardware/lite/README.en.md).

Russian version: [../flashing.md](../flashing.md).

## Which file you need

Files are attached to the [releases](https://github.com/olerast67/esp32-music-player/releases). Replace `0.1.0` below with the version number.

| File | When to use it |
|---|---|
| `esp32-music-player-0.1.0-lite-full.bin` | Lite: complete image over USB, written at address `0x0` |
| `esp32-music-player-0.1.0-pro-full.bin` | Pro rev A: the same for the 16 MB flash board |
| `esp32-music-player-0.1.0-lite-app.bin`, `...-pro-app.bin` | Updates over Wi-Fi or from the card |
| `esp32-music-player-0.1.0-web-flasher.zip` | The browser flashing page with the images, to run on your own computer |
| `esp32-music-player-0.1.0-lite.elf`, `...-pro.elf` | Symbols for decoding crash dumps, for developers |
| `SHA256SUMS.txt` | Checksums of all files |

The `-full.bin` image contains the bootloader, the partition table, the OTA data and the firmware. It does not work for Wi-Fi or card updates; those take the `-app.bin` file only.

The `-full.bin` image is written from address `0x0` in one piece, and the gaps between its parts are filled with `0xFF` bytes. So every USB write, from the browser or with esptool, erases the NVS partition of the internal flash, which holds the Bluetooth pairing keys. Settings, the library, the queue and the headphone list `/.player/bt_devices.txt` live on the card and stay. After the write the player tries to reconnect to the last headphones, and that fails until they are paired again: open Bluetooth, long-press the headphones in the list, choose "Forget device", put the headphones into pairing mode and pick them in "Find headphones".

Before flashing over USB, switch the battery off with the player's power switch. The DevKitC-VE accepts power from one source at a time, and USB powers it while flashing.

## From the browser

Browser flashing uses ESP Web Tools in Chrome and Edge on a Windows, macOS or Linux computer. The ESP Web Tools page lists Firefox too; flashing from it has not been tested yet. Phones, iPhone and iPad cannot flash the board.

The flashing page is published on GitHub Pages at `https://olerast67.github.io/esp32-music-player/` when Pages is enabled for the repository. The settings it needs are listed in [web-flasher/README.md](../../../web-flasher/README.md): without a `v*` tag rule in the `github-pages` environment, a release does not update the page. If the page is not available, run it yourself:

1. Download `esp32-music-player-0.1.0-web-flasher.zip` from the release and unpack it.
2. Run `python -m http.server 8000` in the page folder.
3. Open `http://localhost:8000` in Chrome or Edge. Web Serial works only on HTTPS and on localhost, so opening `index.html` by double click does not work.

On the page:

1. Connect the board with a USB data cable.
2. Press "Install Lite" or "Install Pro" and pick the port. On the DevKitC-VE it is called CP210x or USB to UART.
3. The page offers to erase the whole flash. Accept for the first install; for an update you may decline. The Bluetooth pairings are erased either way, see "Which file you need".
4. Writing takes 1-2 minutes, then the board restarts.

If no port shows up, install the CP210x driver from Silicon Labs on Windows and check the cable: charge-only cables carry no data.

## With esptool

Install esptool with `python -m pip install esptool`. esptool 5 spells commands with a hyphen (`write-flash`, `erase-flash`); esptool 4 uses underscores (`write_flash`, `erase_flash`) and the program is called `esptool.py`.

```bash
# port on Windows like COM5, on Linux /dev/ttyUSB0, on macOS /dev/cu.SLAB_USBtoUART or /dev/cu.usbserial-*
esptool --chip esp32 --port COM5 --baud 921600 write-flash 0x0 esp32-music-player-0.1.0-lite-full.bin
```

Writing the `-full.bin` already removes the Bluetooth pairings. A full erase before writing also removes the last crash dump: the dump partition is the last one in the flash layout, outside the image.

```bash
esptool --chip esp32 --port COM5 erase-flash
```

If esptool cannot connect, hold the BOOT button on the board, press and release EN, release BOOT and run the command again.

## From source

Installing ESP-IDF and building the firmware is described in [building-firmware.md](../building-firmware.md) (in Russian; the commands are the same). Flashing and the serial monitor:

```bash
cd firmware
idf.py -B build-lite -DSDKCONFIG=build-lite/sdkconfig "-DSDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.defaults.lite" -p COM5 flash monitor
```

For Pro replace `lite` with `pro`. Ctrl+] closes the monitor.

## First boot

1. The screen shows the splash screen, then the main menu.
2. Without a card the player shows "No memory card". The card must be FAT32. If it cannot be read, the select button on the "The card cannot be read" screen formats it as FAT32, which erases everything on it.
3. With a card the player starts scanning the library. The progress is shown in "Settings → Memory card".
4. On Pro, the first boot offers to burn the 3.3 V flash-voltage eFuse, which SDMMC 4-bit card access needs. Burning is irreversible and is confirmed with the select button. Lite has no such step because its card is on SPI.
5. The interface language is in "Settings → Display → Language".

The boot log goes to the USB port at 115200 baud. It shows the board name (`lite-devkitc` or `pro-rev-a`) and module initialisation errors.

## Updating over Wi-Fi

1. Switch to Wi-Fi mode: "Settings → Output mode → Wi-Fi". Bluetooth audio is off in this mode.
2. Open `http://player.local` in a phone or computer browser, or `http://192.168.4.1` in hotspot mode. The network name and hotspot password are shown in "Settings → Wi-Fi and web".
3. In the "System" section, under "Firmware update", choose the `-app.bin` file of your board and press "Install".
4. The player writes the image into the second slot and restarts.

Before writing, the player checks that the file is an ESP32 image of this project, built for this board. The image version ends with the board name, for example `0.2.0+lite`. The player does not write an image of the other board: the server answers 400 `this firmware is built for another board`, and the old firmware stays.

The new firmware boots in verification mode. If it fails its self-test after the restart, the bootloader returns to the previous version. Run Wi-Fi updates on the charger: Wi-Fi mode draws 0.45-0.65 W by the research estimate.

## Updating from the card

1. Copy the `-app.bin` file of your board into a folder `update` in the card root under the name `firmware.bin`, which gives `/update/firmware.bin`.
2. Insert the card and restart the player.
3. The player checks the image, writes it into the second slot and restarts into the new version. The installed file is renamed to `firmware.bin.done`.

A file built for the other board, or unfit for another reason, is not installed. The player renames it to `firmware.bin.bad` and shows "The update file does not fit this player".

Rollback after a failed self-test works as for Wi-Fi updates.

## Checking files

```bash
# Linux and macOS
sha256sum -c SHA256SUMS.txt --ignore-missing
# Windows PowerShell
Get-FileHash .\esp32-music-player-0.1.0-lite-full.bin -Algorithm SHA256
```

Compare the PowerShell hash with the line for that file in `SHA256SUMS.txt`.
