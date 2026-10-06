#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Package ESP-IDF build output into release files and the web flasher site.

For every board it writes to the output folder:

  esp32-music-player-<version>-<board>-full.bin  single image for address 0x0: bootloader,
                                                 partition table, OTA data and the app,
                                                 merged with `esptool merge-bin`
  esp32-music-player-<version>-<board>-app.bin   the app alone: OTA upload in the web
                                                 interface or /update/firmware.bin on the card
  esp32-music-player-<version>-<board>.elf       symbols for decoding crash dumps (--elf)
  manifest-<board>.json                          ESP Web Tools manifest for the web flasher

`package` checks that the app image carries the release version: esp_app_desc_t.version
must be "<version>+<board>" ("<version>.<board>" when the version has build metadata),
which is what firmware/CMakeLists.txt makes of -DPLAYER_VERSION=<version>.

`licenses` writes esp32-music-player-<version>-licenses.txt: NOTICE, the texts of the
licenses used in the firmware and the notices of ESP-IDF parts that are too long for
NOTICE (COPYING.picolibc, read from the ESP-IDF tree).

`site` turns those files into a static web flasher (web-flasher/index.html, manifests
and images in firmware/, the license file as licenses.txt), ready for GitHub Pages or
`python -m http.server`.

Offsets and flash settings come from <build-dir>/flasher_args.json written by idf.py,
the app size limit from the partition table in the build folder.

Usage:
  python tools/release/make_release.py all --version 0.1.0 \\
      --build lite=firmware/build-lite --build pro=firmware/build-pro --out dist
  python tools/release/make_release.py package --board lite --build-dir firmware/build-lite \\
      --version 0.1.0 --out dist
  python tools/release/make_release.py licenses --version 0.1.0 --idf-path "$IDF_PATH" --out dist
  python tools/release/make_release.py site --dist dist --out dist/web-flasher --zip
  python tools/release/make_release.py checksums --dist dist
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import zipfile
from dataclasses import dataclass
from typing import Dict, List, Optional, Sequence, Tuple

REPO_ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
PROJECT = "esp32-music-player"
DEFAULT_SITE_SRC = os.path.join(REPO_ROOT, "web-flasher")

BOARD_TITLES = {
    "lite": "Lite (ESP32-DevKitC-VE, 8 MB flash)",
    "pro": "Pro rev A (16 MB flash, draft)",
}

PART_ENTRY = struct.Struct("<HBBII16sI")
PART_MAGIC = 0x50AA
PART_MD5_MAGIC = 0xEBEB
PART_TYPE_APP = 0x00

VERSION_RE = re.compile(r"^[0-9][0-9A-Za-z.+_-]{0,63}$")
BOARD_RE = re.compile(r"^[a-z0-9][a-z0-9-]{0,31}$")

# esp_image_header_t (24 bytes) and the first esp_image_segment_header_t (8 bytes) precede
# esp_app_desc_t: magic word, secure version, 2 reserved words, then version[32] and
# project_name[32] (components/esp_app_format/include/esp_app_desc.h).
IMAGE_MAGIC = 0xE9
APP_DESC_OFFSET = 24 + 8
APP_DESC_MAGIC = 0xABCD5432
APP_DESC_VERSION = APP_DESC_OFFSET + 16
APP_DESC_PROJECT = APP_DESC_VERSION + 32

# License texts in LICENSES/ that apply to code in the firmware image: the same list as the
# on-device bundle in firmware/components/app/CMakeLists.txt.
FIRMWARE_LICENSES = [
    ("Apache License 2.0 (firmware, ESP-IDF, espressif/mdns)", "Apache-2.0.txt"),
    ("MIT License (LVGL, stb_vorbis, FreeRTOS, Xtensa HAL, http_parser)", "MIT.txt"),
    ("MIT No Attribution (dr_flac)", "MIT-0.txt"),
    ("CC0 1.0 Universal (minimp3)", "CC0-1.0.txt"),
    ("SIL Open Font License 1.1 (Inter, Font Awesome font)", "OFL-1.1.txt"),
    ("Creative Commons Attribution 4.0 (Font Awesome icons)", "CC-BY-4.0.txt"),
]
# Notices of ESP-IDF parts in the firmware image that NOTICE only points to (too long for the
# on-device viewer), relative to $IDF_PATH/components.
IDF_NOTICE_FILES = [
    ("picolibc, the C library (COPYING.picolibc from ESP-IDF)", "esp_libc/COPYING.picolibc"),
]


