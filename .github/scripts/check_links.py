#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Check relative links in the repository's Markdown files.

For every [text](target) and ![alt](target) with a relative target, and every
<img src="..."> / <a href="...">, the target file or folder must exist. Anchors
(#section) are checked against the headings of the target Markdown file, using
GitHub's slug rules (lowercase, punctuation dropped, spaces to hyphens, Cyrillic kept).
Links inside code blocks and inline code are ignored; http(s), mailto and other
schemes are not fetched.

Usage: python .github/scripts/check_links.py [files or folders...]   (default: whole repo)
Exit code 1 when a link is broken.
"""
from __future__ import annotations

import os
import re
import subprocess
import sys
import unicodedata
from typing import Dict, List, Optional, Set, Tuple
from urllib.parse import unquote

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
SKIP_DIRS = {".git", "node_modules", "managed_components", "research-raw"}

MD_LINK = re.compile(r"!?\[(?:[^\[\]]|\[[^\]]*\])*\]\(\s*<?([^)\s>]+)>?(?:\s+\"[^\"]*\")?\s*\)")
HTML_LINK = re.compile(r"<(?:img|a|source)\b[^>]*?\b(?:src|href|srcset)=\"([^\"]+)\"", re.I)
REF_DEF = re.compile(r"^\s{0,3}\[[^\]]+\]:\s*<?(\S+?)>?(?:\s|$)")
HEADING = re.compile(r"^\s{0,3}(#{1,6})\s+(.*?)\s*#*\s*$")
FENCE = re.compile(r"^\s{0,3}(```|~~~)")
SCHEME = re.compile(r"^[a-zA-Z][a-zA-Z0-9+.-]*:")


def markdown_files(paths: List[str]) -> List[str]:
    files: List[str] = []
    if not paths:
        try:
            out = subprocess.run(["git", "-C", ROOT, "ls-files", "--cached", "--others", "--exclude-standard",
                                  "-z", "--", "*.md"], check=True, stdout=subprocess.PIPE,
                                 stderr=subprocess.DEVNULL).stdout.decode("utf-8")
            files = [os.path.join(ROOT, f) for f in out.split("\0") if f]
        except (OSError, subprocess.CalledProcessError):
            paths = [ROOT]
    for p in paths:
        p = os.path.abspath(p)
        if os.path.isfile(p):
            files.append(p)
            continue
        for dirpath, dirnames, filenames in os.walk(p):
            dirnames[:] = [d for d in dirnames if d not in SKIP_DIRS and not d.startswith("build")]
            files.extend(os.path.join(dirpath, f) for f in filenames if f.endswith(".md"))
    return sorted(f for f in set(files) if os.path.isfile(f) and not _skipped(f))


def _skipped(path: str) -> bool:
    rel = os.path.relpath(path, ROOT).replace(os.sep, "/")
    return any(part in SKIP_DIRS for part in rel.split("/"))


def strip_code(lines: List[str]) -> List[str]:
    """Blank out fenced code blocks and inline code, keeping line numbers."""
    out, in_fence, fence = [], False, ""
    for line in lines:
        m = FENCE.match(line)
        if m:
            if not in_fence:
                in_fence, fence = True, m.group(1)
            elif line.strip().startswith(fence):
                in_fence = False
            out.append("")
            continue
        if in_fence:
            out.append("")
            continue
        out.append(re.sub(r"`+[^`]*`+", "``", line))
    return out


def slugify(heading: str) -> str:
    text = re.sub(r"!?\[([^\]]*)\]\([^)]*\)", r"\1", heading)  # links -> their text
    text = re.sub(r"<[^>]+>", "", text)                          # inline HTML
    text = text.replace("`", "").strip().lower()
    kept = []
    for ch in text:
        cat = unicodedata.category(ch)
        if ch in (" ", "-", "_") or cat[0] in ("L", "N") or cat == "Mn":
            kept.append(ch)
    return "".join(kept).replace(" ", "-")


_anchor_cache: Dict[str, Set[str]] = {}


def anchors_of(path: str) -> Set[str]:
    if path in _anchor_cache:
        return _anchor_cache[path]
    with open(path, encoding="utf-8") as f:
        lines = strip_code(f.read().splitlines())
    seen: Dict[str, int] = {}
    result: Set[str] = set()
    for line in lines:
        m = HEADING.match(line)
        if not m:
            continue
        base = slugify(m.group(2))
        n = seen.get(base, 0)
        seen[base] = n + 1
        result.add(base if n == 0 else f"{base}-{n}")
    # Explicit anchors: <a id="x"></a> or <a name="x">
    with open(path, encoding="utf-8") as f:
        for m in re.finditer(r"<a\s+(?:id|name)=\"([^\"]+)\"", f.read()):
            result.add(m.group(1))
    _anchor_cache[path] = result
    return result


def check_target(src: str, target: str) -> Optional[str]:
    if not target or SCHEME.match(target) or target.startswith("//"):
        return None
    path_part, _, anchor = target.partition("#")
    path_part = unquote(path_part.split("?", 1)[0])
    if path_part.startswith("/"):
        full = os.path.join(ROOT, path_part.lstrip("/"))
    elif path_part:
        full = os.path.normpath(os.path.join(os.path.dirname(src), path_part))
    else:
        full = src
    if not os.path.exists(full):
        return f"missing file {path_part}"
    if not os.path.abspath(full).startswith(ROOT):
        return f"points outside the repository: {path_part}"
    if anchor and os.path.isfile(full) and full.endswith(".md"):
        if unquote(anchor).lower() not in anchors_of(full):
            return f"no heading for #{anchor} in {os.path.relpath(full, ROOT)}"
    return None


def check_file(path: str) -> List[Tuple[int, str, str]]:
    with open(path, encoding="utf-8") as f:
        lines = strip_code(f.read().splitlines())
    problems = []
    for n, line in enumerate(lines, 1):
        targets = [m.group(1) for m in MD_LINK.finditer(line)]
        targets += [m.group(1).split()[0] for m in HTML_LINK.finditer(line)]
        m = REF_DEF.match(line)
        if m:
            targets.append(m.group(1))
        for t in targets:
            err = check_target(path, t)
            if err:
                problems.append((n, t, err))
    return problems


def main(argv: List[str]) -> int:
    files = markdown_files(argv)
    broken = 0
    for path in files:
        for n, target, err in check_file(path):
            print(f"{os.path.relpath(path, ROOT)}:{n}: {target}: {err}")
            broken += 1
    print(f"check_links: {len(files)} Markdown files, {broken} broken link(s)")
    return 1 if broken else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
