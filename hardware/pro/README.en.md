# Pro board with a swappable audio board

Status: draft. There is no schematic or layout yet. This page describes the concept from the [research](../../docs/RESEARCH.md) (in Russian); the draft pin map is in [`firmware/components/board/src/board_pro.c`](../../firmware/components/board/src/board_pro.c) and will change with the board. CI builds the Pro firmware so that code for this board keeps compiling.

Russian version: [README.md](README.md).

## Parts of the design

Pro consists of a main board and an audio board on one connector. The audio board can be replaced without replacing the main board. The audio boards do not connect to Lite: the CS43131 and CS43198 need an MCLK, the classic ESP32 outputs it only on GPIO0, GPIO1 or GPIO3, and on Lite these pins carry the BOOT button and the UART ([details](../lite/README.en.md#sound-quality)).

| Block | Decision |
|---|---|
| Microcontroller | ESP32-WROVER-E-N16R8: 16 MB flash, 8 MB PSRAM, flash layout `partitions/16mb.csv` |
| Display | 2.0" 320×240 IPS HS20HS072RX with ST7789 on an FPC connector, SPI3 at 40 MHz |
| Controls | ALPS RKJXT1F42001 mechanical wheel with 4 tilt directions and a centre press, Vol+, Vol− and Play buttons, Hold switch, CTIA headset buttons |
| Memory card | microSD over SDMMC 4-bit; before first use the firmware burns the 3.3 V flash-voltage eFuse after a button confirmation |
| USB-C | CH334P hub with a GL823K card reader (behind a TS3A27518E multiplexer) and a CH340C USB-UART with auto reset. Music is copied to the card like to a flash drive, and the firmware is flashed from the browser over the same cable |
| Power | BQ25188 charger with power path, MAX17048 fuel gauge, TPS63802 buck-boost for 3.3 V, 2500-3000 mAh LiPo on a JST PH connector |
| Light sensor | LTR-303ALS-01 over I2C for auto brightness |
| GPIO expander | TCA9535 over I2C with an interrupt: wheel tilts and centre, buttons, Hold, DAC reset, card power and multiplexer |

## Audio boards

| | IEM | Power |
|---|---|---|
| Parts | CS43131: DAC and headphone amplifier in one chip | CS43198 with an OPA1622 buffer, ±3 V from an LM27762 |
| Datasheet figures | DR 125 dB(A), THD+N −110 dB, 0.55 µV noise, 30.8 mW into 32 Ω | 2 Vrms DAC ceiling; estimated 100-125 mW into 32 Ω and 11-13 mW into 300 Ω |
| Headphones | in-ear monitors and sensitive full-size headphones | most headphones from 16 to 150 Ω |
| Board target, measured | SINAD 105 dB or more, noise 2 µV or less, output impedance under 1 Ω | same |

The audio board connector carries battery voltage, 3.3 V, I2S with MCLK, I2C, RESET and INT. The DAC supplies (1.8 V from a TPS62840 and a low-noise LDO for the analog rail) and the 1.8 V level translators sit on the audio board.

The CS43131 and CS43198 driver in `firmware/components/audio_out/src/cs4313x.c` was written from the Cirrus Logic datasheets. The Linux `cs43130.c` driver is GPL-2.0-only and its code is not used.

## Clocking

The ESP32 is the I2S master clocked from its APLL and outputs MCLK at 22.5792 MHz (44.1 kHz family) or 24.576 MHz (48 kHz family) on GPIO0, through a level translator to the CS43131. The DAC is the clock slave, samples travel in 32-bit slots. This arrangement is synchronous according to both the Espressif and the Cirrus Logic documentation; Espressif's LyraT boards use it too. The alternatives with the DAC as master on its own crystal, or fully asynchronous clocks, are discussed in section 5.2 of the research, and the board keeps an unpopulated crystal footprint for them.

Files reach the DAC at their native rate from 44.1 to 192 kHz. With processing bypassed, the DAC applies the volume in its 32-bit domain, hence the wording "bit-perfect up to the DAC input", which a captured I2S comparison on the bench will confirm.

## Cost

Section 13 of the research estimates Pro with battery, PETG case and board assembly at JLCPCB at $62-74 per unit in a batch of 10 with the IEM board and $66-78 with the Power board. A single unit built by hand costs $91-98 and $95-103. The author does not sell hardware.

## Next steps

1. A 1-2 week bench test of memory, CPU, current draw and headphone compatibility on the classic ESP32 (section 15 of the research).
2. Schematic and layout of the main board and the IEM audio board (rev A).
3. Measurements of noise, THD+N, power and battery life, published as CSV.
4. The Power audio board (rev B).

Schematics, PCB files, the BOM with LCSC part numbers and the enclosure will appear in this folder.

## License

Hardware files are licensed under [CERN-OHL-S-2.0](../../LICENSES/CERN-OHL-S-2.0.txt): a modified board may be manufactured and sold when its source files are published under the same license. Off-the-shelf modules and chips do not need to be disclosed.
