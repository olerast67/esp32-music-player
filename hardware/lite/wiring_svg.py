#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Draw hardware/lite/wiring.svg, the Lite wiring diagram.

The pin map comes from firmware/components/board/src/board_lite.c. When the pin map
changes, update PINS_LEFT / PINS_RIGHT and the wires below, then run:

    python hardware/lite/wiring_svg.py

Modules are drawn with their pins where the wires arrive; the pin order on real modules
differs between sellers, so the diagram and the table in README.md go by pin names.
"""
from __future__ import annotations

import os
from typing import List, Optional, Sequence, Tuple
from xml.sax.saxutils import escape

OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "wiring.svg")
W, H = 1800, 1400
FONT = "Segoe UI, Helvetica, Arial, sans-serif"

C = {
    "text": "#1f2328", "dim": "#59636e", "line": "#d0d7de", "module": "#f6f8fa", "board": "#e8f0e8",
    "disp": "#0969da", "sd": "#1b7c83", "i2s": "#8250df", "i2c": "#bc4c00", "enc": "#1a7f37",
    "ctl": "#bf3989", "audio": "#6e7781", "btn": "#9a6700", "v33": "#cf222e", "vbat": "#7d4e24",
    "gnd": "#1f2328", "unused": "#8c959f",
}

# DevKitC-VE headers, top to bottom (Espressif ESP32-DevKitC V4 user guide, J2 and J3).
PINS_LEFT = ["3V3", "EN", "IO36 (VP)", "IO39 (VN)", "IO34", "IO35", "IO32", "IO33", "IO25", "IO26", "IO27",
             "IO14", "IO12 (keep free)", "GND", "IO13", "D2 (flash)", "D3 (flash)", "CMD (flash)", "5V"]
PINS_RIGHT = ["GND", "IO23", "IO22", "TX (UART0)", "RX (UART0)", "IO21", "GND", "IO19", "IO18", "IO5",
              "IO17 (PSRAM)", "IO16 (PSRAM)", "IO4", "IO0 (BOOT = BACK)", "IO2", "IO15", "D1 (flash)",
              "D0 (flash)", "CLK (flash)"]
USED_LEFT = {"3V3": "v33", "EN": "disp", "IO36 (VP)": "ctl", "IO39 (VN)": "ctl", "IO34": "enc", "IO35": "enc",
             "IO32": "disp", "IO33": "i2s", "IO25": "i2s", "IO26": "i2s", "IO27": "disp", "IO14": "sd",
             "GND": "gnd", "IO13": "sd"}
USED_RIGHT = {"GND": "gnd", "IO23": "disp", "IO22": "i2c", "IO21": "i2c", "IO19": "sd", "IO18": "disp",
              "IO5": "disp", "IO4": "ctl", "IO0 (BOOT = BACK)": "btn", "IO15": "sd"}

BX0, BX1 = 820, 1080          # board edges, pins sit on them


def py(row: int) -> int:
    return 330 + 30 * row


class Svg:
    def __init__(self) -> None:
        self.parts: List[str] = []

    def add(self, s: str) -> None:
        self.parts.append(s)

    def text(self, x: float, y: float, s: str, size: int = 13, anchor: str = "start", color: str = "text",
             weight: str = "normal", rotate: Optional[float] = None, italic: bool = False) -> None:
        tr = f' transform="rotate({rotate} {x} {y})"' if rotate is not None else ""
        st = ' font-style="italic"' if italic else ""
        self.add(f'<text x="{x}" y="{y}" font-size="{size}" text-anchor="{anchor}" fill="{C.get(color, color)}" '
                 f'font-weight="{weight}"{st}{tr}>{escape(s)}</text>')

    def lines(self, x: float, y: float, rows: Sequence[str], size: int = 12, color: str = "dim",
              anchor: str = "start", gap: int = 16) -> None:
        for i, r in enumerate(rows):
            self.text(x, y + i * gap, r, size, anchor, color)

    def wire(self, pts: Sequence[Tuple[float, float]], color: str, width: float = 2.4, dash: bool = False) -> None:
        d = " ".join(f"{x},{y}" for x, y in pts)
        da = ' stroke-dasharray="7 5"' if dash else ""
        self.add(f'<polyline points="{d}" fill="none" stroke="{C[color]}" stroke-width="{width}" '
                 f'stroke-linejoin="round" stroke-linecap="round"{da}/>')

    def dot(self, x: float, y: float, color: str, r: float = 4.2) -> None:
        self.add(f'<circle cx="{x}" cy="{y}" r="{r}" fill="{C[color]}"/>')

    def pin(self, x: float, y: float, color: str = "text") -> None:
        self.add(f'<circle cx="{x}" cy="{y}" r="4" fill="#ffffff" stroke="{C[color]}" stroke-width="2"/>')

    def rect(self, x: float, y: float, w: float, h: float, fill: str = "module", stroke: str = "dim",
             rx: float = 8, sw: float = 1.5, dash: bool = False) -> None:
        da = ' stroke-dasharray="6 4"' if dash else ""
        self.add(f'<rect x="{x}" y="{y}" width="{w}" height="{h}" rx="{rx}" fill="{C.get(fill, fill)}" '
                 f'stroke="{C.get(stroke, stroke)}" stroke-width="{sw}"{da}/>')

    def module(self, x: float, y: float, w: float, h: float, title: str, sub: str = "") -> None:
        self.rect(x, y, w, h)
        self.text(x + 10, y + 20, title, 14, weight="bold")
        if sub:
            self.text(x + 10, y + 37, sub, 12, color="dim")

    def tag(self, x: float, y: float, s: str, color: str, side: str = "left") -> None:
        """Net label: a stub from (x, y) to a rounded box on `side`."""
        w = 9 + 7.2 * len(s)
        if side == "left":
            self.wire([(x, y), (x - 14, y)], color)
            bx = x - 14 - w
        elif side == "right":
            self.wire([(x, y), (x + 14, y)], color)
            bx = x + 14
        elif side == "down":
            self.wire([(x, y), (x, y + 14)], color)
            self.rect(x - w / 2, y + 14, w, 20, fill="#ffffff", stroke=color, rx=10, sw=1.8)
            self.text(x, y + 28, s, 12, "middle", color, "bold")
            return
        else:  # up
            self.wire([(x, y), (x, y - 14)], color)
            self.rect(x - w / 2, y - 34, w, 20, fill="#ffffff", stroke=color, rx=10, sw=1.8)
            self.text(x, y - 20, s, 12, "middle", color, "bold")
            return
        self.rect(bx, y - 10, w, 20, fill="#ffffff", stroke=color, rx=10, sw=1.8)
        self.text(bx + w / 2, y + 4, s, 12, "middle", color, "bold")

    def gnd(self, x: float, y: float, down: bool = True) -> None:
        s = 1 if down else -1
        self.wire([(x, y), (x, y + 12 * s)], "gnd", 2)
        for i, half in enumerate((9, 6, 3)):
            yy = y + (12 + 4 * i) * s
            self.add(f'<line x1="{x - half}" y1="{yy}" x2="{x + half}" y2="{yy}" stroke="{C["gnd"]}" stroke-width="2"/>')

    def resistor(self, x1: float, y1: float, x2: float, y2: float, label: str, color: str = "text") -> None:
        """Straight resistor between two points (horizontal or vertical)."""
        if x1 == x2:
            mid = (y1 + y2) / 2
            self.wire([(x1, y1), (x1, mid - 14)], color, 2)
            self.wire([(x1, mid + 14), (x1, y2)], color, 2)
            self.rect(x1 - 6, mid - 14, 12, 28, fill="#ffffff", stroke=color, rx=2, sw=2)
            self.text(x1 + 12, mid + 4, label, 12, color="dim")
        else:
            mid = (x1 + x2) / 2
            self.wire([(x1, y1), (mid - 14, y1)], color, 2)
            self.wire([(mid + 14, y1), (x2, y2)], color, 2)
            self.rect(mid - 14, y1 - 6, 28, 12, fill="#ffffff", stroke=color, rx=2, sw=2)
            self.text(mid, y1 - 11, label, 12, "middle", "dim")

    def button(self, x: float, y: float, label: str) -> None:
        """Push button between (x, y) and (x + 40, y)."""
        col = C["btn"]
        self.add(f'<circle cx="{x + 4}" cy="{y}" r="3" fill="{col}"/><circle cx="{x + 36}" cy="{y}" r="3" fill="{col}"/>')
        self.add(f'<line x1="{x + 2}" y1="{y - 9}" x2="{x + 38}" y2="{y - 9}" stroke="{col}" stroke-width="2.2"/>')
        self.add(f'<line x1="{x + 20}" y1="{y - 9}" x2="{x + 20}" y2="{y - 17}" stroke="{col}" stroke-width="2.2"/>')
        self.text(x + 20, y + 18, label, 12, "middle", "btn", "bold")

    def switch(self, x: float, y: float, label: str, color: str = "btn") -> None:
        """Slide switch between (x, y) and (x + 40, y), drawn open."""
        col = C[color]
        self.add(f'<circle cx="{x + 4}" cy="{y}" r="3" fill="{col}"/><circle cx="{x + 36}" cy="{y}" r="3" fill="{col}"/>')
        self.add(f'<line x1="{x + 5}" y1="{y}" x2="{x + 33}" y2="{y - 14}" stroke="{col}" stroke-width="2.2"/>')
        self.text(x + 20, y + 18, label, 12, "middle", color, "bold")

    def render(self) -> str:
        head = (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {W} {H}" width="{W}" height="{H}" '
                f'font-family="{FONT}">\n'
                '<title>esp32-music-player Lite wiring diagram</title>\n'
                '<desc>ESP32-DevKitC-VE wired to an ST7789 display, microSD module, PCM5102A DAC, TPA6132 '
                'headphone amplifier, EC11 encoder, PCF8574 button expander, MAX17048 fuel gauge and the '
                'battery power path. Pin map: firmware/components/board/src/board_lite.c.</desc>\n'
                f'<rect width="{W}" height="{H}" fill="#ffffff"/>\n')
        return head + "\n".join(self.parts) + "\n</svg>\n"


def draw() -> str:
    s = Svg()

    # ---------------------------------------------------------------- title
    s.text(24, 44, "esp32-music-player Lite wiring", 26, weight="bold")
    s.lines(24, 70, ["Pin map: firmware/components/board/src/board_lite.c",
                     "Guide, parts and checks: hardware/lite/README.md",
                     "License: CERN-OHL-S-2.0"], 13)

    # ---------------------------------------------------------------- board
    s.rect(BX0, 290, BX1 - BX0, 600, fill="board", stroke="text", rx=10, sw=2)
    s.text((BX0 + BX1) / 2, 268, "ESP32-DevKitC-VE", 17, "middle", weight="bold")
    s.text((BX0 + BX1) / 2, 284, "ESP32-WROVER-E N8R8: 8 MB flash, 8 MB PSRAM", 12, "middle", "dim")
    s.rect(915, 890, 70, 26, fill="#ffffff", stroke="text", rx=4)
    s.text(950, 908, "USB", 12, "middle", weight="bold")
    s.text(950, 934, "flashing and log", 12, "middle", "dim")
    s.text(870, 312, "J2", 12, "middle", "dim", "bold")
    s.text(1030, 312, "J3", 12, "middle", "dim", "bold")
    for i, name in enumerate(PINS_LEFT):
        used = USED_LEFT.get(name)
        col = used if used else "unused"
        s.pin(BX0, py(i), col)
        s.text(BX0 + 12, py(i) + 4, name, 12, color=col if used in ("v33", "gnd") else ("text" if used else "unused"),
               weight="bold" if used else "normal")
    for i, name in enumerate(PINS_RIGHT):
        used = USED_RIGHT.get(name)
        col = used if used else "unused"
        s.pin(BX1, py(i), col)
        s.text(BX1 - 12, py(i) + 4, name, 12, "end", col if used == "gnd" else ("text" if used else "unused"),
               weight="bold" if used else "normal")
    s.text(950, 954, "3V3 pin: power in from U1", 12, "middle", "v33", "bold")
    s.text(950, 970, "5V pin: leave free", 12, "middle", "dim")

    # ---------------------------------------------------------------- display (top)
    s.module(640, 56, 560, 116, "ST7789 2.0\" IPS 240×320, SPI 40 MHz",
             "module pins: GND VCC SCL SDA RES DC CS BLK")
    disp_pins = [(670, "GND", None), (700, "VCC", None), (730, "DC", "IO27"), (760, "BLK", "IO32"),
                 (790, "RES", "EN"), (1110, "SDA", "IO23"), (1140, "SCL", "IO18"), (1170, "CS", "IO5")]
    for x, name, gpio in disp_pins:
        s.pin(x, 172, "disp" if gpio else ("v33" if name == "VCC" else "gnd"))
        s.text(x + 4, 164, name, 12, "start", "text", "bold", rotate=-90)
        if gpio:
            s.text(x - 5, 196, gpio, 11, "end", "disp", rotate=-90)
    s.tag(700, 172, "3V3", "v33", "down")
    s.gnd(670, 172)
    # left up-channels
    s.wire([(BX0, py(1)), (790, py(1)), (790, 172)], "disp")
    s.wire([(BX0, py(6)), (760, py(6)), (760, 172)], "disp")
    s.wire([(BX0, py(10)), (730, py(10)), (730, 172)], "disp")
    # right up-channels
    s.wire([(BX1, py(1)), (1110, py(1)), (1110, 172)], "disp")
    s.wire([(BX1, py(8)), (1140, py(8)), (1140, 172)], "disp")
    s.wire([(BX1, py(9)), (1170, py(9)), (1170, 172)], "disp")
    s.lines(1212, 90, ["RES to EN: the panel resets", "together with the ESP32.",
                       "BLK: backlight PWM, keep it", "off the 3V3 rail."], 12)

    # ---------------------------------------------------------------- microSD (bottom)
    s.rect(880, 1022, 320, 112)
    s.text(890, 1080, "microSD module, SPI", 14, weight="bold")
    s.text(890, 1097, "3.3 V type without 5 V regulator", 12, color="dim")
    sd_pins = [(920, "SCK"), (960, "MOSI"), (1010, "CS"), (1050, "MISO")]
    for x, name in sd_pins:
        s.pin(x, 1022, "sd")
        s.text(x, 1044, name, 11, "middle", "text", "bold")
    s.wire([(BX0, py(11)), (775, py(11)), (775, 1002), (920, 1002), (920, 1022)], "sd")    # IO14 SCK
    s.wire([(BX0, py(14)), (805, py(14)), (805, 986), (960, 986), (960, 1022)], "sd")     # IO13 MOSI
    s.wire([(BX1, py(15)), (1110, py(15)), (1110, 986), (1010, 986), (1010, 1022)], "sd")  # IO15 CS
    s.wire([(BX1, py(7)), (1200, py(7)), (1200, 1002), (1050, 1002), (1050, 1022)], "sd")  # IO19 MISO
    s.text(847, 998, "IO14", 11, "middle", "sd")
    s.text(877, 982, "IO13", 11, "middle", "sd")
    s.text(1060, 982, "IO15", 11, "middle", "sd")
    s.text(1120, 998, "IO19", 11, "middle", "sd")
    s.pin(1130, 1134, "v33")
    s.pin(1170, 1134, "gnd")
    s.text(1130, 1126, "VCC", 11, "middle", "text", "bold")
    s.text(1170, 1126, "GND", 11, "middle", "text", "bold")
    s.tag(1130, 1134, "3V3", "v33", "down")
    s.gnd(1170, 1134)

    # ---------------------------------------------------------------- DAC, amplifier, jack (left)
    s.module(410, 494, 200, 196, "GY-PCM5102", "PCM5102A DAC, I2S")
    dac_in = [(py(7), "DIN", "IO33"), (py(8), "LCK", "IO25"), (py(9), "BCK", "IO26")]
    for y, name, gpio in dac_in:
        s.pin(610, y, "i2s")
        s.text(600, y + 4, name, 12, "end", "text", "bold")
        s.text(640, y - 6, gpio, 11, "start", "i2s")
    s.wire([(BX0, py(7)), (610, py(7))], "i2s")
    s.wire([(BX0, py(8)), (610, py(8))], "i2s")
    s.wire([(BX0, py(9)), (610, py(9))], "i2s")
    s.pin(610, 630, "ctl")
    s.text(600, 634, "XMT", 12, "end", "text", "bold")
    s.tag(610, 630, "IO4", "ctl", "right")
    s.pin(610, 660, "gnd")
    s.text(600, 664, "SCK", 12, "end", "text", "bold")
    s.wire([(610, 660), (640, 660)], "gnd", 2)
    s.gnd(640, 660)
    s.pin(470, 690, "v33")
    s.pin(520, 690, "gnd")
    s.text(470, 682, "VIN", 11, "middle", "text", "bold")
    s.text(520, 682, "GND", 11, "middle", "text", "bold")
    s.tag(470, 690, "3V3", "v33", "down")
    s.gnd(520, 690)
    s.lines(440, 552, ["Jumpers on the back:", "FLT, DEMP, FMT: L", "XSMT: open"], 12, gap=15)
    s.tag(BX1, py(12), "IO4 → DAC XMT", "ctl", "right")

    # amplifier
    s.module(236, 496, 140, 174, "TPA6132", "headphone amp")
    amp_rows = [(560, "INL", "OUTL", "L"), (590, "GND", "GND", "G"), (620, "INR", "OUTR", "R")]
    for y, inp, out, dac_name in amp_rows:
        col = "gnd" if inp == "GND" else "audio"
        s.pin(376, y, col)
        s.pin(410, y, col)
        s.text(418, y + 4, dac_name, 12, "start", "text", "bold")
        s.text(368, y + 4, inp, 11, "end", "text", "bold")
        s.wire([(376, y), (410, y)], col, 2.2)
        s.pin(236, y, col)
        s.text(244, y + 4, out, 11, "start", "text", "bold")
    s.pin(270, 670, "v33")
    s.pin(306, 670, "gnd")
    s.pin(342, 670, "v33")
    s.text(270, 662, "VCC", 10, "middle", "text", "bold")
    s.text(306, 662, "GND", 10, "middle", "text", "bold")
    s.text(342, 662, "EN", 10, "middle", "text", "bold")
    s.tag(270, 670, "3V3", "v33", "down")
    s.gnd(306, 670)
    s.tag(342, 670, "3V3", "v33", "down")
    s.lines(236, 730, ["Gain jumpers: lowest", "setting (−6 dB)"], 12, gap=15)

    # jack
    s.module(40, 496, 150, 174, "3.5 mm jack", "PJ-307 type")
    for y, name in ((560, "T  (L)"), (590, "S  (GND)"), (620, "R  (R)")):
        col = "gnd" if "GND" in name else "audio"
        s.pin(190, y, col)
        s.text(182, y + 4, name, 11, "end", "text", "bold")
        s.wire([(190, y), (236, y)], col, 2.2)
    s.wire([(BX0, py(3)), (200, py(3))], "ctl")                            # IO39 expander INT
    s.text(240, py(3) - 6, "IO39", 11, "start", "ctl")
    s.dot(200, py(3), "ctl")
    s.resistor(200, py(3), 200, 350, "10k")
    s.tag(200, 350, "3V3", "v33", "up")
    s.tag(200, py(3), "EXP INT", "ctl", "left")
    s.lines(40, 700, ["Detect contact: free, Lite has", "no headphone detect."], 12, gap=15)

    # optional battery divider
    s.rect(430, 366, 210, 46, fill="#ffffff", stroke="ctl", dash=True)
    s.lines(440, 384, ["optional: 100k/100k from BAT+", "only without MAX17048"], 11, "ctl", gap=15)
    s.wire([(BX0, py(2)), (640, py(2))], "ctl", dash=True)
    s.text(650, py(2) - 6, "IO36", 11, "start", "ctl")

    # ---------------------------------------------------------------- encoder (left bottom)
    s.module(430, 770, 190, 150, "EC11 encoder, KY-040", "")
    enc = [(800, "CLK", "IO34", 685, 4), (830, "DT", "IO35", 700, 5)]
    for y, name, gpio, ch, row in enc:
        s.pin(620, y, "enc")
        s.text(612, y + 4, name, 12, "end", "text", "bold")
        s.wire([(BX0, py(row)), (ch, py(row)), (ch, y), (620, y)], "enc")
        s.text(630, y - 5, gpio, 11, "start", "enc")
    s.pin(620, 860, "btn")
    s.text(612, 864, "SW", 12, "end", "text", "bold")
    s.tag(620, 860, "ENC SW", "btn", "right")
    s.pin(470, 920, "v33")
    s.pin(530, 920, "gnd")
    s.text(470, 912, "+", 12, "middle", "text", "bold")
    s.text(530, 912, "GND", 11, "middle", "text", "bold")
    s.tag(470, 920, "3V3", "v33", "down")
    s.gnd(530, 920)
    s.lines(440, 812, ["+ to 3V3, never 5 V.", "SW goes to PCF8574 P7.", "Keep IO12 unconnected:",
                       "it sets flash voltage."], 12, gap=15)

    # ---------------------------------------------------------------- I2C: expander, gauge (right)
    s.module(1262, 326, 190, 304, "PCF8574 module", "I2C 0x20, A0-A2 to GND")
    s.pin(1262, py(2), "i2c")
    s.pin(1262, py(5), "i2c")
    s.text(1272, py(2) + 4, "SCL", 12, "start", "text", "bold")
    s.text(1272, py(5) + 4, "SDA", 12, "start", "text", "bold")
    s.wire([(BX1, py(2)), (1262, py(2))], "i2c")                           # IO22 SCL
    s.wire([(BX1, py(5)), (1262, py(5))], "i2c")                           # IO21 SDA
    s.text(1206, py(2) - 6, "IO22", 11, "middle", "i2c")
    s.text(1206, py(5) - 6, "IO21", 11, "middle", "i2c")
    s.pin(1310, 630, "v33")
    s.pin(1360, 630, "gnd")
    s.text(1310, 622, "VCC", 11, "middle", "text", "bold")
    s.text(1360, 622, "GND", 11, "middle", "text", "bold")
    s.tag(1310, 630, "3V3", "v33", "down")
    s.gnd(1360, 630)
    s.pin(1410, 630, "ctl")
    s.text(1410, 622, "INT", 11, "middle", "text", "bold")
    s.tag(1410, 630, "EXP INT", "ctl", "down")

    buttons = ["BACK", "PLAY", "PREV", "NEXT", "VOL+", "VOL−"]
    gnd_x = 1690
    for i, name in enumerate(buttons):
        y = 420 + 26 * i
        s.pin(1452, y, "btn")
        s.text(1442, y + 4, f"P{i}", 12, "end", "text", "bold")
        s.wire([(1452, y), (1560, y)], "btn", 2)
        s.button(1560, y, "")
        s.text(1540, y - 4, name, 11, "end", "btn", "bold")
        s.wire([(1600, y), (gnd_x, y)], "btn", 2)
        s.dot(gnd_x, y, "gnd", 3)
    y_hold = 420 + 26 * 6
    s.pin(1452, y_hold, "btn")
    s.text(1442, y_hold + 4, "P6", 12, "end", "text", "bold")
    s.wire([(1452, y_hold), (1560, y_hold)], "btn", 2)
    s.switch(1560, y_hold, "")
    s.text(1540, y_hold - 4, "HOLD", 11, "end", "btn", "bold")
    s.wire([(1600, y_hold), (gnd_x, y_hold)], "btn", 2)
    s.wire([(gnd_x, 420), (gnd_x, y_hold + 20)], "gnd", 2)
    s.gnd(gnd_x, y_hold + 20)
    y_sel = 420 + 26 * 7
    s.pin(1452, y_sel, "btn")
    s.text(1442, y_sel + 4, "P7", 12, "end", "text", "bold")
    s.tag(1452, y_sel, "ENC SW", "btn", "right")
    s.lines(1470, 646, ["6 push buttons 6×6 mm, the encoder", "push (P7) and HOLD, each between",
                        "Px and GND. HOLD on = closed."], 12, gap=15)

    s.module(1262, 680, 190, 130, "MAX17048 module", "fuel gauge, I2C 0x36")
    s.pin(1262, 740, "i2c")
    s.pin(1262, 770, "i2c")
    s.text(1272, 744, "SCL", 12, "start", "text", "bold")
    s.text(1272, 774, "SDA", 12, "start", "text", "bold")
    s.wire([(1232, py(2)), (1232, 740), (1262, 740)], "i2c")
    s.wire([(1247, py(5)), (1247, 770), (1262, 770)], "i2c")
    s.dot(1232, py(2), "i2c")
    s.dot(1247, py(5), "i2c")
    s.pin(1452, 740, "vbat")
    s.pin(1452, 770, "gnd")
    s.text(1442, 744, "CELL+", 11, "end", "text", "bold")
    s.text(1442, 774, "GND", 11, "end", "text", "bold")
    s.tag(1452, 740, "BAT+", "vbat", "right")
    s.wire([(1452, 770), (1480, 770)], "gnd", 2)
    s.gnd(1480, 770)
    s.pin(1320, 810, "v33")
    s.text(1320, 802, "VIN", 11, "middle", "text", "bold")
    s.tag(1320, 810, "3V3", "v33", "down")
    s.text(1400, 802, "ALRT: free", 11, "middle", "dim")

    # ---------------------------------------------------------------- power path (bottom left)
    top = 1000
    s.text(24, top, "Power path", 17, weight="bold")
    s.lines(24, top + 20, ["The DevKitC regulator (AMS1117 class) needs about 1.1 V of headroom and cannot run",
                           "from a LiPo, so the 3.3 V regulator U1 feeds the 3V3 pin directly.",
                           "Flashing over USB: switch SW1 off. Only one power source may feed the board."], 12)
    yb = top + 200           # main battery / VSYS line
    # battery
    s.rect(24, yb - 20, 110, 90, fill="#ffffff", stroke="vbat", sw=2)
    s.text(79, yb + 6, "LiPo 1S", 13, "middle", weight="bold")
    s.text(79, yb + 24, "2500-3000 mAh", 11, "middle", "dim")
    s.text(79, yb + 40, "with protection", 11, "middle", "dim")
    s.text(79, yb + 56, "board, JST PH", 11, "middle", "dim")
    # charger module
    s.module(190, yb - 100, 150, 190, "TP4056 USB-C", "charger module")
    s.rect(230, yb - 124, 70, 24, fill="#ffffff", stroke="text", rx=4)
    s.text(265, yb - 107, "USB-C", 11, "middle", weight="bold")
    s.pin(190, yb, "vbat")
    s.pin(190, yb + 40, "gnd")
    s.text(198, yb + 4, "B+", 11, "start", "text", "bold")
    s.text(198, yb + 44, "B−", 11, "start", "text", "bold")
    s.wire([(134, yb), (190, yb)], "vbat")
    s.wire([(134, yb + 40), (190, yb + 40)], "gnd")
    s.pin(340, yb, "vbat")
    s.text(332, yb + 4, "OUT+", 11, "end", "text", "bold")
    s.pin(340, yb + 40, "gnd")
    s.text(332, yb + 44, "OUT−", 11, "end", "text", "bold")
    s.pin(340, yb - 40, "v33")
    s.text(332, yb - 36, "IN+ (5 V)", 11, "end", "text", "bold")
    s.wire([(340, yb + 40), (380, yb + 40)], "gnd", 2)
    s.gnd(380, yb + 40)
    s.dot(360, yb, "vbat")
    s.tag(360, yb, "BAT+", "vbat", "down")
    # load sharing: Q1 P-MOSFET between OUT+ and VSYS, D1 Schottky from VBUS
    s.wire([(340, yb), (420, yb)], "vbat")
    s.rect(420, yb - 16, 70, 32, fill="#ffffff", stroke="text", rx=4)
    s.text(455, yb + 5, "Q1", 12, "middle", weight="bold")
    s.text(424, yb + 30, "D", 11, "start", "dim")
    s.text(486, yb + 30, "S", 11, "end", "dim")
    s.wire([(490, yb), (560, yb)], "vbat")
    s.wire([(455, yb - 16), (455, yb - 40)], "text", 2)                     # gate up to VBUS node
    s.text(461, yb - 22, "G", 11, "start", "dim")
    s.wire([(340, yb - 40), (518, yb - 40)], "v33", 2)                      # VBUS line to D1 anode
    s.wire([(540, yb - 40), (560, yb - 40)], "vbat")                        # D1 cathode to VSYS
    s.dot(455, yb - 40, "v33")
    s.wire([(400, yb - 40), (400, yb - 62)], "text", 2)
    s.resistor(400, yb - 62, 400, yb - 118, "R1 100k", "text")
    s.gnd(400, yb - 118, down=False)
    s.dot(400, yb - 40, "v33")
    # diode D1 from VBUS to VSYS
    s.add(f'<polygon points="{520},{yb - 50} {520},{yb - 30} {538},{yb - 40}" fill="{C["text"]}"/>')
    s.add(f'<line x1="540" y1="{yb - 51}" x2="540" y2="{yb - 29}" stroke="{C["text"]}" stroke-width="2.4"/>')
    s.text(530, yb - 58, "D1", 11, "middle", "text", "bold")
    s.wire([(560, yb - 40), (560, yb)], "vbat")
    s.dot(560, yb, "vbat")
    s.text(575, yb - 8, "VSYS", 12, "start", "vbat", "bold")
    # switch and regulator
    s.wire([(560, yb), (600, yb)], "vbat")
    s.switch(600, yb, "SW1 power", "vbat")
    s.wire([(640, yb), (668, yb)], "vbat")
    s.module(668, yb - 34, 96, 84, "U1", "3.3 V reg.")
    s.pin(668, yb, "vbat")
    s.text(676, yb + 26, "IN", 11, "start", "text", "bold")
    s.pin(764, yb, "v33")
    s.text(756, yb + 26, "OUT", 11, "end", "text", "bold")
    s.pin(716, yb + 50, "gnd")
    s.gnd(716, yb + 50)
    s.tag(764, yb, "3V3", "v33", "right")
    s.lines(24, yb + 110, [
        "Q1: P-MOSFET SOT-23 (AO3401, CJ2301). D1: Schottky 1 A, 1N5819 (DO-41). R1: 100k gate pull-down.",
        "With USB plugged in, Q1 is off and the player runs from USB through D1 while the charger sees only the cell.",
        "U1: buck-boost 3.3 V module (TPS63020 class, full battery range) or an LDO with at most 0.25 V dropout",
        "at 500 mA (AP2112K-3.3 class). Every 3V3 label is U1 output; all grounds are one net."], 12, gap=16)

    # ---------------------------------------------------------------- legend
    lx, ly = 1262, 880
    s.rect(lx - 12, ly - 26, 530, 420, fill="#ffffff", stroke="line")
    s.text(lx, ly, "Wire colours", 15, weight="bold")
    legend = [("disp", "display SPI (SPI3): IO18 SCL, IO23 SDA, IO5 CS, IO27 DC, IO32 BLK, EN RES"),
              ("sd", "microSD SPI (SPI2): IO14 SCK, IO13 MOSI, IO19 MISO, IO15 CS"),
              ("i2s", "I2S to the DAC: IO26 BCK, IO25 LCK, IO33 DIN"),
              ("i2c", "I2C: IO21 SDA, IO22 SCL (PCF8574 0x20, MAX17048 0x36)"),
              ("enc", "encoder: IO34 CLK, IO35 DT (SW is a button on P7)"),
              ("btn", "buttons, HOLD, encoder push on the PCF8574, BOOT = BACK"),
              ("ctl", "control: IO4 DAC mute, IO39 expander INT, IO36 battery ADC"),
              ("audio", "analog audio: DAC to amplifier to jack"),
              ("v33", "3.3 V from U1"),
              ("vbat", "battery, BAT+ and VSYS"),
              ("gnd", "ground")]
    for i, (key, label) in enumerate(legend):
        y = ly + 28 + 24 * i
        s.wire([(lx, y), (lx + 36, y)], key, 4)
        s.text(lx + 48, y + 4, label, 12)
    s.lines(lx, ly + 26 + 24 * len(legend) + 8, [
        "Pin order on modules differs between sellers:",
        "wire by the names printed next to the pins.",
        "Grey pins on the board stay unconnected. IO12 sets",
        "the flash voltage at boot: nothing may pull it up.",
        "IO16, IO17 belong to the PSRAM, D0-D3, CMD, CLK to flash.",
        "Rounded labels with the same name are one net."], 12, "text", gap=16)
    return s.render()


def main() -> None:
    svg = draw()
    with open(OUT, "w", encoding="utf-8", newline="\n") as f:
        f.write(svg)
    print(f"wrote {OUT} ({len(svg)} bytes)")


if __name__ == "__main__":
    main()
