# Building Lite from ready-made modules

Lite is built from an Espressif ESP32-DevKitC-VE board and AliExpress modules, without a custom PCB. You solder module headers and wires; the only SMD part is the SOT-23 transistor Q1 that powers the player from USB while charging. The estimate in [section 13.2 of the research](../../docs/RESEARCH.md#132-lite-из-модулей) puts the parts with a battery and a printed case at $35-45 per unit. The PCF8574 module, the 3.3 V regulator and the switches are not part of that estimate.

The pin map comes from the firmware, [`firmware/components/board/src/board_lite.c`](../../firmware/components/board/src/board_lite.c). If the table below and that file disagree, the file is right and this guide needs a fix. The wiring follows the pin map and has not been verified on hardware yet. Report differences with your modules through the "Hardware question" issue form.

Russian version: [README.md](README.md).

## Diagram

![Lite wiring diagram](wiring.svg)

The full-size diagram is [wiring.svg](wiring.svg). It is drawn by [wiring_svg.py](wiring_svg.py); after a pin map change, redraw it with `python hardware/lite/wiring_svg.py`.

Pin order on the modules differs between sellers. The diagram places module pins where the wires arrive, so wire by the pin names printed on your module.

## Parts

Prices come from section 13.2 of the research: AliExpress prices on 2026-09-30 for delivery to Vietnam. Search terms for every part are in [bom.csv](bom.csv).

| Part | Qty | What to check | Price, $ |
|---|---|---|---|
| Espressif ESP32-DevKitC-VE | 1 | ESP32-WROVER-E module with 8 MB flash and 8 MB PSRAM (N8R8). Boards with 4 MB flash, such as ESP32-WROVER-DEV and LilyGO T8, do not fit | 12.05-17.21 |
| GY-PCM5102 DAC module | 1 | PCM5102A chip, jumpers 1-4 on the back | 1.53 |
| TPA6132 headphone amplifier module | 1 | TPA6132A2 chip, input from the DAC, output to headphones | 0.67-1.09 |
| 2.0" IPS 240×320 ST7789 SPI display | 1 | 8 pins with a separate BLK backlight pin | 2.49-3.56 |
| microSD SPI module | 1 | 3.3 V type without a regulator or level shifter, see below | 0.18-0.57 |
| EC11 encoder on a KY-040 module | 1 | With the push switch | 0.72 for a bare EC11 |
| 6×6 mm push buttons | 6 | Pack of 20 | 0.56 |
| PCF8574 module | 1 | PCF8574, the PCF8574A has other addresses | not estimated |
| SS12D00 or similar slide switches | 2 | Power and HOLD | not estimated |
| MAX17048 module | 1 | Fuel gauge with SDA, SCL and CELL+ pins | 1.93 |
| TP4056 USB-C charger module | 1 | Preferably with DW01A protection and OUT+ / OUT− pads | 0.15-0.32 |
| Q1, D1, R1 | 1 each | P-MOSFET SOT-23 (AO3401, CJ2301), 1 A Schottky diode in a through-hole DO-41 package (1N5819), 100 kΩ resistor | 0.5-1 for the packs, estimate |
| 10 kΩ resistor | 1-3 | One pulls the expander INT up to 3.3 V; two more for MISO and CS if the card module has none | not estimated |
| 3.3 V regulator (U1) | 1 | 3.3 V buck-boost module, or an LDO with at most 0.25 V dropout at 500 mA | not estimated |
| PJ-307 3.5 mm jack | 1 | Pack of 5-10 | 0.55 |
| LiPo 1S 2500-3000 mAh | 1 | 7-9 mm thick, own protection board, JST PH connector | 10-13, estimate |
| 30 AWG wire, PETG for the case | | | about 3.5, estimate |
| microSD card, e.g. SanDisk Ultra 128 GB | 1 | A genuine card: fakes draw 2-5 mA in sleep | 10-15, estimate |

The research lists the LOLIN D32 Pro (card slot and charger on board) as a cheaper alternative, but its v2.0.0 schematic shows the older ESP32-WROVER. The Lite firmware targets chip revision v3 (`CONFIG_ESP32_REV_MIN_3` in `sdkconfig.defaults`). On a board from another maker, check the chip revision and flash size first with `esptool flash-id` (`flash_id` in esptool 4).

## Pin table

| Signal | GPIO | Module pin | Notes |
|---|---|---|---|
| 3.3 V supply | 3V3 | U1 output | Power input of the board, see "Power" |
| Ground | GND | every module | One common ground for the modules and the battery |
| Display SPI clock | IO18 | ST7789: SCL | SPI3 bus, 40 MHz |
| Display SPI data | IO23 | ST7789: SDA | |
| Display chip select | IO5 | ST7789: CS | |
| Display data/command | IO27 | ST7789: DC | |
| Display reset | EN | ST7789: RES | The panel resets together with the ESP32 |
| Display backlight | IO32 | ST7789: BLK | PWM, high = backlight on |
| Card SPI clock | IO14 | microSD: SCK | Own SPI2 bus, 20 MHz |
| Card data in | IO13 | microSD: MOSI | |
| Card data out | IO19 | microSD: MISO | 10 kΩ pull-up to 3V3 if the module has none |
| Card chip select | IO15 | microSD: CS | |
| I2S bit clock | IO26 | GY-PCM5102: BCK | |
| I2S word clock | IO25 | GY-PCM5102: LCK | |
| I2S data | IO33 | GY-PCM5102: DIN | |
| DAC soft mute | IO4 | GY-PCM5102: XMT | High = sound on; the XSMT jumper on the module stays open |
| DAC system clock | GND | GY-PCM5102: SCK | PCM5102A derives its clock from BCK with its PLL |
| Encoder A | IO34 | KY-040: CLK | Input-only pin, the pull-up is on the module |
| Encoder B | IO35 | KY-040: DT | Same |
| I2C data | IO21 | PCF8574: SDA, MAX17048: SDA | 400 kHz |
| I2C clock | IO22 | PCF8574: SCL, MAX17048: SCL | |
| Back | P0 | PCF8574, button to GND | Expander address 0x20 |
| Play/Pause | P1 | PCF8574, button to GND | |
| Previous track | P2 | PCF8574, button to GND | |
| Next track | P3 | PCF8574, button to GND | |
| Volume + | P4 | PCF8574, button to GND | |
| Volume − | P5 | PCF8574, button to GND | |
| HOLD | P6 | PCF8574, slide switch to GND | Contact closed = hold on |
| Encoder push | P7 | PCF8574, SW pin of the KY-040 | Select; the switch closes SW to GND |
| Expander interrupt | IO39 | PCF8574: INT | The 10 kΩ pull-up to 3V3 is required. This line wakes the player from sleep |
| BOOT button on the board | IO0 | DevKitC-VE | Works as Back |
| Battery voltage | IO36 | 100 kΩ / 100 kΩ divider from BAT+ | Only without a MAX17048 |
| Fuel gauge | | MAX17048: CELL+ | To BAT+, after the battery protection board |

IO12 stays unconnected. At boot this pin selects the flash voltage: a high level selects 1.8 V, and a WROVER-E with 3.3 V flash then does not boot. On a WROVER board IO16 and IO17 belong to the PSRAM, and D0-D3, CMD and CLK to the flash. TX and RX stay free for flashing and the log over USB. The 5V pin stays unconnected.

Lite has no headphone detect: IO39 carries the expander interrupt. The detect contact of the jack stays free, and pulling the plug does not pause playback.

## Modules

### GY-PCM5102 DAC

The back of the module has four jumpers with three pads each: the middle pad goes to the chip pin, the outer pads to ground (L) and to 3.3 V (H).

| Jumper | PCM5102A pin | Setting |
|---|---|---|
| 1 (H1L) | FLT, filter | L |
| 2 (H2L) | DEMP, de-emphasis | L |
| 3 (H3L) | XSMT, soft mute | open |
| 4 (H4L) | FMT, format | L, which is I2S |

The firmware drives XSMT through IO4. With jumper 3 soldered to H, a low level on IO4 shorts the GPIO output to 3.3 V, so remove the solder from jumper 3 before wiring.

Connect the SCK pin (labelled SCL on some modules) to ground: bridge the SCK pad on the front, or run a wire to GND. The PCM5102A then clocks itself from BCK. VIN takes 3.3 V from U1; the regulators on the module then run without headroom, and the chip itself is specified for 3.0-3.6 V.

The line output L, R and AGND goes to the amplifier input. The 3.5 mm jack on the DAC module stays unused: the PCM5102A expects a load of 1 kΩ or more and cannot drive headphones.

### TPA6132 amplifier

VCC and EN go to 3.3 V, which keeps the amplifier on. The TPA6132A2 has four gain settings: −6, 0, 3 and 6 dB. Set the jumpers to −6 dB, the lowest. At full scale the PCM5102A outputs 2.1 V RMS, about 1 V after −6 dB, while the TPA6132A2 delivers 25 mW into 16 Ω, about 0.63 V. Loud passages clip at maximum volume, so start with a −6 dB limit in "Settings → Sound → Volume limit" and raise it while there is no distortion.

The OUTL, OUTR and GND outputs go to the jack: left to the tip (T), right to the ring (R), ground to the sleeve (S).

### ST7789 display

VCC to 3.3 V, BLK to IO32. With BLK tied to 3.3 V the backlight stays on and draws up to 46 mA, which the research estimates at a third of the wired battery life. RES goes to the EN pin of the board. The display bus runs at 40 MHz; keep the SCL and SDA wires under 10 cm.

### microSD module

Use a module whose VCC pin feeds the card without a regulator. The common module with an AMS1117 regulator and a 74LVC125 buffer expects 5 V, and Lite has only 3.3 V; from 3.3 V that regulator gives the card less than 3 V and the card may fail. If the module has no 10 kΩ pull-ups on MISO and CS, add them to 3.3 V.

The card has its own SPI2 bus. IO12 cannot be used for it because that pin selects the flash voltage at boot, and the display uses SPI3 without sharing it with the card. Over SPI the card reads at about 1.5 MB/s, which is enough for WAV up to 24/96 and FLAC up to 24/192 in read speed. The CPU sets the decoding limit: FLAC 24/96 should work by estimate, 24/192 is not promised before bench tests.

### KY-040 encoder

The "+" pin of the module goes to 3.3 V. IO34 and IO35 are input-only, have no internal pull-ups and do not tolerate 5 V; the pull-ups to "+" are on the module.

The encoder switch SW goes to pin P7 of the PCF8574, like the other buttons. Some KY-040 modules pull SW up to "+" with resistor R1. The PCF8574 inputs are pulled up inside the chip anyway, so R1 does no harm and can stay. Do not wire the switch to IO12: that pin selects the flash voltage at boot, and a pull-up on it keeps the board from booting.

The firmware counts 4 counts per detent: it counts both edges of both channels, so an EC11 with 20 detents and 20 pulses per turn gives 80 counts for 20 detents. If the list moves one row only every second click, your encoder has 30 detents and 15 pulses per turn, which is 2 counts per detent: set `steps_per_detent = 2` in `board_lite.c`. The rotation direction is set in "Settings → Controls → Wheel direction".

### Buttons and PCF8574

Address 0x20 needs the A0, A1 and A2 jumpers on the ground side. A PCF8574A starts at 0x38 and does not work with this firmware. Each button goes between its pin P0-P5 and ground, and the encoder switch goes to P7. HOLD is a slide switch: the middle contact to P6, one outer contact to ground.

INT goes to IO39, with a 10 kΩ resistor from IO39 to 3.3 V: IO39 has no internal pull-up, and the PCF8574 INT output is open drain. The expander pulls INT low whenever one of its inputs changes. The firmware reads the buttons on that signal, and in deep sleep the same signal wakes the player: any button on the expander, the encoder push included, switches a powered-off player on. Without the INT wire the buttons respond with up to 0.1 s of delay, and only the EN button on the board starts a powered-off player. If INT is shorted to ground, the firmware logs it and polls the buttons every 10 ms.

### MAX17048 fuel gauge

SDA and SCL share the I2C bus with the PCF8574. CELL+ goes to the battery plus after its protection board, that is B+ or OUT+ of the charger module. VIN (supply of the I2C pull-ups) takes 3.3 V. ALRT stays free. Without a MAX17048 the firmware falls back to a 100 kΩ / 100 kΩ divider from BAT+ to ground with the midpoint on IO36; the divider drains about 20 µA from the battery and its readings depend on the load.

### Jack

Only three wires from the amplifier go to the jack: T, R and S. The detect contact of the PJ-307 stays free; Lite has no headphone detect.

## Power

The DevKitC-VE gets 3.3 V on its 3V3 pin from a separate regulator U1. The board's own linear regulator (AMS1117 class) needs about 1.1 V of headroom and cannot deliver 3.3 V from a 3.0-4.2 V LiPo. The 5V pin stays unused.

The chain: battery → TP4056 module → Q1 → switch SW1 → U1 → 3V3 pin and every module.

| Part | What it does |
|---|---|
| Battery | 1S LiPo with its own protection board. Sellers do not agree on connector polarity; check it with a multimeter before connecting |
| TP4056 | Charges from USB-C. The R_PROG resistor on the module sets the current: 1.2 kΩ gives 1 A. Inside a case 0.5-0.8 A is better: 2 kΩ (580 mA) or 1.66 kΩ (690 mA) charge 2500 mAh in 4-6 hours |
| Q1, D1, R1 | Load sharing. Without USB, R1 pulls the Q1 gate to ground, Q1 conducts and the player runs from the battery. With USB the gate sees 5 V, Q1 is off, the player runs from USB through D1, and the TP4056 sees only the battery current, so it can end the charge at the C/10 threshold |
| SW1 | Switch between VSYS and the U1 input. Charging works with the player off |
| U1 | 3.3 V for the board and modules, 500 mA peak or more: the ESP32 draws up to 350 mA during Wi-Fi transmit |

Two kinds of U1 work. A 3.3 V buck-boost module (TPS63020 class) holds 3.3 V over the whole battery range. An LDO with at most 0.25 V dropout at 500 mA (AP2112K-3.3 class) holds 3.3 V while the battery stays above about 3.55 V; below that the rail follows the battery down, and the WROVER-E datasheet allows operation from 3.0 V. A switching regulator may add a whine to the headphones. This noise has not been measured yet; if you hear it, use an LDO.

On a TP4056 module with protection, the battery goes to B+ and B−, the player to OUT+ and OUT−. A module without protection has no OUT pads: connect Q1 to B+ and rely on the battery's own protection board against deep discharge. A charger module with power path on an MCP73871 needs no Q1 and no SMD soldering, but the research has not tested one.

Flashing over USB requires SW1 off. The DevKitC-VE accepts one power source at a time: USB, the 5V pin or the 3V3 pin. With SW1 on and USB connected, the U1 output and the board regulator end up connected together. Q1 in SOT-23 is easy to solder onto a SOT-23 to DIP adapter.

## Assembly tips

- Test every module on a breadboard before soldering everything together.
- Keep the display SPI, card SPI and I2S wires under 10 cm. Run each module's ground as its own wire to a common point near the board.
- Keep wires, metal parts of the case and the battery away from the WROVER-E antenna at the edge of the module.
- Connect the battery through a JST PH connector so it can be replaced without soldering.
- Route the amplifier output and the jack wires away from U1 and the charger module.
- The power LED on the DevKitC-VE is lit whenever 3.3 V is present. You can remove it; the current of the LED and the rest of the board has not been measured yet.

## First power-on

1. Before connecting the DevKitC-VE, switch SW1 on and measure the U1 output: 3.2-3.4 V.
2. Switch SW1 off and check with a multimeter that 3V3 and GND are not shorted.
3. Check that nothing is connected to IO12 and that a 10 kΩ resistor sits between IO39 and 3V3.
4. Insert a card formatted as FAT32.
5. With SW1 off, connect the board over USB and flash the firmware from the browser as described in the [flashing guide](../../docs/guide/flashing.md).
6. Open a serial monitor at 115200 baud. After the reset the log shows the board name `lite-devkitc`.
7. The screen shows the splash screen. A white screen, wrong colours or a mirrored picture are covered in [troubleshooting](../../docs/guide/troubleshooting.md).
8. Press every button, the encoder push included, toggle HOLD, turn the encoder both ways.
9. Power the player off from the power menu (long press on PLAY) and switch it on with any button on the expander. If it does not start, check the INT wire and the resistor on IO39.
10. Connect headphones without wearing them, start a track at minimum volume and raise it step by step.
11. Unplug USB and switch SW1 on. "Settings → About → Battery" shows the charge in percent and the battery voltage.

## Sound quality

The PCM5102A with the TPA6132A2 has about 5.5 µV(A) of noise. On sensitive in-ear monitors around 120 dB SPL/V this is about 15 dB SPL, an audible hiss in quiet passages (calculation from [section 5.6 of the research](../../docs/RESEARCH.md#56-какие-наушники-потянет)). The amplifier delivers 25 mW into 16 Ω, enough for headphones of medium sensitivity at 16-32 Ω.

For in-ear monitors the project is developing the IEM audio board with a CS43131 for Pro: 0.55 µV of noise in the datasheet, a board target of 2 µV or less. It does not connect to Lite. The CS43131 needs a master clock (MCLK), and the classic ESP32 outputs it only on GPIO0, GPIO1 or GPIO3. On Lite these pins carry the BOOT button and the UART for flashing and the log, and the Lite firmware drives only the PCM5102A. The IEM board would need a separate Lite variant: MCLK on GPIO0, where the BOOT button now works as Back, two free pins for the RESET and INT of the audio board, and its own pin map file. The board is in development; see [hardware/pro](../pro/README.md).

The research estimates Lite at 15+ hours wired and 12+ hours over Bluetooth from a 2500 mAh battery (FLAC 16/44, screen off, Bluetooth SBC at 328 kbit/s). This is an estimate before measurement; a full discharge test will replace it.

## License

The diagram, the tables and this guide are licensed under [CERN-OHL-S-2.0](../../LICENSES/CERN-OHL-S-2.0.txt). The `wiring_svg.py` script is licensed under Apache-2.0.
