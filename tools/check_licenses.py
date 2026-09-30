#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Fail the build when code under a license the project cannot accept gets into the tree.

The firmware is Apache-2.0 and links Espressif's binary Wi-Fi and Bluetooth libraries,
so GPL, LGPL, AGPL, RPSL (Helix), FDK-AAC and non-commercial code cannot be used
(CONTRIBUTING.md, "Forbidden code"). This script scans firmware/ and host/ and reports:

  * license markers: GPL/LGPL/AGPL tokens, "GNU General Public License" and its
    Lesser/Library/Affero variants (also when the phrase is wrapped over comment lines),
    RPSL, the FDK AAC license, BTstack (BlueKitchen), Creative Commons NonCommercial;
  * SPDX tags whose license is not on the allowlist below;
  * files and folders named after projects on the forbidden list (Linux cs43130.c,
    FAAD2, libmad, Helix, FDK-AAC, BTstack, ESP8266Audio, arduino-audio-tools, ESPuino,
    Rockbox).

A legitimate mention (for example "the Linux GPL driver was not used") is allowed by
ALLOWED_MENTIONS below or by the text "license-check: allow" on the same line.

Usage:
  python tools/check_licenses.py                 scan firmware/ and host/
  python tools/check_licenses.py path/ file.c    scan other paths (relative to the repo root)
  python tools/check_licenses.py --self-test     run the built-in unit tests

