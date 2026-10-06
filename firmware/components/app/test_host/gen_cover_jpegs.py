#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Generate the album-art test pictures in data/covers/ (Pillow required).

Every picture shows the same pattern, which test_app.c recomputes to check the decoded and
scaled result: red rises from left to right, green from top to bottom, blue is a triangle wave
along x + 2y. One file per JPEG layout TJpgDec handles (4:4:4, 4:2:2, 4:2:0, grayscale,
restart markers, optimized Huffman tables, sizes that are no multiple of the MCU) plus the
ones it must refuse (progressive JPEG, CMYK, PNG).

    python firmware/components/app/test_host/gen_cover_jpegs.py
"""
import os

from PIL import Image

OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "data", "covers")


def pattern(w, h):
    # Must match cover_pattern() in test_app.c.
    img = Image.new("RGB", (w, h))
    px = img.load()
    for y in range(h):
        for x in range(w):
            r = x * 255 // (w - 1) if w > 1 else 0
            g = y * 255 // (h - 1) if h > 1 else 0
            t = (x + 2 * y) % 256
            b = 2 * t if t < 128 else 2 * (255 - t) + 1
            px[x, y] = (r, g, b)
    return img


def main():
    os.makedirs(OUT, exist_ok=True)
    jobs = [
        # name, size, save options
        ("s444_160x120.jpg", (160, 120), dict(quality=92, subsampling=0)),
        ("s420_600x600.jpg", (600, 600), dict(quality=85, subsampling=2, optimize=True)),
        ("s422_1203x1001.jpg", (1203, 1001), dict(quality=70, subsampling=1)),
        ("s420_rst_1301x1250.jpg", (1301, 1250), dict(quality=70, subsampling=2, restart_marker_blocks=3)),
        ("prog_300x300.jpg", (300, 300), dict(quality=85, progressive=True)),
    ]
    for name, (w, h), opts in jobs:
        pattern(w, h).save(os.path.join(OUT, name), "JPEG", **opts)
    pattern(333, 217).convert("L").save(os.path.join(OUT, "gray_333x217.jpg"), "JPEG", quality=90)
    pattern(64, 64).convert("CMYK").save(os.path.join(OUT, "cmyk_64x64.jpg"), "JPEG", quality=90)
    pattern(40, 30).save(os.path.join(OUT, "png_40x30.png"), "PNG")
    for f in sorted(os.listdir(OUT)):
        print(f, os.path.getsize(os.path.join(OUT, f)))


if __name__ == "__main__":
    main()
