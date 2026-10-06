#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Tests for make_release.py: python -m unittest discover -s tools/release -v

The esptool comparison runs when MAKE_RELEASE_BUILD_DIR points to a real ESP-IDF build
folder (for example firmware/build-lite) and esptool is installed.
"""
from __future__ import annotations

import hashlib
import json
import os
import re
import struct
import sys
import tempfile
import unittest
import zipfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import make_release as mr  # noqa: E402

KB = 1024
MB = 1024 * KB
APP_DESC_END = mr.APP_DESC_PROJECT + 32


def partition_table(entries):
    """Binary partition table: entries = [(label, type, subtype, offset, size)]."""
    out = b""
    for label, ptype, subtype, offset, size in entries:
        out += mr.PART_ENTRY.pack(mr.PART_MAGIC, ptype, subtype, offset, size, label.encode(), 0)
    out += struct.pack("<H", mr.PART_MD5_MAGIC) + b"\xff" * 14 + hashlib.md5(out).digest()
    return out + b"\xff" * (3 * KB - len(out))


def fake_app(size, version="0.1.0+lite", project="esp32_music_player"):
    """App image bytes: image header, first segment header, esp_app_desc_t, filler."""
    header = bytes([mr.IMAGE_MAGIC, 4, 2, 0x2F]) + b"\0" * 20
    segment = struct.pack("<II", 0x3F400020, 256)
    desc = struct.pack("<IIII", mr.APP_DESC_MAGIC, 0, 0, 0)
    desc += version.encode().ljust(32, b"\0") + project.encode().ljust(32, b"\0")
    head = header + segment + desc
    filler = (os.urandom(61) * (size // 61 + 1))[: max(0, size - len(head))]
    return head + filler


LITE_TABLE = [
    ("nvs", 1, 2, 0x9000, 24 * KB),
    ("otadata", 1, 0, 0xF000, 8 * KB),
    ("phy_init", 1, 1, 0x11000, 4 * KB),
    ("ota_0", 0, 0x10, 0x20000, 3 * MB),
    ("ota_1", 0, 0x11, 0x320000, 3 * MB),
    ("assets", 1, 0x82, 0x620000, 1856 * KB),
    ("coredump", 1, 3, 0x7F0000, 64 * KB),
]


class FakeBuild:
    """A folder that looks like `idf.py build` output."""

    def __init__(self, root, app_size=200 * KB, table=None, with_elf=True, version="0.1.0+lite"):
        self.dir = os.path.join(root, "build-lite")
        os.makedirs(os.path.join(self.dir, "bootloader"))
        os.makedirs(os.path.join(self.dir, "partition_table"))
        self.bootloader = b"\xe9\x03\x02\x2f" + bytes(range(256)) * 100
        self.table = partition_table(table or LITE_TABLE)
        self.otadata = b"\xff" * (8 * KB)
        self.app = fake_app(app_size, version)
        self._write("bootloader/bootloader.bin", self.bootloader)
        self._write("partition_table/partition-table.bin", self.table)
        self._write("ota_data_initial.bin", self.otadata)
        self._write("esp32_music_player.bin", self.app)
        if with_elf:
            self._write("esp32_music_player.elf", b"\x7fELF" + b"\0" * 60)
        args = {
            "flash_settings": {"flash_mode": "dio", "flash_size": "8MB", "flash_freq": "80m"},
            "flash_files": {
                "0x1000": "bootloader/bootloader.bin",
                "0x8000": "partition_table/partition-table.bin",
                "0xf000": "ota_data_initial.bin",
                "0x20000": "esp32_music_player.bin",
            },
            "partition-table": {"offset": "0x8000", "file": "partition_table/partition-table.bin"},
            "app": {"offset": "0x20000", "file": "esp32_music_player.bin"},
            "extra_esptool_args": {"chip": "esp32"},
        }
        self._write("flasher_args.json", json.dumps(args).encode())

    def _write(self, rel, data):
        with open(os.path.join(self.dir, rel), "wb") as f:
            f.write(data)


def quiet(*_args, **_kw):
    pass


class PartitionTableTest(unittest.TestCase):
    def test_parse_lite_layout(self):
        parts = mr.parse_partition_table(partition_table(LITE_TABLE))
        self.assertEqual([p.label for p in parts], [e[0] for e in LITE_TABLE])
        self.assertEqual(mr.app_slot_size(parts), 3 * MB)

    def test_smallest_app_slot_wins(self):
        table = [("factory", 0, 0, 0x10000, 1 * MB), ("ota_0", 0, 0x10, 0x110000, 2 * MB)]
        self.assertEqual(mr.app_slot_size(mr.parse_partition_table(partition_table(table))), 1 * MB)

    def test_bad_magic(self):
        with self.assertRaises(mr.ReleaseError):
            mr.parse_partition_table(b"\x12\x34" + b"\0" * 30)

    def test_no_app_partition(self):
        table = partition_table([("nvs", 1, 2, 0x9000, 24 * KB)])
        with self.assertRaises(mr.ReleaseError):
            mr.app_slot_size(mr.parse_partition_table(table))

    def test_empty_table(self):
        with self.assertRaises(mr.ReleaseError):
            mr.parse_partition_table(b"\xff" * 64)


class VersionTest(unittest.TestCase):
    def test_versions(self):
        self.assertEqual(mr.normalize_version("v0.1.0"), "0.1.0")
        self.assertEqual(mr.normalize_version("0.2.0-rc.1+g1234abc"), "0.2.0-rc.1+g1234abc")
        self.assertEqual(mr.normalize_version("0.0.0-dev+1a2b3c4"), "0.0.0-dev+1a2b3c4")
        for bad in ("", "../1.0", "1 0", "v", "v-", "dev", "1/2"):
            with self.assertRaises(mr.ReleaseError, msg=bad):
                mr.normalize_version(bad)


class AppDescTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()

    def tearDown(self):
        self.tmp.cleanup()

    def write(self, data):
        path = os.path.join(self.tmp.name, "app.bin")
        with open(path, "wb") as f:
            f.write(data)
        return path

    def test_reads_version_and_project(self):
        path = self.write(fake_app(4 * KB, "0.2.0-dev+abc1234.lite"))
        self.assertEqual(mr.read_app_desc(path), ("0.2.0-dev+abc1234.lite", "esp32_music_player"))

    def test_image_version_follows_firmware_cmake(self):
        self.assertEqual(mr.image_version("0.2.0", "lite"), "0.2.0+lite")
        self.assertEqual(mr.image_version("0.2.0-rc.1", "pro"), "0.2.0-rc.1+pro")
        self.assertEqual(mr.image_version("0.2.0-dev+abc1234", "lite"), "0.2.0-dev+abc1234.lite")

    def test_rejects_non_images(self):
        for data in (b"", b"\xe9" * 50, b"\x00" * 200, fake_app(200)[:APP_DESC_END - 1]):
            with self.assertRaises(mr.ReleaseError):
                mr.read_app_desc(self.write(data))
        bad_magic = bytearray(fake_app(200))
        bad_magic[mr.APP_DESC_OFFSET] ^= 0xFF
        with self.assertRaises(mr.ReleaseError):
            mr.read_app_desc(self.write(bytes(bad_magic)))


class MergeTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()

    def tearDown(self):
        self.tmp.cleanup()

    def blob(self, name, data):
        path = os.path.join(self.tmp.name, name)
        with open(path, "wb") as f:
            f.write(data)
        return path

    def test_layout_and_fill(self):
        a = self.blob("a", b"\x01\x02")
        b = self.blob("b", b"\x03")
        out = os.path.join(self.tmp.name, "out.bin")
        mr.merge_python([(0x10, b), (0x4, a)], out)
        with open(out, "rb") as f:
            data = f.read()
        self.assertEqual(len(data), 0x11)
        self.assertEqual(data[:4], b"\xff" * 4)
        self.assertEqual(data[4:6], b"\x01\x02")
        self.assertEqual(data[6:0x10], b"\xff" * 10)
        self.assertEqual(data[0x10:], b"\x03")

    def test_overlap_rejected(self):
        a = self.blob("a", b"\x00" * 16)
        b = self.blob("b", b"\x00")
        with self.assertRaises(mr.ReleaseError):
            mr.merge_python([(0, a), (8, b)], os.path.join(self.tmp.name, "out.bin"))


class PackageTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = self.tmp.name
        self.dist = os.path.join(self.root, "dist")

    def tearDown(self):
        self.tmp.cleanup()

    def test_package_outputs(self):
        fb = FakeBuild(self.root)
        out = mr.package("lite", fb.dir, "v0.1.0", self.dist, merger="python", with_elf=True, log=quiet)
        names = sorted(os.listdir(self.dist))
        self.assertEqual(names, [
            "esp32-music-player-0.1.0-lite-app.bin",
            "esp32-music-player-0.1.0-lite-full.bin",
            "esp32-music-player-0.1.0-lite.elf",
            "manifest-lite.json",
        ])
        with open(out["full"], "rb") as f:
            full = f.read()
        self.assertEqual(full[:0x1000], b"\xff" * 0x1000)
        self.assertEqual(full[0x1000:0x1000 + len(fb.bootloader)], fb.bootloader)
        self.assertEqual(full[0x8000:0x8000 + len(fb.table)], fb.table)
        self.assertEqual(full[0xF000:0xF000 + len(fb.otadata)], fb.otadata)
        self.assertEqual(full[0x20000:], fb.app)
        with open(out["app"], "rb") as f:
            self.assertEqual(f.read(), fb.app)

        with open(out["manifest"], encoding="utf-8") as f:
            man = json.load(f)
        self.assertEqual(man["version"], "0.1.0")
        self.assertEqual(man["builds"][0]["chipFamily"], "ESP32")
        self.assertEqual(man["builds"][0]["parts"],
                         [{"path": "firmware/esp32-music-player-0.1.0-lite-full.bin", "offset": 0}])
        self.assertIn("Lite", man["name"])

    def test_version_must_match_the_image(self):
        fb = FakeBuild(self.root)  # built without -DPLAYER_VERSION: 0.1.0+lite
        with self.assertRaises(mr.ReleaseError) as ctx:
            mr.package("lite", fb.dir, "v0.2.0", self.dist, merger="python", log=quiet)
        self.assertIn("'0.1.0+lite'", str(ctx.exception))
        self.assertIn("-DPLAYER_VERSION=0.2.0", str(ctx.exception))
        self.assertFalse(os.path.exists(self.dist))
        rc = mr.main(["package", "--board", "lite", "--build-dir", fb.dir, "--version", "0.2.0",
                      "--out", self.dist, "--merger", "python"])
        self.assertEqual(rc, 1)

    def test_version_check_can_be_skipped(self):
        fb = FakeBuild(self.root)
        messages = []
        mr.package("lite", fb.dir, "0.2.0", self.dist, merger="python", check_version=False,
                   log=messages.append)
        self.assertTrue(any(m.startswith("warning:") for m in messages))
        self.assertTrue(os.path.isfile(os.path.join(self.dist, "esp32-music-player-0.2.0-lite-app.bin")))

    def test_dev_version_with_build_metadata(self):
        fb = FakeBuild(self.root, version="0.2.0-dev+abc1234.lite")
        out = mr.package("lite", fb.dir, "0.2.0-dev+abc1234", self.dist, merger="python", log=quiet)
        self.assertTrue(out["app"].endswith("esp32-music-player-0.2.0-dev+abc1234-lite-app.bin"))
        with self.assertRaises(mr.ReleaseError):  # same image, packaged as the other board
            mr.package("pro", fb.dir, "0.2.0-dev+abc1234", self.dist, merger="python", log=quiet)

    def test_app_too_big_for_slot(self):
        table = [e if not e[0].startswith("ota_") else (e[0], e[1], e[2], e[3], 128 * KB) for e in LITE_TABLE]
        fb = FakeBuild(self.root, app_size=129 * KB, table=table)
        with self.assertRaises(mr.ReleaseError) as ctx:
            mr.package("lite", fb.dir, "0.1.0", self.dist, merger="python", log=quiet)
        self.assertIn("too many", str(ctx.exception))

    def test_missing_build(self):
        with self.assertRaises(mr.ReleaseError):
            mr.package("lite", os.path.join(self.root, "nope"), "0.1.0", self.dist, merger="python", log=quiet)

    def test_missing_listed_file(self):
        fb = FakeBuild(self.root)
        os.remove(os.path.join(fb.dir, "ota_data_initial.bin"))
        with self.assertRaises(mr.ReleaseError):
            mr.package("lite", fb.dir, "0.1.0", self.dist, merger="python", log=quiet)

    def test_bad_board_name(self):
        fb = FakeBuild(self.root)
        with self.assertRaises(mr.ReleaseError):
            mr.package("../lite", fb.dir, "0.1.0", self.dist, merger="python", log=quiet)

    def test_elf_required_when_asked(self):
        fb = FakeBuild(self.root, with_elf=False)
        with self.assertRaises(mr.ReleaseError):
            mr.package("lite", fb.dir, "0.1.0", self.dist, merger="python", with_elf=True, log=quiet)

    def test_site_and_checksums(self):
        fb = FakeBuild(self.root)
        mr.package("lite", fb.dir, "0.1.0", self.dist, merger="python", log=quiet)
        with open(os.path.join(self.dist, "esp32-music-player-0.1.0-licenses.txt"), "w") as f:
            f.write("notices")
        site_src = os.path.join(self.root, "web-flasher")
        os.makedirs(site_src)
        with open(os.path.join(site_src, "index.html"), "w") as f:
            f.write("<!doctype html><title>t</title>")
        with open(os.path.join(site_src, "manifest-lite.json"), "w") as f:
            f.write('{"version": "template"}')
        site = os.path.join(self.dist, "site")
        zip_path = mr.build_site(self.dist, site, site_src, make_zip=True, log=quiet)

        with open(os.path.join(site, "manifest-lite.json"), encoding="utf-8") as f:
            man = json.load(f)
        self.assertEqual(man["version"], "0.1.0")  # the template was replaced
        part = man["builds"][0]["parts"][0]["path"]
        self.assertTrue(os.path.isfile(os.path.join(site, part)))
        self.assertTrue(os.path.isfile(os.path.join(site, "index.html")))
        with open(os.path.join(site, "licenses.txt"), encoding="utf-8") as f:
            self.assertEqual(f.read(), "notices")
        with zipfile.ZipFile(zip_path) as z:
            self.assertIn("site/index.html", z.namelist())
            self.assertIn("site/licenses.txt", z.namelist())
            self.assertIn("site/" + part, z.namelist())

        sums = mr.write_checksums(self.dist, log=quiet)
        with open(sums, encoding="utf-8") as f:
            lines = f.read().splitlines()
        listed = {line.split("  ", 1)[1] for line in lines}
        self.assertIn("esp32-music-player-0.1.0-lite-full.bin", listed)
        self.assertIn("site.zip", listed)
        self.assertNotIn("SHA256SUMS.txt", listed)
        digest, name = lines[0].split("  ", 1)
        with open(os.path.join(self.dist, name), "rb") as f:
            self.assertEqual(hashlib.sha256(f.read()).hexdigest(), digest)

    def test_site_needs_manifests(self):
        os.makedirs(self.dist)
        with self.assertRaises(mr.ReleaseError):
            mr.build_site(self.dist, os.path.join(self.root, "site"), log=quiet)

    def test_main_all(self):
        fb = FakeBuild(self.root)
        site_src = os.path.join(self.root, "web-flasher")
        os.makedirs(site_src)
        with open(os.path.join(site_src, "index.html"), "w") as f:
            f.write("<!doctype html>")
        idf = fake_idf(self.root)
        rc = mr.main(["all", "--version", "0.1.0", "--build", f"lite={fb.dir}", "--out", self.dist,
                      "--merger", "python", "--site-src", site_src, "--idf-path", idf])
        self.assertEqual(rc, 0)
        names = set(os.listdir(self.dist))
        self.assertIn("esp32-music-player-0.1.0-web-flasher.zip", names)
        self.assertIn("esp32-music-player-0.1.0-licenses.txt", names)
        self.assertIn("SHA256SUMS.txt", names)
        self.assertNotIn("esp32-music-player-0.1.0-web-flasher", names)
        with open(os.path.join(self.dist, "SHA256SUMS.txt"), encoding="utf-8") as f:
            self.assertIn("esp32-music-player-0.1.0-licenses.txt", f.read())
        with zipfile.ZipFile(os.path.join(self.dist, "esp32-music-player-0.1.0-web-flasher.zip")) as z:
            self.assertIn("esp32-music-player-0.1.0-web-flasher/licenses.txt", z.namelist())

    def test_main_reports_errors(self):
        rc = mr.main(["package", "--board", "lite", "--build-dir", os.path.join(self.root, "none"),
                      "--version", "0.1.0", "--out", self.dist, "--merger", "python"])
        self.assertEqual(rc, 1)


def fake_idf(root):
    """An ESP-IDF tree with only the notice files write_licenses() reads (CRLF line ends)."""
    idf = os.path.join(root, "esp-idf")
    for _title, rel in mr.IDF_NOTICE_FILES:
        path = os.path.join(idf, "components", *rel.split("/"))
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w", encoding="utf-8", newline="\r\n") as f:
            f.write(f"notice of {rel}\n")
    return idf


class LicensesTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = self.tmp.name

    def tearDown(self):
        self.tmp.cleanup()

    def test_file_has_notice_licenses_and_idf_notices(self):
        idf = fake_idf(self.root)
        out = mr.write_licenses("v0.3.0", os.path.join(self.root, "dist"), idf, log=quiet)
        self.assertEqual(os.path.basename(out), "esp32-music-player-0.3.0-licenses.txt")
        with open(out, encoding="utf-8", newline="") as f:
            text = f.read()
        self.assertNotIn("\r", text)
        titles = [line[5:-5] for line in text.splitlines() if line.startswith("==== ")]
        expected = ["NOTICE"] + [t for t, _ in mr.FIRMWARE_LICENSES] + [t for t, _ in mr.IDF_NOTICE_FILES]
        self.assertEqual(titles, expected)
        with open(os.path.join(mr.REPO_ROOT, "NOTICE"), encoding="utf-8") as f:
            self.assertIn(f.read().replace("\r\n", "\n").strip(), text)
        self.assertIn("notice of esp_libc/COPYING.picolibc", text)

    def test_missing_idf_file_is_an_error(self):
        with self.assertRaises(mr.ReleaseError):
            mr.write_licenses("0.1.0", os.path.join(self.root, "dist"), os.path.join(self.root, "none"), log=quiet)
        rc = mr.main(["licenses", "--version", "0.1.0", "--idf-path", "", "--out", self.root])
        self.assertEqual(rc, 1)

    def test_same_licenses_as_the_device_bundle(self):
        """The release file and the on-device viewer carry the same license texts."""
        cmake = os.path.join(mr.REPO_ROOT, "firmware", "components", "app", "CMakeLists.txt")
        with open(cmake, encoding="utf-8") as f:
            on_device = set(re.findall(r"/LICENSES/([A-Za-z0-9.-]+[.]txt)", f.read()))
        self.assertEqual(on_device, {name for _t, name in mr.FIRMWARE_LICENSES})
        for _title, name in mr.FIRMWARE_LICENSES:
            self.assertTrue(os.path.isfile(os.path.join(mr.REPO_ROOT, "LICENSES", name)), name)


@unittest.skipUnless(os.environ.get("MAKE_RELEASE_BUILD_DIR"), "MAKE_RELEASE_BUILD_DIR not set")
class EsptoolEquivalenceTest(unittest.TestCase):
    """The built-in merger and esptool produce the same image for a real build."""

    def test_same_image(self):
        tool = mr.esptool_command()
        if tool is None:
            self.skipTest("esptool not installed")
        info = mr.read_build(os.environ["MAKE_RELEASE_BUILD_DIR"])
        with tempfile.TemporaryDirectory() as tmp:
            a = os.path.join(tmp, "esptool.bin")
            b = os.path.join(tmp, "python.bin")
            mr.merge_esptool(info, a, tool)
            mr.merge_python(info.parts, b)
            with open(a, "rb") as fa, open(b, "rb") as fb:
                self.assertEqual(fa.read(), fb.read())


if __name__ == "__main__":
    unittest.main()
