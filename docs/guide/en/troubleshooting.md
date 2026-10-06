# Troubleshooting

The boot log shows the cause of most problems. Connect the board over USB with the battery switched off and open a serial monitor at 115200 baud: `idf.py -p COM5 monitor` from the ESP-IDF environment or any terminal program. If nothing below matches, open an issue with the "Bug report" form and attach the log.

Russian version: [../troubleshooting.md](../troubleshooting.md).

## The board does not boot

| Log | Cause | What to do |
|---|---|---|
| `flash read err`, `invalid header` right after reset | IO12 is high at boot, the ESP32 selected 1.8 V flash | On Lite nothing connects to IO12. The encoder switch goes to P7 of the PCF8574 expander; remove any wire and pull-up from IO12 |
| `Brownout detector was triggered` | The 3.3 V rail sags | See "Resets and brownouts" |
| a message about chip revision below v3.0 | An old ESP32 or an ESP32-WROVER without the E | The firmware targets revision v3 (`CONFIG_ESP32_REV_MIN_3`); use an ESP32-WROVER-E board |
| PSRAM errors, `spiram` | A board without PSRAM or with 1.8 V PSRAM | You need a WROVER-E module with 8 MB PSRAM; WROOM modules have none |
| the bootloader complains about flash size | Flash smaller than 8 MB | Lite needs 8 MB, Pro 16 MB; `esptool flash-id` shows the size |
| boot loops with a `Guru Meditation` dump | A firmware bug | Open an issue with the log and the version; the dump is decoded with the ELF file from the release |

## Resets and brownouts

During Wi-Fi transmit the ESP32 draws peaks up to 350 mA, and Bluetooth playback peaks reach 190-220 mA according to the ESP-FAQ. If the regulator or the wires cannot deliver that, the 3.3 V rail sags and the brownout detector fires.

- Regulator U1 must deliver at least 500 mA. 250 mA LDO modules such as HT7333 or MCP1700 are too weak.
- Run 3.3 V and ground from U1 to the board with wires thicker than the signal wires, under 10 cm.
- Add a 100-470 µF capacitor next to the 3V3 pin.
- With a nearly empty battery an LDO stops holding 3.3 V below about 3.55 V on the cell. Charge the battery or use a buck-boost module.
- Switch SW1 off while flashing over USB: two power sources on the board pins interfere.

## No card or the card cannot be read

1. The card must be FAT32 with a single partition. Windows does not format cards above 32 GB as FAT32 with its own tools; the player does: "Settings → Memory card → Format to FAT32". Formatting erases everything on the card.
2. The player in version 0.1 does not read exFAT or NTFS.
3. Check the module type. A module with an AMS1117 regulator and a 74LVC125 expects 5 V and from 3.3 V may not power the card properly. Use a 3.3 V module without a regulator.
4. Check the wires: SCK to IO14, MOSI to IO13, MISO to IO19, CS to IO15. If the module has no 10 kΩ pull-ups on MISO and CS, add them to 3.3 V.
5. If the card works only sometimes, lower the bus clock: change `freq_khz` in `firmware/components/board/src/board_lite.c` from 20000 to 10000 and rebuild.
6. Fake cards lose files and draw 2-5 mA in sleep. Test the card with H2testw or F3.

## Display

| Symptom | What to check |
|---|---|
| White or black screen | Wires SCL (IO18), SDA (IO23), CS (IO5), DC (IO27), RES to EN, VCC |
| The screen is dark but something shows at an angle | BLK on IO32; brightness in "Settings → Display → Brightness" |
| The backlight stays on when the screen should be off | BLK is tied to 3.3 V instead of IO32 |
| Inverted colours | `invert_colors` in `board_lite.c` |
| Mirrored or rotated picture | `swap_xy`, `mirror_x`, `mirror_y` in `board_lite.c` |
| Shifted picture with a garbage stripe at an edge | `x_gap` and `y_gap` in `board_lite.c`; some panels need an offset |

If your display module needed other values, post them in an issue with a link to the module.

## Hiss and noise in the headphones

- The PCM5102A with the TPA6132A2 on Lite has about 5.5 µV(A) of noise. On sensitive in-ear monitors this hiss is audible in quiet passages, and firmware cannot remove it. For such headphones the project is developing the IEM audio board with a CS43131 for Pro; it does not connect to Lite.
- Set the amplifier to its lowest gain of −6 dB and keep the player volume higher. The amplifier amplifies the DAC noise together with the signal, so a low gain gives less hiss.
- A whine that changes with CPU load or while charging comes through the supply. Check whether it disappears without the USB cable. Route the amplifier and jack wires away from U1 and the charger module, and give the amplifier and DAC grounds their own wire to the common point.
- A switching U1 may produce a whine. Try an LDO.
- Hum while connected to a computer over USB usually comes from a ground loop through the computer. It should be absent on battery.

## No sound or distortion on the wired output