class ReleaseError(Exception):
    """A problem with the inputs; printed without a traceback."""


@dataclass
class Partition:
    label: str
    type: int
    subtype: int
    offset: int
    size: int


@dataclass
class BuildInfo:
    build_dir: str
    chip: str
    flash_mode: str
    flash_size: str
    flash_freq: str
    parts: List[Tuple[int, str]]  # (offset, absolute path), sorted by offset
    app_offset: int
    app_path: str
    partition_table_path: Optional[str]
    elf_path: Optional[str]


# ---------------------------------------------------------------------------
# Inputs
# ---------------------------------------------------------------------------
def normalize_version(version: str) -> str:
    v = version.strip()
    if v[:1] in ("v", "V") and v[1:2].isdigit():
        v = v[1:]
    if not VERSION_RE.match(v):
        raise ReleaseError(f"invalid version '{version}': starts with a digit, then letters, digits, '.', '+', '-', '_'")
    return v


def parse_partition_table(data: bytes) -> List[Partition]:
    """Parse an ESP-IDF binary partition table (32-byte entries, 0xAA50 magic)."""
    parts: List[Partition] = []
    for pos in range(0, len(data) - PART_ENTRY.size + 1, PART_ENTRY.size):
        magic, ptype, subtype, offset, size, label, _flags = PART_ENTRY.unpack_from(data, pos)
        if magic == PART_MD5_MAGIC or magic == 0xFFFF:
            break
        if magic != PART_MAGIC:
            raise ReleaseError(f"partition table: bad entry magic 0x{magic:04x} at byte {pos}")
        name = label.split(b"\0", 1)[0].decode("ascii", "replace")
        parts.append(Partition(name, ptype, subtype, offset, size))
    if not parts:
        raise ReleaseError("partition table is empty")
    return parts


def read_app_desc(path: str) -> Tuple[str, str]:
    """(version, project name) from the esp_app_desc_t of an ESP-IDF app image."""
    with open(path, "rb") as f:
        head = f.read(APP_DESC_PROJECT + 32)
    if len(head) < APP_DESC_PROJECT + 32 or head[0] != IMAGE_MAGIC:
        raise ReleaseError(f"{path} is not an ESP32 app image")
    (magic,) = struct.unpack_from("<I", head, APP_DESC_OFFSET)
    if magic != APP_DESC_MAGIC:
        raise ReleaseError(f"{path} has no application description (esp_app_desc_t)")

    def text(off: int) -> str:
        return head[off:off + 32].split(b"\0", 1)[0].decode("ascii", "replace")

    return text(APP_DESC_VERSION), text(APP_DESC_PROJECT)


def image_version(version: str, board: str) -> str:
    """The version string firmware/CMakeLists.txt makes of -DPLAYER_VERSION and the board."""
    return f"{version}.{board}" if "+" in version else f"{version}+{board}"


def app_slot_size(parts: Sequence[Partition]) -> int:
    """Size of the smallest app partition: every OTA slot must hold the image."""
    sizes = [p.size for p in parts if p.type == PART_TYPE_APP]
    if not sizes:
        raise ReleaseError("partition table has no app partition")
    return min(sizes)


