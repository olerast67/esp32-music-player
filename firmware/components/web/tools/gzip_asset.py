#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Compress one web UI file for embedding: gzip level 9, no file name and mtime 0 in the
header, so the same input always gives the same bytes (reproducible firmware images).

    python gzip_asset.py <input> <output.gz>
"""
import gzip
import os
import sys


def main(argv):
    if len(argv) != 3:
        sys.stderr.write('usage: gzip_asset.py <input> <output.gz>\n')
        return 2
    src, dst = argv[1], argv[2]
    with open(src, 'rb') as f:
        data = f.read()
    packed = gzip.compress(data, compresslevel=9, mtime=0)
    tmp = dst + '.tmp'
    with open(tmp, 'wb') as f:
        f.write(packed)
    os.replace(tmp, dst)  # never leave a half-written .gz behind for the next build
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