- Check the output mode: "Settings → Output mode → Wired".
- Headphones go to the jack after the TPA6132 amplifier. The jack on the DAC module cannot drive headphones.
- IO4 drives XSMT: jumper 3 (H3L) on the back of the GY-PCM5102 must stay open. FLT, DEMP and FMT must be set to L.
- The SCK pin of the DAC module must be grounded, or the PCM5102A may fail to lock to the clock.
- Distortion on loud passages at maximum volume is amplifier clipping. Lower "Settings → Sound → Volume limit" to −6 dB.
- If only one channel plays, check the ground between the DAC, the amplifier and the jack.

## Bluetooth does not connect

1. Switch to Bluetooth mode: "Settings → Output mode → Bluetooth". Bluetooth is off in the other modes.
2. Disconnect the headphones from your phone or turn off Bluetooth on the phone. Many headphones reconnect to the last device and do not show up in a search.
3. Put the headphones into pairing mode as their manual describes, often a long press of the power button.
4. If the headphones were paired before, select them in the list, long press, "Forget device", and pair again. Do the same after every USB write of the firmware: the `-full.bin` image erases the pairing keys in the internal flash, while the headphone list on the card stays and the player tries to connect with the old keys. Wi-Fi and card updates keep the keys.
5. For a test, bring the headphones closer: the case, the battery and a hand near the ESP32 antenna reduce the range.

## Bluetooth stutters or drops

- The player first tries SBC-XQ at 452 kbit/s. If the link drops within the first 20 seconds, it falls back to SBC at 328 kbit/s and remembers this for those headphones.
- If the headphones accept SBC-XQ but stutter at a distance, turn SBC-XQ off in "Settings → Sound → SBC-XQ, higher bitrate".
- The per-headphone result is stored on the card in `/.player/bt_devices.txt`. To make the player test SBC-XQ again, delete the line of those headphones from the file.
- Some headphones accept a bitpool of 37 at most, for example the Samsung Gear IconX, and SBC-XQ does not work with them. The player uses regular SBC for them.
- The library scan pauses when the buffer runs low, but the first scan of a large card is better done in wired mode.

## USB flashing fails

| Symptom | What to do |
|---|---|
| No port appears | A data cable; the Silicon Labs CP210x driver on Windows; another USB port without a hub |
| The browser does not see the device | Desktop Chrome or Edge; a page on HTTPS or `http://localhost`; phones cannot flash from a browser |
| `Failed to connect to ESP32` | Hold BOOT, press EN, release BOOT, start writing again |
| `Permission denied` on Linux | `sudo usermod -aG dialout $USER`, then log out and in again |
| Writing stops halfway | `--baud 460800` instead of 921600, another cable, SW1 off |
| The board stays silent after writing | Full erase with `esptool --chip esp32 erase-flash`, then write the `-full.bin` image at `0x0` again |

## Buttons and encoder

- The list moves one row only every second encoder click: the encoder has 30 detents and 15 pulses per turn. Set `steps_per_detent = 2` in `board_lite.c`.
- The encoder push does nothing: the SW wire goes to P7 of the PCF8574 expander. IO12 stays free on Lite.
- The list scrolls the wrong way: "Settings → Controls → Wheel direction".
- The encoder skips steps: check the pull-ups on CLK and DT (the KY-040 has them) and that the module's "+" pin gets 3.3 V.
- Buttons on the expander do nothing: the module must be a PCF8574 at address 0x20. PCF8574A addresses start at 0x38.
- A powered-off player does not start from a button: the expander INT goes to IO39, with a 10 kΩ resistor between IO39 and 3.3 V. `expander INT on GPIO39 stays low` in the log means INT is shorted to ground or the resistor is missing. The BOOT button and turning the encoder do not start the player.
- The player is always locked: the HOLD switch connects P6 to ground in the "hold" position; check which way it is wired.

## Wi-Fi and the web interface

- `player.local` does not open everywhere: some Android phones do not resolve `.local` names. Use the IP address from "Settings → Wi-Fi and web"; in hotspot mode it is `192.168.4.1`.
- A phone leaves the player's hotspot because it has no internet. Tell the phone to stay on that network.
- File uploads run at 100-400 KB/s. A large library is faster to copy with a card reader.

## Library and tags

- Russian tags in old MP3 files are CP1251 without an encoding mark. The player detects such tags itself. If a title still looks wrong, rewrite the tags in UTF-8 with a tag editor such as Mp3tag or Picard.
- New files appear after a library update: "Settings → Memory card → Update library" or the button in the web interface.
- If lists show stale or missing tracks, run "Rebuild library".

## Battery

- The charge percentage right after connecting the battery is rough: the MAX17048 refines it as the player runs.
- Charging never finishes while the player runs on USB: without Q1 and D1 the TP4056 sees the player's current and never reaches the end-of-charge threshold. The load sharing circuit is described in [hardware/lite](../../../hardware/lite/README.en.md#power).
- If the TP4056 module overheats inside the case, lower the charge current to 0.5-0.8 A with the R_PROG resistor.
