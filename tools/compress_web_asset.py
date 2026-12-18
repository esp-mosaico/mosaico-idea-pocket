#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Deterministic build-time compressor for embedded HTTP portal & shortcut assets."""

from __future__ import annotations

import argparse
import gzip
import struct
import zlib
from pathlib import Path


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--gzip", action="store_true", help="emit deterministic gzip (Content-Encoding: gzip)")
    mode.add_argument("--zlib-hdr", action="store_true", help="emit <II (raw_size, adler32) + zlib-9")
    parser.add_argument("input", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()

    raw = args.input.read_bytes()
    if args.gzip:
        out = gzip.compress(raw, compresslevel=9, mtime=0)
        assert gzip.decompress(out) == raw
    else:
        comp = zlib.compress(raw, 9)
        assert zlib.decompress(comp) == raw
        adler = zlib.adler32(raw) & 0xFFFFFFFF
        out = struct.pack("<II", len(raw), adler) + comp

    args.output.parent.mkdir(parents=True, exist_ok=True)
    if not args.output.exists() or args.output.read_bytes() != out:
        args.output.write_bytes(out)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