def read_build(build_dir: str) -> BuildInfo:
    build_dir = os.path.abspath(build_dir)
    args_path = os.path.join(build_dir, "flasher_args.json")
    if not os.path.isfile(args_path):
        raise ReleaseError(f"{args_path} not found: build the firmware with idf.py first")
    with open(args_path, encoding="utf-8") as f:
        fa = json.load(f)
    try:
        settings = fa["flash_settings"]
        files = fa["flash_files"]
        app = fa["app"]
    except KeyError as e:
        raise ReleaseError(f"{args_path}: missing key {e}") from None
    chip = fa.get("extra_esptool_args", {}).get("chip", "esp32")

    parts: List[Tuple[int, str]] = []
    for off, rel in files.items():
        path = os.path.join(build_dir, rel)
        if not os.path.isfile(path):
            raise ReleaseError(f"{path} listed in flasher_args.json does not exist")
        parts.append((int(off, 0), path))
    parts.sort()

    pt = fa.get("partition-table", {}).get("file")
    pt_path = os.path.join(build_dir, pt) if pt else None
    app_path = os.path.join(build_dir, app["file"])
    elf = os.path.splitext(app_path)[0] + ".elf"
    return BuildInfo(
        build_dir=build_dir, chip=chip,
        flash_mode=settings.get("flash_mode", "keep"),
        flash_size=settings.get("flash_size", "keep"),
        flash_freq=settings.get("flash_freq", "keep"),
        parts=parts, app_offset=int(app["offset"], 0), app_path=app_path,
        partition_table_path=pt_path if pt_path and os.path.isfile(pt_path) else None,
        elf_path=elf if os.path.isfile(elf) else None)


# ---------------------------------------------------------------------------
# Merging
# ---------------------------------------------------------------------------
def merge_python(parts: Sequence[Tuple[int, str]], out_path: str) -> None:
    """Same layout as `esptool merge-bin` with flash settings kept: the image starts at
    address 0, gaps are 0xFF."""
    blobs = []
    for off, path in sorted(parts):
        with open(path, "rb") as f:
            blobs.append((off, f.read()))
    end = 0
    for off, data in blobs:
        if off < end:
            raise ReleaseError(f"image at 0x{off:x} overlaps the previous one (ends at 0x{end:x})")
        end = off + len(data)
    image = bytearray(b"\xff" * end)
    for off, data in blobs:
        image[off:off + len(data)] = data
    with open(out_path, "wb") as f:
        f.write(image)


def esptool_command() -> Optional[Tuple[List[str], int]]:
    """(command prefix, major version) of an esptool usable from this Python, or None."""
    try:
        res = subprocess.run([sys.executable, "-m", "esptool", "version"], check=True,
                             stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=60)
    except (OSError, subprocess.CalledProcessError, subprocess.TimeoutExpired):
        return None
    m = re.search(r"v?(\d+)\.(\d+)", res.stdout.decode("utf-8", "replace"))
    major = int(m.group(1)) if m else 4
    return [sys.executable, "-m", "esptool"], major