Exit code: 0 clean, 1 violations found, 2 usage error.
"""
from __future__ import annotations

import argparse
import fnmatch
import os
import re
import subprocess
import sys
import tempfile
import unittest
from dataclasses import dataclass
from typing import Iterable, List, Optional, Sequence

REPO_ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
DEFAULT_PATHS = ("firmware", "host")

# Directories that are build output or downloaded dependencies. Used when git is not
# available; with git, .gitignore decides.
SKIP_DIR_PATTERNS = ("build", "build-*", "build_*", "managed_components", ".cache", ".git",
                     "__pycache__", "node_modules", "_deps", "out", "dist")

MAX_FILE_BYTES = 16 * 1024 * 1024
INLINE_ALLOW = "license-check: allow"

# SPDX license identifiers accepted in firmware/ and host/. Everything is permissive
# and compatible with distributing the firmware under Apache-2.0.
ALLOWED_SPDX = frozenset({
    "Apache-2.0", "MIT", "MIT-0", "BSD-2-Clause", "BSD-3-Clause", "0BSD", "ISC", "Zlib",
    "BSL-1.0", "CC0-1.0", "Unlicense", "OFL-1.1", "CC-BY-4.0",
    "LicenseRef-Espressif-Modified-MIT",
})

# Known, reviewed mentions: (path glob relative to the repo root, exact text on the line).
ALLOWED_MENTIONS = (
    ("firmware/components/audio_out/src/cs4313x.c",
     "The Linux cs43130.c driver (GPL-2.0-only) was not used"),
)

# Markers matched on each line. The GPL token is case-sensitive to avoid hits inside
# identifiers and hex data; it covers GPL, LGPL, AGPL, GPLv2, GPL-3.0-or-later.
LINE_MARKERS = (
    ("GPL", re.compile(r"(?<![A-Za-z0-9_])[AL]?GPL(?:v[0-9])?(?![A-Za-z_])")),
    ("RPSL", re.compile(r"(?<![A-Za-z0-9_])RPSL(?![A-Za-z0-9_])")),
    ("RealNetworks license", re.compile(r"RealNetworks\s+Public\s+Source\s+License", re.I)),
    ("FDK AAC license", re.compile(r"FDK\s+AAC\s+Codec\s+Library", re.I)),
    ("BTstack license", re.compile(r"BlueKitchen", re.I)),
    ("non-commercial license", re.compile(r"NonCommercial|CC-BY-NC|Non-Commercial\s+Use\s+Only", re.I)),
)

# Phrases matched on text with comment decoration and line breaks collapsed, so a
# license header wrapped as "GNU General\n * Public License" is still found.
PHRASE_MARKERS = (
    ("GNU license", re.compile(r"GNU (?:Lesser |Library |Affero )?General Public License", re.I)),
    ("GNU license", re.compile(r"Free Software Foundation[;,]? either version", re.I)),
)

SPDX_TAG = re.compile(r"SPDX-License-Identifier:\s*(.+)")

FORBIDDEN_NAMES = re.compile(
    r"^(?:cs43130\.[ch]|faad2?|libfaad|libmad|mad\.h|helix|helix-?mp3|helix-?aac|fdk-?aac|libfdk|"
    r"btstack|esp8266audio|arduino-audio-tools|espuino|rockbox)$", re.I)


@dataclass(frozen=True)
class Finding:
    path: str      # relative to the scan root, forward slashes
    line: int      # 1-based, 0 for findings about the path itself
    kind: str
    text: str

    def format(self) -> str:
        where = f"{self.path}:{self.line}" if self.line else self.path
        return f"{where}: {self.kind}: {self.text}"


# ---------------------------------------------------------------------------
# File discovery
# ---------------------------------------------------------------------------
def _skip_dir(name: str) -> bool:
    return any(fnmatch.fnmatch(name, pat) for pat in SKIP_DIR_PATTERNS)


def _walk(root: str, rel: str) -> Iterable[str]:
    full = os.path.join(root, rel)
    if os.path.isfile(full):
        yield rel.replace(os.sep, "/")
        return
    for dirpath, dirnames, filenames in os.walk(full):
        dirnames[:] = sorted(d for d in dirnames if not _skip_dir(d))
        for fn in sorted(filenames):
            yield os.path.relpath(os.path.join(dirpath, fn), root).replace(os.sep, "/")


def _git_files(root: str, paths: Sequence[str]) -> Optional[List[str]]:
    """Files git would commit (tracked plus untracked, minus ignored), or None without git."""
    try:
        out = subprocess.run(
            ["git", "-C", root, "ls-files", "--cached", "--others", "--exclude-standard", "-z", "--", *paths],
            check=True, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL).stdout
    except (OSError, subprocess.CalledProcessError):
        return None
    files = [f for f in out.decode("utf-8", "replace").split("\0") if f]
    return sorted(f for f in set(files) if os.path.isfile(os.path.join(root, f)))


def list_files(root: str, paths: Sequence[str], use_git: bool = True) -> List[str]:
    missing = [p for p in paths if not os.path.exists(os.path.join(root, p))]
    if missing:
        raise FileNotFoundError(", ".join(missing))
    if use_git:
        files = _git_files(root, paths)
        if files is not None:
            return files
    result: List[str] = []
    for p in paths:
        result.extend(_walk(root, p))
    return sorted(set(result))


# ---------------------------------------------------------------------------
# Scanning
# ---------------------------------------------------------------------------
def _read_text(full: str) -> Optional[str]:
    try:
        if os.path.getsize(full) > MAX_FILE_BYTES:
            return None
        with open(full, "rb") as f:
            data = f.read()
    except OSError:
        return None
    if b"\0" in data[:8192]:
        return None  # binary: audio test vectors, images, compiled blobs
    return data.decode("utf-8", "replace")


def _mention_allowed(rel: str, line: str) -> bool:
    if INLINE_ALLOW in line:
        return True
    return any(fnmatch.fnmatch(rel, pat) and text in line for pat, text in ALLOWED_MENTIONS)


def _spdx_ids(expr: str) -> List[str]:
    """License ids of an SPDX expression; exceptions after WITH are dropped."""
    expr = re.split(r"\*/|-->|\"|'|`", expr)[0]
    tokens = [t for t in re.split(r"[\s()]+", expr) if t]
    ids: List[str] = []
    skip_next = False
    for t in tokens:
        if skip_next:
            skip_next = False
            continue
        up = t.upper()
        if up == "WITH":
            skip_next = True
        elif up not in ("AND", "OR"):
            ids.append(t.rstrip(",;."))
    return ids


def _collapse(text: str):
    """Text with whitespace and comment decoration collapsed, and a map to original offsets."""
    out_chars: List[str] = []
    offsets: List[int] = []
    in_gap = False
    for i, ch in enumerate(text):
        if ch.isspace() or ch in "*#/;":
            if not in_gap and out_chars:
                out_chars.append(" ")
                offsets.append(i)
            in_gap = True
            continue
        in_gap = False
        out_chars.append(ch)
        offsets.append(i)
    return "".join(out_chars), offsets


def scan_text(rel: str, text: str) -> List[Finding]:
    findings: List[Finding] = []
    lines = text.splitlines()
    for n, line in enumerate(lines, 1):
        tag = SPDX_TAG.search(line)
        if tag and not _mention_allowed(rel, line):
            for lic in _spdx_ids(tag.group(1)):
                if lic not in ALLOWED_SPDX:
                    findings.append(Finding(rel, n, "SPDX license not allowed", lic))
        for name, rx in LINE_MARKERS:
            m = rx.search(line)
            if m and not _mention_allowed(rel, line):
                findings.append(Finding(rel, n, f"{name} marker", line.strip()[:160]))
    upper = text.upper()
    if "GNU" in upper or "FOUNDATION" in upper:
        collapsed, offsets = _collapse(text)
        for name, rx in PHRASE_MARKERS:
            for m in rx.finditer(collapsed):
                start = offsets[m.start()]
                n = text.count("\n", 0, start) + 1
                line = lines[n - 1] if n - 1 < len(lines) else ""
                if _mention_allowed(rel, line):
                    continue
                findings.append(Finding(rel, n, f"{name} marker", m.group(0)))
    # One report per line and kind is enough.
    unique = {}
    for f in findings:
        unique.setdefault((f.path, f.line, f.kind), f)
    return sorted(unique.values(), key=lambda f: (f.path, f.line, f.kind))


def scan_path_names(rel: str) -> List[Finding]:
    parts = rel.split("/")
    for part in parts:
        if FORBIDDEN_NAMES.match(part):
            return [Finding(rel, 0, "forbidden project name", part)]
    return []


def scan(root: str, paths: Sequence[str], use_git: bool = True) -> List[Finding]:
    findings: List[Finding] = []
    for rel in list_files(root, paths, use_git):
        findings.extend(scan_path_names(rel))
        text = _read_text(os.path.join(root, rel))
        if text is not None:
            findings.extend(scan_text(rel, text))
    return findings


# ---------------------------------------------------------------------------
# Self-test
# ---------------------------------------------------------------------------
class _SelfTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = self.tmp.name

    def tearDown(self):
        self.tmp.cleanup()

    def put(self, rel: str, content, binary: bool = False):
        full = os.path.join(self.root, rel)
        os.makedirs(os.path.dirname(full), exist_ok=True)
        with open(full, "wb") as f:
            f.write(content if binary else content.encode("utf-8"))

    def run_scan(self, *paths):
        return scan(self.root, paths or ("src",), use_git=False)

    def test_clean_tree(self):
        self.put("src/a.c", "// SPDX-License-Identifier: Apache-2.0\nint gplay_count;  /* not a license */\n")
        self.put("src/b.h", "/* SPDX-License-Identifier: MIT OR Unlicense */\n")
        self.put("src/c.c", "// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception\n")
        self.assertEqual(self.run_scan(), [])

    def test_gpl_tokens(self):
        self.put("src/a.c", "// licensed under the GPLv2\n// also LGPL here\nint x;\n// AGPL-3.0\n")
        found = self.run_scan()
        self.assertEqual([f.line for f in found], [1, 2, 4])
        self.assertTrue(all(f.kind == "GPL marker" for f in found))

    def test_wrapped_gnu_phrase(self):
        self.put("src/a.c", "/*\n * This program is free software: see the GNU General\n"
                            " * Public License for more details.\n */\n")
        found = self.run_scan()
        self.assertEqual(len(found), 1)
        self.assertEqual(found[0].kind, "GNU license marker")
        self.assertEqual(found[0].line, 2)

    def test_python_hash_comment_phrase(self):
        self.put("src/tool.py", "# under the terms of the GNU Lesser\n# General Public License\n")
        found = self.run_scan()
        self.assertEqual([(f.kind, f.line) for f in found], [("GNU license marker", 1)])

    def test_spdx_not_allowed(self):
        self.put("src/a.c", "// SPDX-License-Identifier: GPL-2.0-only\n")
        self.put("src/b.c", "// SPDX-License-Identifier: EUPL-1.2\n")
        kinds = sorted((f.path, f.kind) for f in self.run_scan())
        self.assertIn(("src/a.c", "SPDX license not allowed"), kinds)
        self.assertIn(("src/a.c", "GPL marker"), kinds)
        self.assertIn(("src/b.c", "SPDX license not allowed"), kinds)

    def test_other_markers(self):
        self.put("src/helix.txt", "subject to the RealNetworks Public Source License (the \"RPSL\")\n")
        self.put("src/fdk.c", "Software License for The Fraunhofer FDK AAC Codec Library for Android\n")
        self.put("src/bt.c", "Copyright (C) 2014 BlueKitchen GmbH\n")
        self.put("src/nc.txt", "Creative Commons Attribution-NonCommercial 4.0\n")
        paths = sorted({f.path for f in self.run_scan()})
        self.assertEqual(paths, ["src/bt.c", "src/fdk.c", "src/helix.txt", "src/nc.txt"])

    def test_inline_allow(self):
        self.put("src/a.c", "// The GPL driver was not opened. license-check: allow\n")
        self.assertEqual(self.run_scan(), [])

    def test_allowed_mention_list(self):
        self.put("firmware/components/audio_out/src/cs4313x.c",
                 "// The Linux cs43130.c driver (GPL-2.0-only) was not used.\n")
        self.assertEqual(self.run_scan("firmware"), [])

    def test_forbidden_names(self):
        self.put("src/third_party/libmad/decoder.c", "int x;\n")
        self.put("src/cs43130.c", "int y;\n")
        self.put("src/FAAD2/readme.txt", "hello\n")
        names = sorted(f.text for f in self.run_scan() if f.kind == "forbidden project name")
        self.assertEqual(names, ["FAAD2", "cs43130.c", "libmad"])

    def test_binary_skipped(self):
        self.put("src/tone.flac", b"fLaC\0\0\0GPL GNU General Public License", binary=True)
        self.assertEqual(self.run_scan(), [])

    def test_build_dirs_skipped_without_git(self):
        self.put("src/build-lite/esp-idf/x.c", "// GPL\n")
        self.put("src/managed_components/y/z.c", "// GPL\n")
        self.assertEqual(self.run_scan(), [])

    def test_missing_path(self):
        with self.assertRaises(FileNotFoundError):
            scan(self.root, ("nope",), use_git=False)

    def test_spdx_expression_parsing(self):
        self.assertEqual(_spdx_ids("(MIT OR Apache-2.0) AND CC0-1.0 */"), ["MIT", "Apache-2.0", "CC0-1.0"])
        self.assertEqual(_spdx_ids("GPL-2.0-or-later WITH Classpath-exception-2.0"), ["GPL-2.0-or-later"])
        self.assertEqual(_spdx_ids("Apache-2.0 */"), ["Apache-2.0"])
        self.assertEqual(_spdx_ids("Apache-2.0 -->"), ["Apache-2.0"])


def self_test() -> int:
    suite = unittest.defaultTestLoader.loadTestsFromTestCase(_SelfTest)
    result = unittest.TextTestRunner(verbosity=1).run(suite)
    return 0 if result.wasSuccessful() else 1


# ---------------------------------------------------------------------------
def main(argv: Optional[Sequence[str]] = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("paths", nargs="*", help="paths relative to the repo root (default: firmware host)")
    ap.add_argument("--root", default=REPO_ROOT, help="repository root (default: parent of tools/)")
    ap.add_argument("--no-git", action="store_true", help="walk the file system instead of asking git")
    ap.add_argument("--list-files", action="store_true", help="print the scanned files and exit")
    ap.add_argument("--self-test", action="store_true", help="run the built-in unit tests")
    args = ap.parse_args(argv)

    if args.self_test:
        return self_test()

    paths = args.paths or list(DEFAULT_PATHS)
    try:
        if args.list_files:
            for f in list_files(args.root, paths, not args.no_git):
                print(f)
            return 0
        files = list_files(args.root, paths, not args.no_git)
        findings = scan(args.root, paths, not args.no_git)
    except FileNotFoundError as e:
        print(f"check_licenses: path not found: {e}", file=sys.stderr)
        return 2

    for f in findings:
        print(f.format())
    if findings:
        print(f"\ncheck_licenses: {len(findings)} problem(s) in {len({f.path for f in findings})} file(s) "
              f"out of {len(files)} scanned.\n"
              "Code under GPL, LGPL, RPSL, FDK or non-commercial licenses cannot be used "
              "(CONTRIBUTING.md, \"Forbidden code\").\n"
              f"If a line only mentions such a license, add \"{INLINE_ALLOW}\" to it or an entry "
              "to ALLOWED_MENTIONS in tools/check_licenses.py.", file=sys.stderr)
        return 1
    print(f"check_licenses: {len(files)} files scanned in {', '.join(paths)}, no forbidden licenses.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
