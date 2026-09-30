#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Generate the LVGL bitmap fonts of the player UI.

Downloads Inter (OFL-1.1, pinned release) and the Font Awesome 5 Free webfont that
ships with LVGL (pinned tag), then runs lv_font_conv (pinned npm version) to write
C fonts into firmware/components/ui/fonts/. The generated .c files are committed,
so this script only runs when the character set or the icon list changes.

Usage:  python tools/fonts/build_fonts.py            (needs python 3.8+, node/npx, network)
        python tools/fonts/build_fonts.py --check    (verify downloads, list sizes only)
"""
from __future__ import annotations

import argparse
import hashlib
import io
import os
import re
import shutil
import struct
import subprocess
import sys
import urllib.request
import zipfile

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
OUT_DIR = os.path.join(ROOT, "firmware", "components", "ui", "fonts")
CACHE = os.path.join(os.path.dirname(os.path.abspath(__file__)), ".cache")

INTER_VERSION = "4.1"
INTER_URL = f"https://github.com/rsms/inter/releases/download/v{INTER_VERSION}/Inter-{INTER_VERSION}.zip"
INTER_SHA256 = "9883fdd4a49d4fb66bd8177ba6625ef9a64aa45899767dde3d36aa425756b11e"

LVGL_TAG = "v9.6.0"
FA_URL = ("https://raw.githubusercontent.com/lvgl/lvgl/" + LVGL_TAG +
          "/scripts/generators/built_in_font/FontAwesome5-Solid%2BBrands%2BRegular.woff")
FA_SHA256 = "f4e42f6cd69e5dbdcccc0f2f5be136cebde0e427641e45403bf9173a92da95f4"

LV_FONT_CONV = "lv_font_conv@1.5.3"

# Text coverage: Basic Latin, Latin-1, Latin Extended-A, Vietnamese (O/U horn from
# Latin Extended-B, combining marks, Latin Extended Additional), Cyrillic, general
# punctuation, a few symbols (euro, numero, trade mark, minus) and arrows.
TEXT_RANGES = [
    "0x20-0x7E",
    "0xA0-0xFF",
    "0x100-0x17F",
    "0x1A0-0x1A1,0x1AF-0x1B0",
    "0x300-0x303,0x309,0x323",
    "0x1EA0-0x1EF9",
    "0x400-0x4FF",
    "0x2009-0x200A,0x2010-0x2027,0x202F,0x2030-0x203A,0x2044",
    "0x20AC,0x2116,0x2122,0x2212,0x2248,0x2260,0x2264,0x2265,0x221E",
    "0x2190-0x2199,0x21A9-0x21AA",
]

# Font Awesome 5 Free code points used by the UI. Keep in sync with ui/src/theme.h (ICON_*).
ICONS = {
    "play": 0xF04B, "pause": 0xF04C, "stop": 0xF04D, "next": 0xF051, "prev": 0xF048,
    "fast_fwd": 0xF04E, "fast_back": 0xF04A, "shuffle": 0xF074, "repeat": 0xF079, "sync": 0xF021,
    "bluetooth": 0xF293, "wifi": 0xF1EB,
    "bat_full": 0xF240, "bat_3": 0xF241, "bat_half": 0xF242, "bat_1": 0xF243, "bat_empty": 0xF244,
    "vol_up": 0xF028, "vol_down": 0xF027, "vol_off": 0xF026,
    "music": 0xF001, "list": 0xF03A, "list_ol": 0xF0CB, "folder": 0xF07B, "folder_open": 0xF07C,
    "cog": 0xF013, "sliders": 0xF1DE, "headphones": 0xF025, "lock": 0xF023, "bolt": 0xF0E7,
    "check": 0xF00C, "sd_card": 0xF7C2, "clock": 0xF017, "book": 0xF02D, "book_open": 0xF518,
    "user": 0xF007, "users": 0xF0C0, "disc": 0xF51F, "info": 0xF05A, "power": 0xF011,
    "microphone": 0xF130, "heart": 0xF004, "star": 0xF005, "plus": 0xF067, "trash": 0xF1F8,
    "save": 0xF0C7, "search": 0xF002, "chevron_right": 0xF054, "chevron_left": 0xF053, "home": 0xF015,
    "bookmark": 0xF02E, "usb": 0xF287, "plug": 0xF1E6, "warning": 0xF071, "signal": 0xF012,
    "moon": 0xF186, "sun": 0xF185, "adjust": 0xF042, "language": 0xF1AB, "globe": 0xF0AC,
    "microchip": 0xF2DB, "memory": 0xF538, "history": 0xF1DA, "layers": 0xF5FD, "tag": 0xF02B,
    "guitar": 0xF7A6, "hourglass": 0xF254, "xmark": 0xF00D, "circle": 0xF111, "dot_circle": 0xF192,
    "file_audio": 0xF1C7, "ellipsis": 0xF141, "download": 0xF019, "link": 0xF0C1, "key": 0xF084,
    "stream": 0xF550, "tower": 0xF519, "exchange": 0xF362, "play_circle": 0xF144, "stopwatch": 0xF2F2,
    "eject": 0xF052, "tachometer": 0xF3FD, "sort_alpha": 0xF15D, "arrow_right": 0xF061,
    "image": 0xF03E, "exclamation": 0xF06A, "question": 0xF059, "file": 0xF15C, "upload": 0xF093,
    "toggle_on": 0xF205, "toggle_off": 0xF204, "microphone_alt": 0xF3C9, "lock_open": 0xF3C1,
}

# The large letter shown while scrolling fast: A-Z, А-Я, Ё, '#', digits.
LETTER_SYMBOLS = "#0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZАБВГДЕЁЖЗИЙКЛМНОПРСТУФХЦЧШЩЪЫЬЭЮЯ"

# name, size, Inter weight, with icons
FONTS = [
    ("ui_font_12", 12, "Medium", True),
    ("ui_font_14", 14, "Regular", True),
    ("ui_font_16", 16, "Regular", True),
    ("ui_font_20", 20, "SemiBold", True),
]
LETTER_FONT = ("ui_font_56", 56, "Bold")

# Large icons for empty states and system screens (no card, USB, low battery...).
BIG_ICON_FONT = ("ui_font_icons_40", 40)
BIG_ICONS = ["music", "list_ol", "list", "sd_card", "warning", "usb", "bat_empty", "microchip", "headphones",
             "folder", "heart", "bluetooth", "globe", "stream", "book", "lock", "lock_open", "vol_up", "vol_down",
             "vol_off"]


def fetch(url: str, sha256: str, name: str) -> bytes:
    os.makedirs(CACHE, exist_ok=True)
    path = os.path.join(CACHE, name)
    data = None
    if os.path.exists(path):
        with open(path, "rb") as f:
            data = f.read()
        if hashlib.sha256(data).hexdigest() != sha256:
            data = None
    if data is None:
        print(f"download {url}")
        with urllib.request.urlopen(url, timeout=120) as r:
            data = r.read()
        digest = hashlib.sha256(data).hexdigest()
        if digest != sha256:
            sys.exit(f"checksum mismatch for {name}: {digest}")
        with open(path, "wb") as f:
            f.write(data)
    return data


def prepare_inputs() -> dict[str, str]:
    zdata = fetch(INTER_URL, INTER_SHA256, f"Inter-{INTER_VERSION}.zip")
    files = {}
    with zipfile.ZipFile(io.BytesIO(zdata)) as z:
        for weight in ("Regular", "Medium", "SemiBold", "Bold"):
            dst = os.path.join(CACHE, f"Inter-{weight}.ttf")
            with open(dst, "wb") as f:
                f.write(z.read(f"extras/ttf/Inter-{weight}.ttf"))
            files[weight] = dst
        with open(os.path.join(OUT_DIR, "LICENSE-Inter.txt"), "wb") as f:
            f.write(z.read("LICENSE.txt"))
    fa = os.path.join(CACHE, "FontAwesome5-Solid+Brands+Regular.woff")
    fa_data = fetch(FA_URL, FA_SHA256, os.path.basename(fa))
    with open(fa, "wb") as f:
        f.write(fa_data)
    files["fa"] = fa
    return files


def npx() -> str:
    exe = shutil.which("npx") or shutil.which("npx.cmd")
    if not exe:
        sys.exit("npx not found: install Node.js")
    return exe


def run_conv(args: list[str]) -> None:
    cmd = [npx(), "--yes", LV_FONT_CONV] + args
    res = subprocess.run(cmd, capture_output=True, text=True)
    if res.returncode != 0:
        sys.stderr.write(res.stdout + res.stderr)
        sys.exit(f"lv_font_conv failed for {args[args.index('-o') + 1]}")


def inter_metrics(ttf: str) -> tuple[float, float]:
    """Typographic ascender and descender of a TrueType font, in em (from 'hhea'/'head')."""
    with open(ttf, "rb") as f:
        data = f.read()
    num_tables = struct.unpack(">H", data[4:6])[0]
    tables = {}
    for i in range(num_tables):
        tag, _, offset, _ = struct.unpack(">4sIII", data[12 + 16 * i:28 + 16 * i])
        tables[tag] = offset
    upem = struct.unpack(">H", data[tables[b"head"] + 18:tables[b"head"] + 20])[0]
    asc, desc = struct.unpack(">hh", data[tables[b"hhea"] + 4:tables[b"hhea"] + 8])
    return asc / upem, -desc / upem


def postprocess(path: str, size: int, metrics: tuple[float, float] | None) -> int:
    """Add the SPDX header, strip local paths, use the typographic line height.

    lv_font_conv sets line_height from the tallest glyph (stacked Vietnamese marks),
    which spaces lines far apart. Inter's own ascender/descender give a normal line;
    tall marks still render because LVGL labels extend their draw area by line_height/4.
    Returns the glyph bitmap size in bytes.
    """
    with open(path, encoding="utf-8") as f:
        text = f.read()
    header = ("// SPDX-License-Identifier: OFL-1.1\n"
              "// Generated by tools/fonts/build_fonts.py from Inter " + INTER_VERSION +
              " (OFL-1.1) and Font Awesome 5 Free (icons CC BY 4.0, font OFL-1.1). Do not edit.\n")
    if not text.startswith("// SPDX"):
        text = header + text
    text = text.replace(CACHE + os.sep, "").replace(OUT_DIR + os.sep, "")
    if metrics:  # icon-only fonts keep the metrics lv_font_conv computed
        asc, desc = metrics
        line_height = int(round((asc + desc) * size))
        base_line = int(round(desc * size))
        text = re.sub(r"\.line_height = \d+,", f".line_height = {line_height},", text)
        text = re.sub(r"\.base_line = \d+,", f".base_line = {base_line},", text)
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)
    m = re.search(r"glyph_bitmap\[\] = \{(.*?)\};", text, re.S)
    return len(re.findall(r"0x[0-9a-fA-F]{1,2}\b", m.group(1))) if m else 0


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--check", action="store_true", help="only verify downloads and report sizes")
    opts = ap.parse_args()
    os.makedirs(OUT_DIR, exist_ok=True)
    files = prepare_inputs()
    icon_range = ",".join(hex(cp) for cp in sorted(set(ICONS.values())))
    total = 0
    jobs = []
    for name, size, weight, icons in FONTS:
        args = ["--size", str(size), "--bpp", "4", "--format", "lvgl", "--no-compress",
                "--lv-include", "lvgl.h", "--lv-font-name", name,
                "--font", files[weight]]
        for r in TEXT_RANGES:
            args += ["-r", r]
        if icons:
            args += ["--font", files["fa"], "-r", icon_range]
        jobs.append((name, size, weight, args))
    name, size, weight = LETTER_FONT
    jobs.append((name, size, weight, ["--size", str(size), "--bpp", "4", "--format", "lvgl", "--no-compress",
                        "--lv-include", "lvgl.h", "--lv-font-name", name,
                        "--font", files[weight], "--symbols", LETTER_SYMBOLS]))
    name, size = BIG_ICON_FONT
    big_range = ",".join(hex(ICONS[k]) for k in BIG_ICONS)
    jobs.append((name, size, None, ["--size", str(size), "--bpp", "4", "--format", "lvgl", "--no-compress",
                                    "--lv-include", "lvgl.h", "--lv-font-name", name,
                                    "--lv-fallback", "ui_font_20",  # other glyphs render at 20 px
                                    "--font", files["fa"], "-r", big_range]))
    for name, size, weight, args in jobs:
        out = os.path.join(OUT_DIR, name + ".c")
        if not opts.check:
            run_conv(args + ["-o", out])
        metrics = inter_metrics(files[weight]) if weight else None
        nbytes = postprocess(out, size, metrics) if os.path.exists(out) else 0
        total += nbytes
        print(f"{name:16s} bitmaps {nbytes / 1024:7.1f} KiB")
    print(f"total bitmaps {total / 1024:.1f} KiB (plus glyph tables and kerning)")


if __name__ == "__main__":
    main()