def merge_esptool(info: BuildInfo, out_path: str, tool: Tuple[List[str], int]) -> None:
    cmd, major = tool
    sub = "merge-bin" if major >= 5 else "merge_bin"
    args = [*cmd, "--chip", info.chip, sub, "-o", out_path,
            "-fm", info.flash_mode, "-ff", info.flash_freq, "-fs", info.flash_size]
    for off, path in info.parts:
        args += [hex(off), path]
    res = subprocess.run(args, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    if res.returncode != 0:
        raise ReleaseError("esptool merge failed:\n" + res.stdout.decode("utf-8", "replace"))


# ---------------------------------------------------------------------------
# Outputs
# ---------------------------------------------------------------------------
def file_names(version: str, board: str) -> Dict[str, str]:
    base = f"{PROJECT}-{version}-{board}"
    return {"full": f"{base}-full.bin", "app": f"{base}-app.bin", "elf": f"{base}.elf",
            "manifest": f"manifest-{board}.json"}


def manifest_for(board: str, version: str, full_name: str) -> dict:
    title = BOARD_TITLES.get(board, board)
    return {
        "name": f"{PROJECT} {title}",
        "version": version,
        # The merged image rewrites NVS anyway; settings and the library live on the card.
        "new_install_prompt_erase": True,
        # The firmware does not speak Improv Serial, do not wait for it after flashing.
        "new_install_improv_wait_time": 0,
        "builds": [{"chipFamily": "ESP32", "parts": [{"path": f"firmware/{full_name}", "offset": 0}]}],
    }


def package(board: str, build_dir: str, version: str, out_dir: str, merger: str = "auto",
            with_elf: bool = False, check_version: bool = True, log=print) -> Dict[str, str]:
    if not BOARD_RE.match(board):
        raise ReleaseError(f"invalid board name '{board}'")
    version = normalize_version(version)
    info = read_build(build_dir)
    names = file_names(version, board)

    # The version in the image is what Settings -> About, /api/system and the OTA checks
    # report; a release whose images say something else cannot be told apart in bug reports.
    built, _project = read_app_desc(info.app_path)
    expected = image_version(version, board)
    if built != expected:
        msg = (f"{board}: the app image reports version '{built}', the release is '{expected}': "
               f"build it with -DPLAYER_VERSION={version}")
        if check_version:
            raise ReleaseError(msg)
        log(f"warning: {msg}")
    os.makedirs(out_dir, exist_ok=True)

    app_size = os.path.getsize(info.app_path)
    if info.partition_table_path:
        with open(info.partition_table_path, "rb") as f:
            slot = app_slot_size(parse_partition_table(f.read()))
        if app_size > slot:
            raise ReleaseError(f"{board}: app is {app_size} bytes, the OTA slot holds {slot} bytes "
                               f"({app_size - slot} too many)")
        log(f"{board}: app {app_size} bytes, {100.0 * app_size / slot:.1f} % of the {slot // 1024} KiB slot")
    else:
        log(f"{board}: app {app_size} bytes (no partition table in the build folder, size not checked)")

    full_path = os.path.join(out_dir, names["full"])
    tool = esptool_command() if merger in ("auto", "esptool") else None
    if merger == "esptool" and tool is None:
        raise ReleaseError("esptool not found: python -m pip install esptool")
    if tool:
        merge_esptool(info, full_path, tool)
    else:
        if merger == "auto":
            log("esptool not found, merging with the built-in merger (flash settings kept as built)")
        merge_python(info.parts, full_path)

    shutil.copyfile(info.app_path, os.path.join(out_dir, names["app"]))
    outputs = {"full": full_path, "app": os.path.join(out_dir, names["app"])}
    if with_elf:
        if not info.elf_path:
            raise ReleaseError(f"{board}: ELF file not found next to {info.app_path}")
        shutil.copyfile(info.elf_path, os.path.join(out_dir, names["elf"]))
        outputs["elf"] = os.path.join(out_dir, names["elf"])

    manifest_path = os.path.join(out_dir, names["manifest"])
    with open(manifest_path, "w", encoding="utf-8", newline="\n") as f:
        json.dump(manifest_for(board, version, names["full"]), f, indent=2)
        f.write("\n")
    outputs["manifest"] = manifest_path
    log(f"{board}: {names['full']} ({os.path.getsize(full_path)} bytes), {names['app']}, {names['manifest']}")
    return outputs


def licenses_name(version: str) -> str:
    return f"{PROJECT}-{version}-licenses.txt"


def write_licenses(version: str, out_dir: str, idf_path: str, repo_root: str = REPO_ROOT, log=print) -> str:
    """One text file with every notice and license text that the firmware binary must carry."""
    version = normalize_version(version)
    sources = [("NOTICE", os.path.join(repo_root, "NOTICE"))]
    sources += [(title, os.path.join(repo_root, "LICENSES", name)) for title, name in FIRMWARE_LICENSES]
    sources += [(title, os.path.join(idf_path, "components", *rel.split("/"))) for title, rel in IDF_NOTICE_FILES]
    parts = []
    for title, path in sources:
        if not os.path.isfile(path):
            raise ReleaseError(f"license file not found: {path}")
        with open(path, encoding="utf-8", errors="replace") as f:
            body = f.read().replace("\r\n", "\n").rstrip("\n")
        parts.append(f"==== {title} ====\n\n{body}\n")
    os.makedirs(out_dir, exist_ok=True)
    out = os.path.join(out_dir, licenses_name(version))
    head = (f"{PROJECT} {version}: copyright notices and license texts of the software in the firmware.\n"
            "Source code: https://github.com/olerast67/esp32-music-player\n\n")
    with open(out, "w", encoding="utf-8", newline="\n") as f:
        f.write(head + "\n\n".join(parts))
    log(f"licenses: {out} ({os.path.getsize(out)} bytes)")
    return out


def build_site(dist: str, out: str, site_src: str = DEFAULT_SITE_SRC, make_zip: bool = False,
               log=print) -> str:
    """Static web flasher: index.html and assets from site_src, manifests and images from dist,
    and the license file of the release as licenses.txt."""
    manifests = sorted(f for f in os.listdir(dist) if re.match(r"^manifest-[a-z0-9-]+\.json$", f))
    if not manifests:
        raise ReleaseError(f"no manifest-*.json in {dist}: run the package step first")
    if not os.path.isfile(os.path.join(site_src, "index.html")):
        raise ReleaseError(f"{site_src}/index.html not found")
    if os.path.abspath(out) == os.path.abspath(dist):
        raise ReleaseError("the site folder must differ from the dist folder")
    if os.path.isdir(out):
        shutil.rmtree(out)
    os.makedirs(os.path.join(out, "firmware"))

    for name in os.listdir(site_src):
        src = os.path.join(site_src, name)
        if name.startswith("manifest-") or name.startswith(".") or name.endswith(".md"):
            continue  # manifest templates are replaced by the ones of this release
        if os.path.isdir(src):
            shutil.copytree(src, os.path.join(out, name))
        else:
            shutil.copyfile(src, os.path.join(out, name))

    for man in manifests:
        with open(os.path.join(dist, man), encoding="utf-8") as f:
            data = json.load(f)
        for build in data.get("builds", []):
            for part in build.get("parts", []):
                rel = part["path"]
                src = os.path.join(dist, os.path.basename(rel))
                if not os.path.isfile(src):
                    raise ReleaseError(f"{man} refers to {rel}, but {src} does not exist")
                shutil.copyfile(src, os.path.join(out, rel))
        shutil.copyfile(os.path.join(dist, man), os.path.join(out, man))
    lic = sorted(f for f in os.listdir(dist) if f.endswith("-licenses.txt"))
    if lic:
        shutil.copyfile(os.path.join(dist, lic[-1]), os.path.join(out, "licenses.txt"))
    else:
        log("site: no *-licenses.txt in the dist folder, the page hides its license link")
    log(f"site: {out} ({', '.join(manifests + lic)})")

    if make_zip:
        zip_path = out.rstrip("/\\") + ".zip"
        with zipfile.ZipFile(zip_path, "w", zipfile.ZIP_DEFLATED) as z:
            top = os.path.basename(out.rstrip("/\\"))
            for dirpath, _dirs, files in os.walk(out):
                for fn in sorted(files):
                    full = os.path.join(dirpath, fn)
                    z.write(full, os.path.join(top, os.path.relpath(full, out)))
        log(f"site: {zip_path}")
        return zip_path
    return out


def write_checksums(dist: str, log=print) -> str:
    path = os.path.join(dist, "SHA256SUMS.txt")
    lines = []
    for name in sorted(os.listdir(dist)):
        full = os.path.join(dist, name)
        if not os.path.isfile(full) or name == "SHA256SUMS.txt":
            continue
        h = hashlib.sha256()
        with open(full, "rb") as f:
            for chunk in iter(lambda: f.read(1 << 20), b""):
                h.update(chunk)
        lines.append(f"{h.hexdigest()}  {name}")
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(lines) + "\n")
    log(f"checksums: {path} ({len(lines)} files)")
    return path


# ---------------------------------------------------------------------------
def _parse_build_arg(value: str) -> Tuple[str, str]:
    if "=" not in value:
        raise argparse.ArgumentTypeError("expected BOARD=BUILD_DIR, e.g. lite=firmware/build-lite")
    board, path = value.split("=", 1)
    return board.strip(), path.strip()


def main(argv: Optional[Sequence[str]] = None) -> int:
    ap = argparse.ArgumentParser(description="Package firmware builds for a release.")
    sub = ap.add_subparsers(dest="cmd", required=True)

    p = sub.add_parser("package", help="merged image, app image and manifest for one board")
    p.add_argument("--board", required=True)
    p.add_argument("--build-dir", required=True)
    p.add_argument("--version", required=True)
    p.add_argument("--out", default="dist")
    p.add_argument("--merger", choices=("auto", "esptool", "python"), default="auto")
    p.add_argument("--elf", action="store_true", help="also copy the ELF file")
    p.add_argument("--no-version-check", action="store_true",
                   help="package even when the app image reports another version")

    lic = sub.add_parser("licenses", help="notices and license texts of the firmware in one file")
    lic.add_argument("--version", required=True)
    lic.add_argument("--idf-path", default=os.environ.get("IDF_PATH", ""), help="ESP-IDF tree (default: $IDF_PATH)")
    lic.add_argument("--out", default="dist")

    s = sub.add_parser("site", help="static web flasher from packaged boards")
    s.add_argument("--dist", default="dist")
    s.add_argument("--out", default=os.path.join("dist", "web-flasher"))
    s.add_argument("--site-src", default=DEFAULT_SITE_SRC)
    s.add_argument("--zip", action="store_true", help="also write <out>.zip")

    c = sub.add_parser("checksums", help="SHA256SUMS.txt for the files in the dist folder")
    c.add_argument("--dist", default="dist")

    a = sub.add_parser("all", help="package every board, build the site and the checksums")
    a.add_argument("--version", required=True)
    a.add_argument("--build", action="append", type=_parse_build_arg, required=True,
                   metavar="BOARD=BUILD_DIR")
    a.add_argument("--out", default="dist")
    a.add_argument("--merger", choices=("auto", "esptool", "python"), default="auto")
    a.add_argument("--elf", action="store_true")
    a.add_argument("--site-src", default=DEFAULT_SITE_SRC)
    a.add_argument("--no-version-check", action="store_true")
    a.add_argument("--idf-path", default=os.environ.get("IDF_PATH", ""),
                   help="ESP-IDF tree for the license file (default: $IDF_PATH; without it no license file)")

    args = ap.parse_args(argv)
    try:
        if args.cmd == "package":
            package(args.board, args.build_dir, args.version, args.out, args.merger, args.elf,
                    check_version=not args.no_version_check)
        elif args.cmd == "licenses":
            if not args.idf_path:
                raise ReleaseError("licenses: pass --idf-path or set IDF_PATH")
            write_licenses(args.version, args.out, args.idf_path)
        elif args.cmd == "site":
            build_site(args.dist, args.out, args.site_src, args.zip)
        elif args.cmd == "checksums":
            write_checksums(args.dist)
        else:
            version = normalize_version(args.version)
            for board, build_dir in args.build:
                package(board, build_dir, version, args.out, args.merger, args.elf,
                        check_version=not args.no_version_check)
            if args.idf_path:
                write_licenses(version, args.out, args.idf_path)
            else:
                print("make_release: no --idf-path and no IDF_PATH, the license file is not written")
            build_site(args.out, os.path.join(args.out, f"{PROJECT}-{version}-web-flasher"), args.site_src,
                       make_zip=True)
            shutil.rmtree(os.path.join(args.out, f"{PROJECT}-{version}-web-flasher"))
            write_checksums(args.out)
    except ReleaseError as e:
        print(f"make_release: {e}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
